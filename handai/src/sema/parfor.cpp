// parfor: checks the loop shape and that there are no races.
// Iteration i may only write its own locals and `x[i]` (also `x[i].f`, `x[i][j]`) of outer arrays,
// and then every use of that x must be `x[i]` exactly.
// No writes to other outer vars/globals, no `*p =`, `p->f =`, `&outer`, return, goto, break, defer.
// Calls: an outer pointer/array/slice given to a parameter that may write it (`memset(out, ..)`, `bump(out)`, `mut`)
// is a write; so is calling one of our functions that writes a global or static. A local that points into outer
// memory (`q = out`) counts as that memory.
// Known holes (pendent.md): `out + k` given to a call, variadic arguments (scanf), aliasing like `f(data, data)`.
#include <map>
#include <set>

#include "../parser/walk.hpp"
#include "sema_impl.hpp"

namespace hn {

namespace {

const Expr* root(const Expr* e) {  // the variable at the base of `a.b[i].c`
    while (e && (e->k == EK::Member || e->k == EK::Index)) e = e->kids[0].get();
    return e;
}

const Expr& uncast(const Expr& e) { return e.k == EK::Cast ? uncast(*e.kids[0]) : e; }

bool refersMemory(const Type& t) { return t.ptrlike() || t.k == TK::Array || t.k == TK::Slice; }

// `const T*`: the callee only reads through it
bool readOnly(const Type& t) {
    const size_t star = t.c.rfind('*');
    return t.c.find("const") < (star == std::string::npos ? t.c.size() : star);
}

// The outer variable whose memory `e` is: `out`, `out + k`. Null: not one.
const VarInfo* memoryOf(const Expr& e0) {
    const Expr& e = uncast(e0);
    if (e.k == EK::Ident) return e.var && refersMemory(e.type) ? e.var : nullptr;
    if (e.k == EK::Binary && (e.text == "+" || e.text == "-")) return memoryOf(*e.kids[0]);
    return nullptr;
}

// A global or static that `f`, or what it calls, writes. Empty: none seen.
std::string globalWritten(const Func& f, std::set<const Func*>& seen) {
    if (!f.body || !seen.insert(&f).second) return "";
    std::string found;
    Walk w;
    w.onExpr = [&](const Expr& e, const Expr*) {
        if (!found.empty()) return;
        const Expr* t = nullptr;
        if (e.k == EK::Assign && !e.declares) t = e.kids[0].get();
        else if ((e.k == EK::Unary || e.k == EK::Postfix) && (e.text == "++" || e.text == "--")) t = e.kids[0].get();
        if (t) {
            const Expr* r = root(t);
            if (r && r->k == EK::Ident && r->var && (r->var->isGlobal || r->var->isStatic)) found = r->var->name;
        } else if (e.k == EK::Call && e.target) {
            found = globalWritten(*e.target, seen);
        }
    };
    w.stmt(*f.body);
    return found;
}

}  // namespace

void Sema::parFor(Stmt& s) {
    P_.usesPar = true;
    // ---- shape: `i = a; i < n; i++` ----
    const VarInfo* iv = nullptr;
    if (s.init && s.init->k == SK::Decl) iv = s.init->var;
    else if (s.init && s.init->k == SK::Expr && s.init->e->k == EK::Assign && s.init->e->declares)
        iv = s.init->e->kids[0]->var;
    if (!iv || !iv->type.integral()) {
        err(s.loc, "parfor needs an integer loop variable declared in the loop: parfor (size_t i = 0; i < n; i++)");
        return;
    }
    auto isI = [&](const Expr& e) { return e.k == EK::Ident && e.var == iv; };
    if (!s.e || s.e->k != EK::Binary || s.e->text != "<" || !isI(*s.e->kids[0])) {
        err(s.loc, "parfor needs the condition 'i < n' (the iterations must be known before it starts)");
        return;
    }
    const Expr* st = s.step.get();
    const bool unit = st && ((st->k == EK::Postfix || st->k == EK::Unary) && st->text == "++" && isI(*st->kids[0]));
    const bool plus1 = st && st->k == EK::Assign && st->text == "+=" && isI(*st->kids[0]) &&
                       st->kids[1]->k == EK::Int && st->kids[1]->text == "1";
    if (!unit && !plus1) {
        err(s.loc, "parfor needs the step 'i++'");
        return;
    }

    // ---- what the body declares itself ----
    std::set<const VarInfo*> own;
    Walk decls;
    decls.onStmt = [&](const Stmt& c) {
        if (c.k == SK::Decl && c.var) own.insert(c.var);
        if (c.k == SK::Defer) err(c.loc, "defer inside parfor is not supported");
        if (c.k == SK::Return) err(c.loc, "parfor: 'return' cannot leave a loop that runs on several threads");
        if (c.k == SK::Goto || c.k == SK::Label) err(c.loc, "parfor: goto and labels are not supported inside it");
    };
    std::map<const VarInfo*, const VarInfo*> aliases;  // a local of the body pointing into outer memory -> it
    decls.onExpr = [&](const Expr& e, const Expr*) {
        if (e.k == EK::Assign && e.declares && e.kids[0]->var) own.insert(e.kids[0]->var);
    };
    decls.stmt(*s.body);
    Walk points;  // after `own` is known: `int *q = out`, `q = out + 1`
    auto pointsInto = [&](const VarInfo* local, const Expr* value) {
        if (!local || !value || !own.contains(local) || !refersMemory(local->type)) return;
        const VarInfo* m = memoryOf(*value);
        if (m && !own.contains(m)) aliases[local] = m;
        else if (m && aliases.contains(m)) aliases[local] = aliases[m];
    };
    points.onStmt = [&](const Stmt& c) {
        if (c.k == SK::Decl) pointsInto(c.var, c.e.get());
    };
    points.onExpr = [&](const Expr& e, const Expr*) {
        if (e.k == EK::Assign && e.text == "=" && e.kids[0]->k == EK::Ident) pointsInto(e.kids[0]->var, e.kids[1].get());
    };
    points.stmt(*s.body);

    // `break` must stay inside a loop or switch of the body.
    std::function<void(const Stmt&, int)> breaks = [&](const Stmt& c, int depth) {
        if (c.k == SK::Break && !depth) err(c.loc, "parfor: 'break' cannot stop iterations that run at the same time");
        const bool inner = c.k == SK::For || c.k == SK::While || c.k == SK::DoWhile || c.k == SK::Switch;
        for (auto& k : c.stmts) if (k) breaks(*k, depth + inner);
        if (c.init) breaks(*c.init, depth + inner);
        if (c.body) breaks(*c.body, depth + inner);
        if (c.els) breaks(*c.els, depth + inner);
    };
    breaks(*s.body, 0);

    auto outer = [&](const VarInfo* v) { return v && !own.contains(v); };
    // The variable behind a write target, and whether the path is `x[i]...`.
    std::set<const VarInfo*> written;  // arrays/slices/pointers written at [i]
    auto target = [&](const Expr& t, Loc at, const char* what) {
        const Expr* r = root(&t);
        if (!r || r->k != EK::Ident || !r->var) {
            if (r && r->k == EK::Unary && r->text == "*") err(at, std::string(what) + " through a pointer: iterations may overlap");
            return;  // unknown shape: left to the C compiler
        }
        const VarInfo* v = r->var;
        if (aliases.contains(v) && r != &t) {
            err(at, std::string(what) + " through '" + v->name + "', which points into the shared '" + aliases[v]->name +
                        "': iterations may overlap (write " + aliases[v]->name + "[" + iv->name + "])");
            return;
        }
        if (!outer(v)) return;
        // the first index applied to the variable
        const Expr* first = nullptr;
        for (const Expr* e = &t; e && (e->k == EK::Member || e->k == EK::Index); e = e->kids[0].get()) {
            if (e->k == EK::Member && e->text == "->") {
                err(at, std::string(what) + " '" + v->name + "' through a pointer inside parfor: iterations may overlap");
                return;
            }
            if (e->k == EK::Index) first = e;
        }
        if (first && first->kids[0].get() == r && isI(*first->kids[1])) {
            written.insert(v);
            return;
        }
        if (v->isGlobal && !first) {
            err(at, std::string(what) + " the global '" + v->name + "' inside parfor: every iteration would write it");
            return;
        }
        if (first && first->kids[0].get() == r)
            err(at, "parfor: '" + v->name + "' is written at an index that is not the loop variable '" + iv->name +
                        "': other iterations may write the same element");
        else
            err(at, std::string(what) + " the shared variable '" + v->name + "' inside parfor: every iteration would write it (declare it " +
                        "inside the body, or write " + v->name + "[" + iv->name + "])");
    };
    auto call = [&](const Expr& e) {
        const Func* f = e.target;
        std::shared_ptr<const FuncSig> sig;
        if (!f && e.kids[0]->k == EK::Ident && headers()) {
            auto it = headers()->funcs.find(e.kids[0]->text);
            if (it != headers()->funcs.end()) sig = it->second;
        }
        const std::string name = e.kids[0]->k == EK::Ident ? e.kids[0]->text : "the function";
        for (size_t i = 1; i < e.kids.size(); i++) {
            const size_t p = i - 1;
            const bool known = f ? p < f->params.size() : sig && p < sig->params.size();
            if (!known && ((f && f->variadic) || (sig && sig->variadic))) break;  // shortcut: printf-like extras read; scanf would write
            if (f && known && f->params[p].mode == PMode::Mut) {
                target(*e.kids[i], e.kids[i]->loc, ("giving to the mut parameter of '" + name + "'").c_str());
                continue;
            }
            const VarInfo* m = memoryOf(*e.kids[i]);
            if (!m || (own.contains(m) && !aliases.contains(m))) continue;
            const Type* param = !known ? nullptr : f ? &f->params[p].type : &sig->params[p];
            if (param && (readOnly(*param) || (param->k == TK::Slice))) continue;  // a slice parameter without mut is read
            const VarInfo* shared = aliases.contains(m) ? aliases[m] : m;
            err(e.kids[i]->loc, "parfor: '" + name + "' may write the shared '" + shared->name +
                                    "' it is given: iterations may overlap (give it " + shared->name + "[" + iv->name +
                                    "] or &" + shared->name + "[" + iv->name + "], or a const parameter)");
        }
        std::set<const Func*> seen;
        if (f) {
            const std::string g = globalWritten(*f, seen);
            if (!g.empty())
                err(e.loc, "parfor: '" + name + "' writes '" + g + "', which every iteration shares");
        }
    };
    Walk w;
    w.onExpr = [&](const Expr& e, const Expr*) {
        if (e.k == EK::Call) call(e);
        if (e.k == EK::Assign && !(e.declares)) target(*e.kids[0], e.loc, "assigning");
        else if ((e.k == EK::Unary || e.k == EK::Postfix) && (e.text == "++" || e.text == "--")) target(*e.kids[0], e.loc, "changing");
        else if (e.k == EK::Unary && e.text == "&") {
            const Expr* r = root(e.kids[0].get());
            if (r && r->k == EK::Ident && outer(r->var) && !r->var->isGlobal) {
                // `&x[i]` is a write path to x[i]: allowed like the write
                bool atI = false;
                for (const Expr* x = e.kids[0].get(); x && (x->k == EK::Member || x->k == EK::Index); x = x->kids[0].get())
                    if (x->k == EK::Index && x->kids[0].get() == r && isI(*x->kids[1])) atI = true;
                if (atI) written.insert(r->var);
                else err(e.loc, "parfor: the address of the shared '" + r->var->name + "' could be written by any iteration");
            }
        }
    };
    w.stmt(*s.body);

    // every use of what is written at [i] must be at [i]
    Walk u;
    u.onExpr = [&](const Expr& e, const Expr* parent) {
        if (e.k == EK::Ident && e.var && e.var->isStatic && !e.var->isGlobal && outer(e.var))
            err(e.loc, "parfor: the body runs in its own function and cannot name the static local '" + e.text + "'");
        if (e.k != EK::Ident || !e.var || !written.contains(e.var)) return;
        const bool atI = parent && parent->k == EK::Index && parent->kids[0].get() == &e && isI(*parent->kids[1]);
        if (!atI)
            err(e.loc, "parfor: '" + e.text + "' is written at [" + iv->name + "], so inside the loop it may only be used as " +
                           e.text + "[" + iv->name + "]");
    };
    u.stmt(*s.body);
}

}  // namespace hn
