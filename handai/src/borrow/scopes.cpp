// Scopes: what a block owns, and the frees on every way out.
#include "borrow_impl.hpp"

#include <algorithm>

namespace hn {

// ---- scopes ----

const Stmt* Borrow::lastUse(const VarInfo* v, size_t from) {
    const Scope& sc = scopes_.back();
    if (!sc.stmts || pinnedOf_[fn_].contains(v)) return nullptr;
    std::set<const VarInfo*> set = aliasesOf_[fn_][v];
    set.insert(v);
    const Stmt* last = nullptr;
    for (size_t i = from; i < sc.stmts->size(); i++) {
        const Stmt& s = *(*sc.stmts)[i];
        if (!mentions(s, set)) continue;
        // used at block end or held by C++: must live to block end
        if (s.k == SK::Defer || keptByCpp(s, set)) {
            pinnedOf_[fn_].insert(v);
            return nullptr;
        }
        last = &s;
    }
    return last;
}

// One statement of a block, then the frees that belong right after it.

void Borrow::step(Stmt& s, size_t i) {
    scopes_.back().at = i;
    stmt(s);
    if (!s_.live) return;
    Scope& sc = scopes_.back();
    for (size_t k = sc.vars.size(); k-- > 0;) {
        const VarInfo* v = sc.vars[k];
        auto it = sc.lastUse.find(v);
        if (it == sc.lastUse.end() || it->second != &s || !ownsLive(v)) continue;
        if (report_) addUnique(s.dropAfter, v);
        s_.v[v].dropped = true;
    }
}

void Borrow::declare(const VarInfo* v, VState st) {
    s_.v[v] = std::move(st);
    scopes_.back().vars.push_back(v);
    if (owner(v)) {
        Scope& sc = scopes_.back();
        const Stmt* last = lastUse(v, sc.at);
        sc.lastUse[v] = last;
    }
}

// The variables of a scope die: whoever still points into them is left dangling.

void Borrow::leave(Flow& flow, const std::vector<const VarInfo*>& vars) {
    if (!flow.live) return;
    const std::set<const VarInfo*> gone(vars.begin(), vars.end());
    for (auto& [w, st] : flow.v) {
        if (gone.contains(w)) continue;
        for (auto it = st.borrows.begin(); it != st.borrows.end();) {
            if (!it->ext && gone.contains(it->root) && !isStaticVar(it->root)) {
                st.poison = q(w) + " points into " + q(it->root) + ", which no longer exists here";
                st.poisonIsError = owner(it->root) || arena(it->root) || w->type.k == TK::Slice;
                it = st.borrows.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (const VarInfo* v : vars) {
        flow.v.erase(v);
        for (auto it = flow.p.lower_bound({v, ""}); it != flow.p.end() && it->first.first == v;) it = flow.p.erase(it);
        for (auto it = flow.dangles.lower_bound({v, ""}); it != flow.dangles.end() && it->first.first == v;)
            it = flow.dangles.erase(it);
    }
}

// Leaving the scope at `depth`: its deferred statements run, last one first.
void Borrow::runDefers(size_t depth) {
    const std::vector<Stmt*> list = scopes_[depth].defers;  // a copy: walking one opens scopes
    for (size_t k = list.size(); k-- > 0 && s_.live;) stmt(*list[k]->body);
}

void Borrow::endScope(Stmt& blockStmt) {
    if (s_.live) runDefers(scopes_.size() - 1);
    Scope& sc = scopes_.back();
    if (s_.live) {
        for (size_t k = sc.vars.size(); k-- > 0;) {
            const VarInfo* v = sc.vars[k];
            if (ownsLive(v)) {
                if (report_) addUnique(blockStmt.dropEnd, v);
                s_.v[v].dropped = true;
            }
        }
        if (scopes_.size() == 1) atExit({});
        leaks(sc.vars, {});
        dangleGone(sc.vars);
    }
    leave(s_, sc.vars);
    scopes_.pop_back();
}

// return/break/continue: free what the scopes from `depth` on still own.

void Borrow::jumpOut(Stmt& s, size_t depth) {
    for (size_t d = scopes_.size(); d-- > depth;) {
        runDefers(d);
        Scope& sc = scopes_[d];
        for (size_t k = sc.vars.size(); k-- > 0;) {
            const VarInfo* v = sc.vars[k];
            if (ownsLive(v) && report_) addUnique(s.dropBefore, v);
        }
    }
    const std::vector<const VarInfo*> gone = varsFrom(depth);
    leaks(gone, s.loc);
    if (depth) dangleGone(gone);  // on a return, atExit says it
}

// `goto` in a function with owned<T>/defer: only out to an enclosing block (or within one), never past
// an owner or a `defer` of the label's block, so the frees and defers left behind are known here.
void Borrow::gotoOut(Stmt& s) {
    for (size_t d = scopes_.size(); d-- > 0;) {
        if (!scopes_[d].stmts) continue;  // for-init, switch: no labels of their own
        const auto& list = *scopes_[d].stmts;
        size_t li = 0;
        while (li < list.size() && !(list[li]->k == SK::Label && list[li]->name == s.name)) li++;
        if (li == list.size()) continue;
        const size_t at = scopes_[d].at;
        for (size_t i = std::min(li, at) + 1; i < std::max(li, at); i++) {
            const Stmt& p = *list[i];
            if (p.k == SK::Defer || (p.k == SK::Decl && P_.owns(p.type)) ||
                (p.k == SK::Expr && p.e->k == EK::Assign && p.e->declares && P_.owns(p.e->kids[0]->type))) {
                err(s.loc, "goto " + s.name + " jumps over " + (p.k == SK::Defer ? "a defer" : "an owned<T> declaration"));
                return;
            }
        }
        size_t out = 0;
        for (size_t k = d + 1; k < scopes_.size(); k++) out += scopes_[k].defers.size();
        if (report_) s.defersOut = out;
        jumpOut(s, d + 1);
        leave(s_, varsFrom(d + 1));
        return;
    }
    err(s.loc, "goto " + s.name + " jumps into a block: not supported in a function with owned<T> or defer");
}

std::vector<const VarInfo*> Borrow::varsFrom(size_t depth) {
    std::vector<const VarInfo*> out;
    for (size_t d = depth; d < scopes_.size(); d++) out.insert(out.end(), scopes_[d].vars.begin(), scopes_[d].vars.end());
    return out;
}

}  // namespace hn
