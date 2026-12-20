// C doesn't fix argument order (gcc right to left, clang left to right). Warn when the result depends on it:
//  - one arg writes something another arg reads/writes (`f(i++, i)`, or a call that writes a global)
//  - two args both do I/O
// Not checked: `a() + b()`, calls through pointers.
#include "eval_order.hpp"

#include <map>

#include "dead_code_util.hpp"

namespace hn {

namespace {

using namespace lint;

struct Effects {
    std::set<const VarInfo*> writes, reads;
    bool io = false;  // calls something only for its effect
};

class Order {
public:
    explicit Order(const Program& p) : P_(p) {}

    std::vector<Diag> run() {
        for (const Func& f : P_.funcs)
            if (f.body && !f.fromHeader) {
                struct V { Order& o; void operator()(const Expr& e) { if (e.k == EK::Call) o.call(e); } } v{*this};
                eachStmt(*f.body, v);
            }
        return std::move(out_);
    }

private:
    const Program& P_;
    std::vector<Diag> out_;
    std::map<const Func*, Effects> memo_;
    std::set<const Func*> busy_;  // recursion: a function being summed counts as doing nothing more

    static bool shared(const Effects& a, const Effects& b) {
        for (const VarInfo* v : a.writes)
            if (b.reads.contains(v) || b.writes.contains(v)) return true;
        return false;
    }

    // What a program function does to the outside: globals/statics it writes, and output/input.
    const Effects& of(const Func& f) {
        if (auto it = memo_.find(&f); it != memo_.end()) return it->second;
        Effects fx;
        if (f.body && busy_.insert(&f).second) {
            struct V {
                Order& o;
                Effects& fx;
                void operator()(const Expr& e) {
                    if ((e.k == EK::Assign || ((e.k == EK::Unary || e.k == EK::Postfix) && (e.text == "++" || e.text == "--"))) &&
                        !e.kids.empty() && e.kids[0] && e.kids[0]->k == EK::Ident && e.kids[0]->var &&
                        (e.kids[0]->var->isGlobal || e.kids[0]->var->isStatic))
                        fx.writes.insert(e.kids[0]->var);
                    if (e.k == EK::Call && e.target && e.target->body && !e.target->fromHeader) {
                        const Effects& g = o.of(*e.target);
                        fx.writes.insert(g.writes.begin(), g.writes.end());
                        fx.io |= g.io;
                    }
                }
            } v{*this, fx};
            eachStmt(*f.body, v);
            // a call as a whole statement is made for its effect: printf, free, print
            struct S {
                Order& o;
                Effects& fx;
                void operator()(const Stmt& s) {
                    if (s.k == SK::Expr && s.e && s.e->k == EK::Call) {
                        const Func* t = s.e->target;
                        if (!t || !t->body || t->fromHeader || s.e->builtin) fx.io = true;
                    }
                    for (auto& c : s.stmts) if (c) (*this)(*c);
                    for (const Stmt* c : {s.init.get(), s.body.get(), s.els.get()}) if (c) (*this)(*c);
                }
            } st{*this, fx};
            st(*f.body);
            busy_.erase(&f);
        }
        return memo_[&f] = std::move(fx);
    }

    Effects arg(const Expr& a) {
        Effects fx;
        struct V {
            Order& o;
            Effects& fx;
            void operator()(const Expr& e) {
                if (e.k == EK::Ident && e.var) fx.reads.insert(e.var);
                if ((e.k == EK::Assign || ((e.k == EK::Unary || e.k == EK::Postfix) && (e.text == "++" || e.text == "--"))) &&
                    !e.kids.empty() && e.kids[0] && e.kids[0]->k == EK::Ident && e.kids[0]->var)
                    fx.writes.insert(e.kids[0]->var);
                if (e.k == EK::Call && e.target && e.target->body && !e.target->fromHeader) {
                    const Effects& g = o.of(*e.target);
                    fx.writes.insert(g.writes.begin(), g.writes.end());
                    fx.io |= g.io;
                }
            }
        } v{*this, fx};
        eachExpr(a, v);
        return fx;
    }

    void call(const Expr& c) {
        if (c.kids.size() < 3) return;  // callee + at least two arguments
        std::vector<Effects> fx;
        for (size_t i = 1; i < c.kids.size(); i++) fx.push_back(c.kids[i] ? arg(*c.kids[i]) : Effects{});
        for (size_t i = 0; i < fx.size(); i++)
            for (size_t j = i + 1; j < fx.size(); j++)
                if (shared(fx[i], fx[j]) || shared(fx[j], fx[i]) || (fx[i].io && fx[j].io)) {
                    out_.push_back({false, c.kids[i + 1]->loc,
                                    "arguments " + std::to_string(i + 1) + " and " + std::to_string(j + 1) +
                                        " depend on their order, which C leaves open (gcc and clang differ): "
                                        "compute them in separate lines first"});
                    return;
                }
    }
};

}  // namespace

std::vector<Diag> orderChecks(const Program& prog) { return Order(prog).run(); }

}  // namespace hn
