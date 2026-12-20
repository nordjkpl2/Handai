// parfor: checks the loop shape and that there are no races.
// Iteration i may only write its own locals and `x[i]` (also `x[i].f`, `x[i][j]`) of outer arrays,
// and then every use of that x must be `x[i]` exactly.
// No writes to other outer vars/globals, no `*p =`, `p->f =`, `&outer`, return, goto, break, defer.
// Known holes (pendent.md): what called functions do, and aliasing like `f(data, data)`.
#include <set>

#include "../parser/walk.hpp"
#include "sema_impl.hpp"

namespace hn {

namespace {

const Expr* root(const Expr* e) {  // the variable at the base of `a.b[i].c`
    while (e && (e->k == EK::Member || e->k == EK::Index)) e = e->kids[0].get();
    return e;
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
    decls.onExpr = [&](const Expr& e, const Expr*) {
        if (e.k == EK::Assign && e.declares && e.kids[0]->var) own.insert(e.kids[0]->var);
    };
    decls.stmt(*s.body);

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
    Walk w;
    w.onExpr = [&](const Expr& e, const Expr*) {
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
