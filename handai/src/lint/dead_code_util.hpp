#pragma once
// What the dead-code walk (dead.cpp) needs to look at an expression or statement: the facts it keeps, how to name
// and compare expressions, and the traversals. Free functions, no state.
#include <climits>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

#include "../parser/ast.hpp"

namespace hn::lint {

struct Iv { long long lo = LLONG_MIN, hi = LLONG_MAX; };
struct NonNull { int line; bool used; };  // used: it was dereferenced there; else a test there ruled out null

struct State {
    std::map<const VarInfo*, Iv> iv;
    std::map<const VarInfo*, NonNull> nn;
    void kill(const VarInfo* v) { iv.erase(v); nn.erase(v); }
    void clear() { iv.clear(); nn.clear(); }
};

inline bool isRel(const std::string& o) { return o == "<" || o == "<=" || o == ">" || o == ">=" || o == "=="|| o == "!="; }

inline std::string flip(const std::string& o) {  // `5 < x` is `x > 5`
    return o == "<" ? ">" : o == "<=" ? ">=" : o == ">" ? "<" : o == ">=" ? "<=" : o;
}

inline std::string negate(const std::string& o) {
    return o == "<" ? ">=" : o == "<=" ? ">" : o == ">" ? "<=" : o == ">=" ? "<" : o == "==" ? "!=" : "==";
}

inline std::string show(const Expr& e) {
    auto kid = [&](size_t i) { return i < e.kids.size() && e.kids[i] ? show(*e.kids[i]) : std::string("..."); };
    switch (e.k) {
        case EK::Ident: case EK::Int: case EK::Float: return e.text;
        case EK::Member: return kid(0) + e.text + e.member;
        case EK::Index: return kid(0) + "[" + kid(1) + "]";
        case EK::Unary: return e.text + kid(0);
        case EK::Binary: return kid(0) + " " + e.text + " " + kid(1);
        case EK::Cast: return "(" + e.ctype.c + ")" + kid(0);
        default: return "...";
    }
}

// Same value, no side effects: both sides of `x + 100 < x` are one thing.
inline bool same(const Expr& a, const Expr& b) {
    if (a.k != b.k || a.text != b.text || a.member != b.member || a.kids.size() != b.kids.size()) return false;
    switch (a.k) {
        case EK::Ident: if (a.var != b.var) return false; break;
        case EK::Int: case EK::Member: case EK::Index: break;
        case EK::Unary: if (a.text == "++" || a.text == "--") return false; break;
        case EK::Binary: break;
        default: return false;
    }
    for (size_t i = 0; i < a.kids.size(); i++)
        if (!a.kids[i] || !b.kids[i] || !same(*a.kids[i], *b.kids[i])) return false;
    return true;
}

inline bool intLit(const Expr& e, long long& v) {
    if (e.k == EK::Int) {
        char* end = nullptr;
        const unsigned long long u = std::strtoull(e.text.c_str(), &end, 0);
        if (end == e.text.c_str() || u > (unsigned long long)LLONG_MAX) return false;
        v = (long long)u;
        return true;
    }
    if (e.k == EK::Unary && e.text == "-" && e.kids.size() == 1 && e.kids[0] && e.kids[0]->k == EK::Int) {
        if (!intLit(*e.kids[0], v)) return false;
        v = -v;
        return true;
    }
    return false;
}

inline bool nullLit(const Expr& e) {
    if (e.k == EK::Ident) return e.text == "NULL" || e.text == "nullptr";
    if (e.k == EK::Cast && e.kids.size() == 1 && e.kids[0]) return nullLit(*e.kids[0]);
    long long v;
    return intLit(e, v) && v == 0;
}

// ---- generic traversal ----

template <class F> void eachStmt(const Stmt& s, F& f);

template <class F> void eachExpr(const Expr& e, F& f) {
    f(e);
    for (auto& k : e.kids)
        if (k) eachExpr(*k, f);
    if (e.body) eachStmt(*e.body, f);
}

template <class F> void eachStmt(const Stmt& s, F& f) {
    if (s.k == SK::Struct || s.k == SK::Enum || s.k == SK::Typedef) return;
    for (auto& c : s.stmts)
        if (c) eachStmt(*c, f);
    for (const Expr* e : {s.e.get(), s.step.get(), s.bits.get()})
        if (e) eachExpr(*e, f);
    for (const Stmt* c : {s.init.get(), s.body.get(), s.els.get()})
        if (c) eachStmt(*c, f);
}

// What a statement or expression assigns (plain variables only).
struct Assigned {
    std::set<const VarInfo*> vars;
    void operator()(const Expr& e) {
        if (e.k == EK::Assign || ((e.k == EK::Unary || e.k == EK::Postfix) && (e.text == "++" || e.text == "--")))
            if (!e.kids.empty() && e.kids[0] && e.kids[0]->k == EK::Ident && e.kids[0]->var) vars.insert(e.kids[0]->var);
    }
};

inline void assignedStmt(const Stmt& s, Assigned& a) {
    struct V {
        Assigned& a;
        void operator()(const Expr& e) { a(e); }
    } v{a};
    eachStmt(s, v);
    // declarations with an initializer are new variables; nothing to forget
}

inline bool hasLabel(const Stmt& s) {
    if (s.k == SK::Label || s.k == SK::Case || s.k == SK::Default) return true;
    for (auto& c : s.stmts)
        if (c && hasLabel(*c)) return true;
    for (const Stmt* c : {s.init.get(), s.body.get(), s.els.get()})
        if (c && hasLabel(*c)) return true;
    return false;
}

// The way out of this statement is always a jump: whatever follows it is reached only when it was not entered.
inline bool leaves(const Stmt& s) {
    switch (s.k) {
        case SK::Return: case SK::Break: case SK::Continue: case SK::Goto: return !hasLabel(s);
        case SK::Block: case SK::Group: return !s.stmts.empty() && s.stmts.back() && leaves(*s.stmts.back()) && !hasLabel(s);
        case SK::If: return s.body && s.els && leaves(*s.body) && leaves(*s.els);
        default: return false;
    }
}

}  // namespace hn::lint
