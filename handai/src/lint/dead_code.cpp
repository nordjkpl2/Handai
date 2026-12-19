// Dead checks (see dead.hpp). One pass per function, tracking value ranges of locals and pointers already
// dereferenced. Branches work on a copy; anything assigned inside a branch or loop is forgotten after it.
#include "dead_code.hpp"

#include <tuple>

#include "dead_code_util.hpp"

namespace hn {

namespace {

using namespace lint;

class Dead {
public:
    explicit Dead(const Program& p) : P_(p) {}

    std::vector<Diag> run() {
        for (const Func& f : P_.funcs)
            if (f.body && !f.fromHeader) function(f);
        return std::move(out_);
    }

private:
    const Program& P_;
    std::vector<Diag> out_;
    std::set<std::tuple<int, int, int, std::string>> seen_;
    std::set<const VarInfo*> addr_;  // address taken, or passed by reference: can change behind our back
    State st_;

    void warn(Loc l, const std::string& m) {
        if (seen_.insert({l.file, l.line, l.col, m}).second) out_.push_back({false, l, m});
    }

    bool tracked(const VarInfo* v) const {
        return v && !v->isGlobal && !v->isStatic && !v->byRef() && !v->ref && !addr_.count(v) &&
               v->type.c.find("volatile") == std::string::npos && v->type.quals.find("volatile") == std::string::npos;
    }
    const VarInfo* intVar(const Expr& e) const {
        return e.k == EK::Ident && tracked(e.var) && e.var->type.integral() && e.var->type.k != TK::Bool ? e.var : nullptr;
    }
    const VarInfo* ptrVar(const Expr& e) const {
        return e.k == EK::Ident && tracked(e.var) && e.var->type.ptrlike() ? e.var : nullptr;
    }

    void function(const Func& f) {
        addr_.clear();
        st_.clear();
        bool opaque = false;
        struct V {
            Dead& d;
            bool& opaque;
            void operator()(const Expr& e) {
                if (e.k == EK::Raw || e.k == EK::Lambda) opaque = true;
                if (e.addr) {  // handed to a `mut` parameter
                    struct I { Dead& d; void operator()(const Expr& x) { if (x.k == EK::Ident && x.var) d.addr_.insert(x.var); } } i{d};
                    eachExpr(e, i);
                }
                if (e.k == EK::Unary && e.text == "&" && e.kids.size() == 1 && e.kids[0]) {
                    struct I { Dead& d; void operator()(const Expr& x) { if (x.k == EK::Ident && x.var) d.addr_.insert(x.var); } } i{d};
                    eachExpr(*e.kids[0], i);
                }
            }
        } v{*this, opaque};
        eachStmt(*f.body, v);
        if (opaque) return;
        stmt(*f.body);
    }

    // ---- state ----

    void forget(const Assigned& a) {
        for (const VarInfo* v : a.vars) st_.kill(v);
    }

    // The condition is true / false from here on.
    void assume(const Expr& c, bool truth) {
        Assigned a;
        {
            struct V { Assigned& a; void operator()(const Expr& e) { a(e); } } v{a};
            eachExpr(c, v);
        }
        if (!a.vars.empty()) return;
        learn(c, truth);
    }

    void learn(const Expr& c, bool truth) {
        if (c.k == EK::Unary && c.text == "!" && c.kids.size() == 1 && c.kids[0]) return learn(*c.kids[0], !truth);
        if (c.k == EK::Binary && c.text == "&&" && c.kids.size() == 2 && truth) {
            learn(*c.kids[0], true);
            learn(*c.kids[1], true);
            return;
        }
        if (c.k == EK::Binary && c.text == "||" && c.kids.size() == 2 && !truth) {
            learn(*c.kids[0], false);
            learn(*c.kids[1], false);
            return;
        }
        if (const VarInfo* p = ptrVar(c)) {  // `if (p)`
            if (truth) note(p, c.loc.line, false);
            return;
        }
        if (const VarInfo* v = intVar(c)) {  // `if (x)` is `x != 0`
            refine(v, truth ? "!=" : "==", 0);
            return;
        }
        if (c.k != EK::Binary || !isRel(c.text) || c.kids.size() != 2 || !c.kids[0] || !c.kids[1]) return;
        const Expr *l = c.kids[0].get(), *r = c.kids[1].get();
        std::string op = c.text;
        if (nullLit(*l)) { std::swap(l, r); }
        if (nullLit(*r) && (op == "==" || op == "!=")) {
            if (const VarInfo* p = ptrVar(*l))
                if ((op == "!=") == truth) note(p, c.loc.line, false);
            // an integer compared with 0 is also a range fact: falls through
        }
        long long k;
        if (intLit(*l, k)) { std::swap(l, r); op = flip(op); }
        else if (!intLit(*r, k)) return;
        if (const VarInfo* v = intVar(*l)) refine(v, truth ? op : negate(op), k);
    }

    void note(const VarInfo* p, int line, bool used) {
        if (!st_.nn.count(p)) st_.nn[p] = {line, used};  // the first reason stays
    }

    void refine(const VarInfo* v, const std::string& op, long long k) {
        if (v->type.isUnsigned() && k < 0) return;
        Iv& r = st_.iv[v];
        if (op == "<") { if (k > LLONG_MIN && k - 1 < r.hi) r.hi = k - 1; }
        else if (op == "<=") { if (k < r.hi) r.hi = k; }
        else if (op == ">") { if (k < LLONG_MAX && k + 1 > r.lo) r.lo = k + 1; }
        else if (op == ">=") { if (k > r.lo) r.lo = k; }
        else if (op == "==") { r.lo = r.hi = k; }
        else {  // !=: only an end of the range can be trimmed
            if (k == r.lo && k < LLONG_MAX) r.lo = k + 1;
            else if (k == r.hi && k > LLONG_MIN) r.hi = k - 1;
        }
    }

    // 1 true, 0 false, -1 not known
    static int decide(const Iv& r, const std::string& op, long long k) {
        if (op == "<") return r.hi < k ? 1 : r.lo >= k ? 0 : -1;
        if (op == "<=") return r.hi <= k ? 1 : r.lo > k ? 0 : -1;
        if (op == ">") return r.lo > k ? 1 : r.hi <= k ? 0 : -1;
        if (op == ">=") return r.lo >= k ? 1 : r.hi < k ? 0 : -1;
        if (op == "==") return r.lo == r.hi && r.lo == k ? 1 : (k < r.lo || k > r.hi) ? 0 : -1;
        return r.lo == r.hi && r.lo == k ? 0 : (k < r.lo || k > r.hi) ? 1 : -1;  // !=
    }

    static std::string range(const std::string& name, const Iv& r) {
        if (r.lo != LLONG_MIN && r.hi != LLONG_MAX)
            return name + " is between " + std::to_string(r.lo) + " and " + std::to_string(r.hi);
        if (r.hi != LLONG_MAX) return name + " is at most " + std::to_string(r.hi);
        return name + " is at least " + std::to_string(r.lo);
    }

    // ---- the checks that look at one expression ----

    void overflowTest(const Expr& e) {
        const Expr *a = e.kids[0].get(), *b = e.kids[1].get();
        for (int side = 0; side < 2; side++, std::swap(a, b)) {
            // a is `x + y` / `x - y`, b is x
            if (a->k != EK::Binary || (a->text != "+" && a->text != "-") || a->kids.size() != 2 || !a->kids[0] || !a->kids[1])
                continue;
            const Expr* x = nullptr;
            if (same(*a->kids[0], *b)) x = a->kids[0].get();
            else if (a->text == "+" && same(*a->kids[1], *b)) x = a->kids[1].get();
            if (!x) continue;
            const Type& t = x->type;
            if (!(t.k == TK::Int || t.k == TK::Long || t.k == TK::LLong) || a->type.k != t.k) continue;
            warn(e.loc, "'" + show(e) + "' depends on signed overflow, which is undefined: the optimiser may delete this check " +
                            "(compare against the limit instead, e.g. 'y > MAX - x', or use unsigned)");
            return;
        }
    }

    void unsignedTest(const Expr& e) {
        const Expr *l = e.kids[0].get(), *r = e.kids[1].get();
        std::string op = e.text;
        if (nullLit(*l) && l->k == EK::Int) { std::swap(l, r); op = flip(op); }
        long long k;
        if (!intLit(*r, k) || k != 0 || r->k != EK::Int) return;
        const Type& t = l->type;
        if (!t.isUnsigned() || t.k == TK::Bool || arithOpaque(t)) return;
        if (op == "<") warn(e.loc, "'" + show(e) + "' is always false: the value is unsigned");
        else if (op == ">=") warn(e.loc, "'" + show(e) + "' is always true: the value is unsigned");
    }

    void rangeTest(const Expr& e) {
        const Expr *l = e.kids[0].get(), *r = e.kids[1].get();
        std::string op = e.text;
        long long k;
        if (intLit(*l, k)) { std::swap(l, r); op = flip(op); }
        else if (!intLit(*r, k)) return;
        const VarInfo* v = intVar(*l);
        if (!v) return;
        auto it = st_.iv.find(v);
        if (it == st_.iv.end() || (v->type.isUnsigned() && k < 0)) return;
        const int d = decide(it->second, op, k);
        if (d < 0) return;
        warn(e.loc, "'" + show(e) + "' is always " + (d ? "true" : "false") + " here (" + range(v->name, it->second) + ")");
    }

    // A null test of p: after p was used, the compiler may take it as not null.
    void nullTest(const Expr& e, const VarInfo* p) {
        auto it = st_.nn.find(p);
        if (it == st_.nn.end() || !it->second.used) return;  // an earlier test only makes this one redundant: no harm
        warn(e.loc, "'" + show(e) + "' tests '" + p->name + "' for null after it was already used (line " +
                        std::to_string(it->second.line) + "): that is undefined for null, so the optimiser may delete this check");
    }

    void deref(const Expr& operand, Loc at) {
        if (const VarInfo* p = ptrVar(operand)) note(p, at.line, true);
    }

    // ---- expressions, in evaluation order ----

    void branch(const Expr& cond, bool truth, const Expr& arm, bool asCond) {  // an arm that runs only when cond is `truth`
        State before = st_;
        assume(cond, truth);
        expr(arm, asCond);
        st_ = std::move(before);
        Assigned a;
        struct V { Assigned& a; void operator()(const Expr& e) { a(e); } } v{a};
        eachExpr(arm, v);
        forget(a);
    }

    void expr(const Expr& e, bool asCond = false) {
        auto kid = [&](size_t i) -> const Expr* { return i < e.kids.size() ? e.kids[i].get() : nullptr; };
        switch (e.k) {
            case EK::SizeofE: case EK::SizeofT: case EK::Generic: case EK::TypeArg: case EK::Lambda: return;
            case EK::StmtExpr:
                st_.clear();
                if (e.body) stmt(*e.body);
                st_.clear();
                return;
            case EK::Ident:
                if (asCond)
                    if (const VarInfo* p = ptrVar(e)) nullTest(e, p);
                return;
            case EK::Unary: {
                const Expr* k0 = kid(0);
                if (!k0) return;
                if (e.text == "&") {  // `&p->x`, `&p[i]`: an address, not a read
                    if (k0->k == EK::Member || k0->k == EK::Index || (k0->k == EK::Unary && k0->text == "*"))
                        for (auto& k : k0->kids) { if (k) expr(*k); }
                    else expr(*k0);
                    return;
                }
                expr(*k0, asCond && e.text == "!" && !ptrVar(*k0));
                if (e.text == "*") deref(*k0, e.loc);
                else if (e.text == "!") { if (const VarInfo* p = ptrVar(*k0)) nullTest(e, p); }
                else if ((e.text == "++" || e.text == "--") && k0->k == EK::Ident && k0->var) st_.kill(k0->var);
                return;
            }
            case EK::Postfix:
                if (const Expr* k0 = kid(0)) {
                    expr(*k0);
                    if (k0->k == EK::Ident && k0->var) st_.kill(k0->var);
                }
                return;
            case EK::Member:
                if (const Expr* k0 = kid(0)) {
                    expr(*k0);
                    if (e.text == "->" || k0->type.k == TK::Ptr) deref(*k0, e.loc);
                }
                return;
            case EK::Index:
                if (kid(0) && kid(1)) {
                    expr(*kid(0));
                    expr(*kid(1));
                    deref(*kid(0), e.loc);
                }
                return;
            case EK::Assign:
                if (kid(0) && kid(1)) {
                    expr(*kid(1));
                    const Expr& l = *kid(0);
                    if (l.k == EK::Ident) { if (l.var) st_.kill(l.var); }
                    else expr(l);
                }
                return;
            case EK::Ternary:
                if (kid(0) && kid(1) && kid(2)) {
                    expr(*kid(0), true);
                    branch(*kid(0), true, *kid(1), false);
                    branch(*kid(0), false, *kid(2), false);
                }
                return;
            case EK::Binary: {
                if (!kid(0) || !kid(1)) return;
                const Expr &l = *kid(0), &r = *kid(1);
                if (e.text == "&&" || e.text == "||") {
                    expr(l, true);
                    branch(l, e.text == "&&", r, true);
                    return;
                }
                expr(l);
                expr(r);
                if (!isRel(e.text)) return;
                overflowTest(e);
                unsignedTest(e);
                rangeTest(e);
                if (e.text == "==" || e.text == "!=") {
                    const Expr *a = &l, *b = &r;
                    if (nullLit(*a)) std::swap(a, b);
                    if (nullLit(*b))
                        if (const VarInfo* p = ptrVar(*a)) nullTest(e, p);
                }
                return;
            }
            default:
                for (auto& k : e.kids)
                    if (k) expr(*k);
                return;
        }
    }

    // ---- statements ----

    void cond(const Expr& e) {
        expr(e, true);
        // a bare variable or `x == 0` on a plain integer: range check for `if (x)` forms
        if (const VarInfo* v = intVar(e)) {
            auto it = st_.iv.find(v);
            if (it != st_.iv.end()) {
                const int d = decide(it->second, "!=", 0);
                if (d >= 0)
                    warn(e.loc, "'" + show(e) + "' is always " + (d ? "true" : "false") + " here (" + range(v->name, it->second) + ")");
            }
        }
    }

    void stmt(const Stmt& s) {
        switch (s.k) {
            case SK::Block: case SK::Group:
                for (auto& c : s.stmts)
                    if (c) stmt(*c);
                return;
            case SK::Decl:
                if (s.e) expr(*s.e);
                if (s.var) st_.kill(s.var);
                return;
            case SK::Expr: case SK::Return:
                if (s.e) expr(*s.e);
                return;
            case SK::If: ifStmt(s); return;
            case SK::While: case SK::DoWhile: case SK::For: loop(s); return;
            case SK::Switch: {
                if (s.e) expr(*s.e);
                Assigned a;
                if (s.body) assignedStmt(*s.body, a);
                forget(a);
                State before = st_;
                st_.clear();  // each case can be entered from the top
                if (s.body) stmt(*s.body);
                st_ = std::move(before);
                return;
            }
            case SK::Case: case SK::Default: case SK::Label:
                st_.clear();
                if (s.e) expr(*s.e);
                if (s.body) stmt(*s.body);
                return;
            case SK::Defer: {
                State before = st_;
                if (s.body) stmt(*s.body);
                st_ = std::move(before);
                Assigned a;
                if (s.body) assignedStmt(*s.body, a);
                forget(a);
                return;
            }
            case SK::MacroBlock: case SK::RangeFor:
                st_.clear();
                if (s.body) stmt(*s.body);
                st_.clear();
                return;
            default:
                return;
        }
    }

    void ifStmt(const Stmt& s) {
        if (!s.e) return;
        cond(*s.e);
        const State before = st_;
        Assigned inThen, inElse;
        if (s.body) assignedStmt(*s.body, inThen);
        if (s.els) assignedStmt(*s.els, inElse);
        const bool thenLeaves = s.body && leaves(*s.body), elseLeaves = s.els && leaves(*s.els);
        assume(*s.e, true);
        if (s.body) stmt(*s.body);
        st_ = before;
        assume(*s.e, false);
        if (s.els) stmt(*s.els);
        // what runs after the `if`
        st_ = before;
        if (thenLeaves && elseLeaves) return;
        if (thenLeaves) { assume(*s.e, false); forget(inElse); return; }
        if (elseLeaves) { assume(*s.e, true); forget(inThen); return; }
        forget(inThen);
        forget(inElse);
    }

    void loop(const Stmt& s) {
        if (s.k == SK::For && s.init) stmt(*s.init);
        Assigned a;
        for (const Expr* e : {s.e.get(), s.step.get()})
            if (e) {
                struct V { Assigned& a; void operator()(const Expr& x) { a(x); } } v{a};
                eachExpr(*e, v);
            }
        if (s.body) assignedStmt(*s.body, a);
        forget(a);  // on the way back to the top, whatever the loop changes is not known
        if (s.k == SK::DoWhile) {
            const State before = st_;
            if (s.body) stmt(*s.body);
            st_ = before;
            if (s.e) cond(*s.e);
            return;
        }
        if (s.e) cond(*s.e);
        const State before = st_;
        if (s.e) assume(*s.e, true);
        if (s.body) stmt(*s.body);
        if (s.step) expr(*s.step);
        st_ = before;
    }
};

}  // namespace

std::vector<Diag> deadChecks(const Program& prog) { return Dead(prog).run(); }

}  // namespace hn

