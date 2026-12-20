// Related conditions: `if (x) free(p)` ... `if (!x) use(p)`. What a branch did to an allocation is kept per side,
// under a key naming its condition, until a variable of that key changes. A later test of the same condition,
// or of a flag set to a different constant on each side (`done = 1`), picks that side back.
// Compile time only: nothing reaches the exe.
#include <algorithm>

#include "borrow_impl.hpp"

namespace hn {

namespace {

// `a op k` read as `k op' a`
std::string mirror(const std::string& op) {
    if (op == "<") return ">";
    if (op == ">") return "<";
    if (op == "<=") return ">=";
    if (op == ">=") return "<=";
    return op;
}

bool holds(long long v, const std::string& op, long long k) {
    if (op == "==") return v == k;
    if (op == "!=") return v != k;
    if (op == "<") return v < k;
    if (op == ">") return v > k;
    if (op == "<=") return v <= k;
    return v >= k;
}

}  // namespace

// Its key, and whether the condition is the key itself (true) or its opposite. False: not a test of a local's value.
bool Borrow::condKey(const Expr& c0, std::string& key, bool& pos) const {
    const Expr& c = stripCasts(c0);
    if (c.k == EK::Unary && c.text == "!") {
        if (!condKey(*c.kids[0], key, pos)) return false;
        pos = !pos;
        return true;
    }
    const VarInfo* v = nullptr;
    std::string op = "!=";
    long long k = 0;
    if (c.k == EK::Ident) v = c.var;
    else if (c.k == EK::Binary && (c.text == "==" || c.text == "!=" || c.text == "<" || c.text == ">" || c.text == "<=" || c.text == ">=")) {
        const Expr& l = stripCasts(*c.kids[0]);
        const Expr& r = stripCasts(*c.kids[1]);
        if (l.k == EK::Ident && constant(r, k)) { v = l.var; op = c.text; }
        else if (r.k == EK::Ident && constant(l, k)) { v = r.var; op = mirror(c.text); }
    }
    if (!v || isStaticVar(v) || v->byRef() || addressed_.contains(v) || !v->type.integral()) return false;
    if (auto f = s_.flags.find(v); f != s_.flags.end()) {  // a flag: it says which side of its `if` ran
        const bool t = holds(f->second.ifTrue, op, k), e = holds(f->second.ifFalse, op, k);
        if (t == e) return false;
        key = f->second.key;
        pos = t;
        return true;
    }
    // one key for a test and its opposite: `x > 3` and `x <= 3`, `x == 2` and `x != 2`
    pos = op == "==" || op == "<" || op == ">";
    if (op == "<=") op = ">";
    if (op == ">=") op = "<";
    if (op == "!=") op = "==";
    if (op == "==" && k == 0) { op = "!="; pos = !pos; }  // `x`, `x != 0`, `!x`
    key = indexTag(v) + op + std::to_string(k);
    return true;
}

void Borrow::refine(const Expr& c0, bool truth) {
    const Expr& c = stripCasts(c0);
    if (c.k == EK::Unary && c.text == "!") return refine(*c.kids[0], !truth);
    if (c.k == EK::Binary && (c.text == "&&" || c.text == "||")) {
        if (truth == (c.text == "&&")) {  // both sides came out `truth`
            refine(*c.kids[0], truth);
            refine(*c.kids[1], truth);
        }
        return;
    }
    std::string key;
    bool pos = true;
    if (!condKey(c, key, pos)) return;
    for (auto& [id, o] : s_.o) {
        if (o.guard != key) continue;
        Obj side = *(truth == pos ? o.ifTrue : o.ifFalse);
        side.told |= o.told;
        side.lastLine = std::max(side.lastLine, o.lastLine);
        o = std::move(side);
    }
}

// `r` = join(a, b), where `a` ran when the key came out `pos`. Allocations and constants that differ get linked to it.
void Borrow::link(Flow& r, const Flow& a, const Flow& b, const std::string& key, bool pos) {
    auto side = [&](const Flow& f, int id) {
        Obj o = r.o[id];
        o.guard.clear();
        o.ifTrue = o.ifFalse = nullptr;
        auto it = f.o.find(id);
        bool held = false;
        for (auto& [place, h] : f.p) held |= h.objs.contains(id);
        if (it == f.o.end() || !held) o.absent = true;  // on that side it was never made, or nothing points at it
        else o = it->second;
        return o;
    };
    for (auto& [id, o] : r.o) {
        const Obj x = side(a, id), y = side(b, id);
        if (x.life == y.life && x.absent == y.absent && x.guard == y.guard) continue;
        o.guard = key;
        o.ifTrue = std::make_shared<const Obj>(pos ? x : y);
        o.ifFalse = std::make_shared<const Obj>(pos ? y : x);
    }
    for (auto& [v, n] : a.ints) {
        auto other = b.ints.find(v);
        if (other != b.ints.end() && other->second != n) r.flags[v] = {key, pos ? n : other->second, pos ? other->second : n};
    }
}

void Borrow::unlink(const std::string& part) {
    for (auto& [id, o] : s_.o)
        if (!o.guard.empty() && o.guard.contains(part)) {
            o.guard.clear();
            o.ifTrue = o.ifFalse = nullptr;
        }
    std::erase_if(s_.flags, [&](const auto& f) { return f.second.key.contains(part); });
}

// `v` got a new value: a constant (`value`), or one we do not know (null).
void Borrow::setInt(const VarInfo* v, const Expr* value) {
    unlink(indexTag(v));
    s_.ints.erase(v);
    s_.flags.erase(v);
    long long k = 0;
    if (value && v->type.integral() && !isStaticVar(v) && !v->byRef() && constant(*value, k)) s_.ints[v] = k;
}

}  // namespace hn
