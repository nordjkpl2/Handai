// Walks each function following the flow. No lifetime annotations: we infer what a function does
// with its params (take, return, keep, free) from the body, and repeat until nothing changes.
// Errors only for our stuff (slices, owned<T>). Plain C pointers get a warning at most.
#include "borrow_impl.hpp"
#include "../lint/dead_code.hpp"
#include "../lint/eval_order.hpp"
#include "../parser/walk.hpp"

#include <algorithm>

namespace hn {

std::vector<Diag> Borrow::run() {
    collectConsts();
    for (auto& f : P_.funcs) {
        Summary& s = sum_[&f];
        const size_t n = f.params.size();
        s.takes.assign(n, 0);
        s.ret.assign(n, 0);
        s.keeps.assign(n, 0);
        s.frees.assign(n, 0);
        s.exits.assign(n, 0);
        s.same.assign(n, 0);
        for (size_t i = 0; i < n; i++) s.takes[i] = f.params[i].mode == PMode::Take;
    }
    inferTakes();
    for (int round = 0; round < 8; round++) {  // summaries only grow, so this stops early
        bool changed = false;
        for (auto& f : P_.funcs) {
            if (!f.body || f.fromHeader) continue;
            const Summary before = sum_[&f];
            walkFunction(f, false);
            changed |= before != sum_[&f];
        }
        if (!changed) break;
    }
    for (auto& f : P_.funcs)
        if (f.body && !f.fromHeader) walkFunction(f, true);
    std::stable_sort(diags_.begin(), diags_.end(), [](const Diag& a, const Diag& b) {
        return std::tie(a.loc.file, a.loc.line, a.loc.col) < std::tie(b.loc.file, b.loc.line, b.loc.col);
    });
    return std::move(diags_);
}

// ---- diagnostics ----

void Borrow::diag(bool error, Loc l, const std::string& m) {
    if (!report_) return;
    if (seen_.insert({l.file, l.line, l.col, m}).second) diags_.push_back({error, l, m});
}

bool Borrow::ownsLive(const VarInfo* v) {
    if (!owner(v)) return false;
    auto it = s_.v.find(v);
    return it != s_.v.end() && !it->second.moved && !it->second.dropped;
}

// ---- `take` inference ----
// owned<T> param the body moves on (store, return, pass to a taker) => taken

void Borrow::inferTakes() {
    for (bool changed = true; changed;) {
        changed = false;
        for (auto& f : P_.funcs) {
            if (!f.body || f.fromHeader) continue;
            for (size_t i = 0; i < f.params.size(); i++) {
                const Param& p = f.params[i];
                if (sum_[&f].takes[i] || !P_.owns(p.type) || p.mode == PMode::Mut || !p.var) continue;
                if (movedIn(*f.body, p.var, f)) {
                    sum_[&f].takes[i] = 1;
                    changed = true;
                }
            }
        }
    }
}

bool Borrow::movedIn(const Expr& e, const VarInfo* v) {
    if (e.k == EK::Assign && e.text == "=" && P_.owns(e.kids[0]->type) && isVar(*e.kids[1], v)) return true;
    if (e.k == EK::Call && e.target) {
        const Summary& s = sum_[e.target];
        for (size_t i = 1; i < e.kids.size() && i - 1 < s.takes.size(); i++)
            if (s.takes[i - 1] && isVar(*e.kids[i], v)) return true;
    }
    for (auto& k : e.kids)
        if (k && movedIn(*k, v)) return true;
    return false;
}

bool Borrow::movedIn(const Stmt& s, const VarInfo* v, const Func& f) {
    if (s.k == SK::Decl && P_.owns(s.type) && s.e && isVar(*s.e, v)) return true;
    if (s.k == SK::Return && s.e && P_.owns(f.ret) && isVar(*s.e, v)) return true;
    if ((s.e && movedIn(*s.e, v)) || (s.step && movedIn(*s.step, v))) return true;
    for (auto& c : s.stmts)
        if (movedIn(*c, v, f)) return true;
    return (s.init && movedIn(*s.init, v, f)) || (s.body && movedIn(*s.body, v, f)) || (s.els && movedIn(*s.els, v, f));
}

// ---- function ----

bool Borrow::hasStmtExpr(const Expr& e) {
    if (e.k == EK::StmtExpr) return true;
    for (auto& k : e.kids)
        if (k && hasStmtExpr(*k)) return true;
    return false;
}

// `opaque`: something whose effect on memory we cannot follow, and where it is.

namespace {
// 0: not a conditional; 1: #if/#ifdef/#ifndef; 2: #else/#elif; 3: #endif
int condKind(const Stmt& s) {
    if (s.k != SK::Directive) return 0;
    const size_t i = s.name.find_first_not_of("# \t");
    if (i == std::string::npos) return 0;
    if (s.name.compare(i, 5, "endif") == 0) return 3;
    if (s.name.compare(i, 2, "el") == 0) return 2;
    return s.name.compare(i, 2, "if") == 0 ? 1 : 0;
}
}  // namespace

bool Borrow::isIf(const Stmt& s) { return condKind(s) == 1; }

// The statements of `#if ... #endif` from list[i]: the walk sees every branch one after the other, so it is
// right only if none of them declares an owner or a defer, jumps, or names an owned value. Moves i to #endif.
bool Borrow::ifRegion(const std::vector<StmtP>& list, size_t& i, Loc& where) {
    bool ok = true;
    Walk w;
    w.onStmt = [&](const Stmt& s) {
        const bool bad = s.k == SK::Defer || s.k == SK::Return || s.k == SK::Break || s.k == SK::Continue ||
                         s.k == SK::Goto || (s.k == SK::Decl && P_.owns(s.type));
        if (bad && ok) ok = false, where = s.loc;
    };
    w.onExpr = [&](const Expr& e, const Expr*) {
        if (P_.owns(e.type) && ok) ok = false, where = e.loc;
    };
    for (int depth = 0; i < list.size(); i++) {
        const int k = condKind(*list[i]);
        depth += k == 1 ? 1 : k == 3 ? -1 : 0;
        if (!depth) break;
        if (!k) w.stmt(*list[i]);
    }
    return ok;
}

void Borrow::scan(const Stmt& s, const char*& opaque, bool& hasOwned, bool& hasDefer, bool& hasGoto, Loc& where) {
    const char* found = nullptr;
    if (s.k == SK::Goto) {
        hasGoto = true;
        if (s.e) found = "a computed goto";  // `goto *p`: no telling where it lands
    }
    if ((s.e && hasStmtExpr(*s.e)) || (s.step && hasStmtExpr(*s.step))) found = "({ ... })";
    if (s.asWritten && !P_.cpp) found = "code hn cannot read";  // it may leave the block
    if (found) { opaque = found; where = s.loc; }
    hasDefer |= s.k == SK::Defer;
    if ((s.k == SK::Decl && P_.owns(s.type)) ||
        (s.k == SK::Expr && s.e->k == EK::Assign && s.e->declares && P_.owns(s.e->kids[0]->type)))
        hasOwned = true;
    for (size_t i = 0; i < s.stmts.size(); i++) {
        if (isIf(*s.stmts[i])) {
            hasIf_ = true;
            Loc at = s.stmts[i]->loc;
            if (!ifRegion(s.stmts, i, at)) { opaque = "#if around an owned<T>, a defer or a jump"; where = at; }
            if (i == s.stmts.size()) break;  // its #endif is inside another statement
        }
        scan(*s.stmts[i], opaque, hasOwned, hasDefer, hasGoto, where);
    }
    if (s.init) scan(*s.init, opaque, hasOwned, hasDefer, hasGoto, where);
    if (s.body) scan(*s.body, opaque, hasOwned, hasDefer, hasGoto, where);
    if (s.els) scan(*s.els, opaque, hasOwned, hasDefer, hasGoto, where);
}

void Borrow::walkFunction(Func& f, bool report) {
    fn_ = &f;
    report_ = report;
    gotos_.clear();
    info_.clear();
    ids_.clear();
    constVars_.clear();
    lengths_.clear();
    closures_.clear();
    shared_.clear();
    spawned_.clear();
    fresh_.clear();
    running_.clear();
    addressed_.clear();
    // recomputed each walk
    Summary& sum = summary();
    sum.frees.assign(f.params.size(), 0);
    sum.freesPath.clear();
    sum.exits.assign(f.params.size(), 0);
    sum.moves.clear();
    sum.fresh.clear();
    sum.stashes.clear();
    sum.writes.clear();
    const char* opaque = nullptr;
    hasIf_ = false;
    bool hasOwned = false, hasDefer = false, hasGoto = false;
    Loc where = f.loc;
    scan(*f.body, opaque, hasOwned, hasDefer, hasGoto, where);
    for (size_t i = 0; i < f.params.size(); i++) hasOwned |= P_.owns(f.params[i].type) && summary().takes[i];
    heapWarnings_ = !opaque && !hasIf_;  // both sides of an #if are walked: a free in each looks like two
    cleanups_ = hasOwned || hasDefer;  // a plain goto then frees and defers like break (gotoOut)
    if (cleanups_ && opaque)
        err(where, std::string(opaque) + " is not supported yet in a function with " + (hasOwned ? "owned<T> values" : "defer"));
    if (hasGoto) {  // once to learn what jumps back, then for real
        report_ = false;
        walkBody(f);
        report_ = report;
        shared_.clear();  // threads are counted by the walk that reports
        spawned_.clear();
        running_.clear();
        sum.freesPath.clear();  // counted per way out: not twice
        sum.exits.assign(f.params.size(), 0);
    }
    walkBody(f);
}

void Borrow::walkBody(Func& f) {
    s_ = {};
    scopes_.clear();
    jumps_.clear();
    ranges_.clear();
    cond_ = branch_ = 0;
    scopes_.push_back({});
    scopes_.back().stmts = &f.body->stmts;
    for (auto& p : f.params) {
        if (!p.var) continue;
        VState st;
        const bool own = P_.owns(p.type) && takesParam(p.var);
        if (!own && carries(p.type)) st.borrows = {{p.var, true}};
        s_.v[p.var] = st;
        scopes_.back().vars.push_back(p.var);
        if (!own && (p.type.ptrlike() || p.type.k == TK::Slice)) {  // whatever the caller points at
            const int id = object(p.var, "", f.loc, true);
            s_.p[{p.var, ""}].objs = {id};
            adopt(id, {p.var, ""});
        }
        if (own) {
            if (report_) addUnique(f.owns, p.var);
            const Stmt* last = lastUse(p.var, 0);
            scopes_.back().lastUse[p.var] = last;
            if (!last && !pinnedOf_[fn_].contains(p.var)) {  // never used: free on entry
                if (report_) addUnique(f.dropStart, p.var);
                s_.v[p.var].dropped = true;
            }
        }
    }
    for (size_t i = 0; i < f.body->stmts.size(); i++) step(*f.body->stmts[i], i);
    endScope(*f.body);
}

std::vector<Diag> borrowCheck(Program& prog, bool strict) {
    std::vector<Diag> found = Borrow(prog).run();
    if (strict)
        for (Diag& d : found) d.error = true;  // memory only: the lint below stays warnings
    std::vector<Diag> dead = deadChecks(prog);  // warnings about checks that do nothing
    found.insert(found.end(), dead.begin(), dead.end());
    std::vector<Diag> order = orderChecks(prog);  // arguments whose result depends on gcc vs clang
    found.insert(found.end(), order.begin(), order.end());
    std::stable_sort(found.begin(), found.end(), [](const Diag& a, const Diag& b) {
        return std::tie(a.loc.file, a.loc.line, a.loc.col) < std::tie(b.loc.file, b.loc.line, b.loc.col);
    });
    return found;
}

}  // namespace hn
