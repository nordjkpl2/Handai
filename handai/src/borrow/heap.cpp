// Tracks raw C memory: which allocation each var/field/element points at, on every path. Only warns
// (except slices into freed memory, those are ours so it's an error).
// "object" = one allocation (live, freed, maybe freed). "place" = something that can point at one.
// Pointers from the caller get a symbolic object, so they're checked but never count as our leak.
// Here: where things point. What happens to them is in heap_events.cpp.
#include <algorithm>
#include <cstdint>

#include "heap_util.hpp"

namespace hn {

std::string Borrow::indexTag(const VarInfo* i) { return "\1" + std::to_string(reinterpret_cast<std::uintptr_t>(i)) + "\1"; }

std::string Borrow::named(const Place& p) {
    std::string out = p.first->name;
    bool hidden = false;
    for (char c : p.second) {
        if (c == '\1') hidden = !hidden;
        else if (!hidden) out += c;
    }
    return out;
}

std::string Borrow::written(const Expr& e) {
    const Expr& x = stripCasts(e);
    if (x.k == EK::Member) return written(*x.kids[0]) + x.text + x.member;
    if (x.k == EK::Index) return written(*x.kids[0]) + "[" + written(*x.kids[1]) + "]";
    if (x.k == EK::Unary && x.text == "*") return "*" + written(*x.kids[0]);
    return x.text;
}

Place Borrow::home(const Place& p) const {
    auto it = s_.p.find(p);
    if (it == s_.p.end() || it->second.objs.size() != 1 || it->second.unknown || it->second.interior) return p;
    const Place& first = info_[(size_t)*it->second.objs.begin()].home;
    if (!first.first || first == p) return p;
    auto at = s_.p.find(first);
    return at != s_.p.end() && at->second.objs == it->second.objs ? first : p;
}

// What a forgotten element held is still in the array: not ours to call a leak.
void Borrow::indexChanged(const VarInfo* i) {
    const std::string tag = indexTag(i);
    for (auto it = s_.p.begin(); it != s_.p.end();) {
        if (it->first.second.find(tag) == std::string::npos) { ++it; continue; }
        escapeObjs(it->second.objs);
        it = s_.p.erase(it);
    }
}

void Borrow::forgetElements(const VarInfo* base, const std::string& keep) {
    for (auto it = s_.p.lower_bound({base, ""}); it != s_.p.end() && it->first.first == base;) {
        const std::string& path = it->first.second;
        const bool element = path.find('[') != std::string::npos && path != keep &&
                             (path.find('\1') != std::string::npos || keep.find('\1') != std::string::npos || keep.empty());
        if (!element) { ++it; continue; }
        escapeObjs(it->second.objs);
        it = s_.p.erase(it);
    }
}

bool Borrow::placeOf(const Expr& e, Place& p, bool* through) const {
    const Expr& x = stripCasts(e);
    switch (x.k) {
        case EK::Ident:
            if (!x.var || x.var->ref || x.var->isConstexpr || x.var->type.k == TK::Owned) return false;
            p = {x.var, ""};
            if (through) *through = x.var->byRef();
            return true;
        case EK::Member: {
            const Expr& base = *x.kids[0];
            if (base.type.k == TK::Owned || base.type.k == TK::Slice) return false;
            if (!placeOf(base, p, through) || segments(p.second) >= 2) return false;
            if (x.text == "->") p = home(p);
            p.second += x.text + x.member;
            if (through && x.text == "->") *through = true;
            return true;
        }
        case EK::Index: {
            long long k = 0;
            const Expr& at = stripCasts(*x.kids[1]);
            std::string index;
            if (constant(at, k)) index = std::to_string(k);
            else if (at.k == EK::Ident && at.var && !isStaticVar(at.var) && !at.var->byRef() && at.type.integral())
                index = indexTag(at.var) + at.text;  // the tag is not printed (named)
            if (x.kids[0]->type.k == TK::Slice || index.empty()) return false;
            if (!placeOf(*x.kids[0], p, through) || segments(p.second) >= 2) return false;
            if (x.kids[0]->type.k != TK::Array) p = home(p);
            p.second += "[" + index + "]";
            if (through && x.kids[0]->type.k != TK::Array) *through = true;
            return true;
        }
        case EK::Unary:
            if (x.text != "*" || !placeOf(*x.kids[0], p, through) || segments(p.second) >= 2) return false;
            p = home(p);
            p.second += "*";
            if (through) *through = true;
            return true;
        default: return false;
    }
}

// The object born at `site`. When the same site runs again (a loop), whoever still points at the previous one
// keeps it, with its state, under a second name.
int Borrow::object(const void* site, const std::string& path, Loc at, bool symbolic) {
    auto named = [&](const std::string& key) {
        auto it = ids_.find({site, key});
        if (it != ids_.end()) return it->second;
        info_.push_back({at, "free", symbolic, -1, "", {}});
        return ids_[{site, key}] = (int)info_.size() - 1;
    };
    const int id = named(path);
    auto state = s_.o.find(id);
    if (state != s_.o.end()) {
        std::vector<Held*> holders;
        for (auto& [q, h] : s_.p)
            if (h.objs.count(id)) holders.push_back(&h);
        if (!holders.empty()) {
            const int older = named(path + "#");
            info_[(size_t)older] = info_[(size_t)id];
            bool used = false;
            for (auto& [q, h] : s_.p) used |= h.objs.count(older) > 0;
            if (used && s_.o[older].life != s_.o[id].life) s_.o[older].life = Life::Maybe;
            else if (!used) s_.o[older] = s_.o[id];
            for (Held* h : holders) {
                h->objs.erase(id);
                h->objs.insert(older);
            }
        }
    }
    s_.o[id] = {};
    s_.o[id].escaped = symbolic;
    return id;
}

Held* Borrow::heldAt(const Place& p) {
    auto it = s_.p.find(p);
    return it == s_.p.end() ? nullptr : &it->second;
}

bool Borrow::heldElsewhere(int id, const Place& except) const {
    for (auto& [q, h] : s_.p)
        if (!under(q, except) && h.objs.count(id)) return true;
    return false;
}

// allocating call: malloc, fopen, or ours returning one
bool Borrow::allocates(const Expr& e, std::string& deleter) {
    const Expr& x = stripCasts(e);
    if (x.k != EK::Call) return false;
    if (isAlloc(x)) {
        deleter = releaserOf(cName(x));
        return true;
    }
    if (!x.target || !x.target->body || x.target->fromHeader) return false;
    for (char r : sum_[x.target].ret)
        if (r) return false;  // it may hand back what it was given (`s = grow(s)`): not surely new
    deleter = sum_[x.target].fresh;
    return !deleter.empty();
}

// pointees of an already-walked expression
Held Borrow::valueOf(const Expr& e) {
    const Expr& x = stripCasts(e);
    Held h;
    if (isNullValue(x)) {
        h.null = true;
        return h;
    }
    std::string deleter;
    if (allocates(x, deleter)) {
        std::vector<int> replaces;
        if (cName(x) == "realloc" && x.kids.size() == 3) {
            const Held old = valueOf(*x.kids[1]);
            replaces.assign(old.objs.begin(), old.objs.end());
        }
        const int id = object(&x, "", x.loc, false);
        for (int& old : replaces)
            if (old == id && ids_.count({&x, "#"})) old = ids_[{&x, "#"}];
        info_[(size_t)id].deleter = deleter;
        info_[(size_t)id].replaces = replaces;
        countAlloc(x, id);
        h.objs = {id};
        return h;
    }
    switch (x.k) {
        case EK::Str: h.notHeap = "is a string literal"; return h;
        case EK::Ident:
            if (!x.var && (x.text == "free" || x.text == "fclose")) {  // `release = free`
                h.releases = x.text;
                return h;
            }
            if (x.var && x.var->type.k == TK::Array) {
                h.notHeap = "is the array '" + x.var->name + "'";
                return h;
            }
            break;
        case EK::Unary:
            if (x.text == "&") {  // &x, &s.f, &a[i] are the variable itself; &p->f, &p[i] are inside what p points at
                const Expr* base = x.kids[0].get();
                while ((base->k == EK::Member && base->text == ".") || (base->k == EK::Index && base->kids[0]->type.k == TK::Array))
                    base = base->kids[0].get();
                if (base->k == EK::Ident) {
                    if (base->var && !base->var->ref && !base->var->byRef() && base->var->type.k != TK::Owned)
                        h.notHeap = "points at '" + base->var->name + "'";
                    return h;
                }
                if (base->k == EK::Member || base->k == EK::Index || (base->k == EK::Unary && base->text == "*")) {
                    h = valueOf(*base->kids[0]);
                    h.interior = !(base->k == EK::Unary && base == x.kids[0].get());
                }
                return h;
            }
            if (x.text == "++" || x.text == "--") {
                h = valueOf(*x.kids[0]);
                h.interior = true;
                return h;
            }
            break;
        case EK::Postfix: return valueOf(*x.kids[0]);
        case EK::Binary:
            if (x.text == ",") return valueOf(*x.kids[1]);
            if (x.text == "?:") {
                h = valueOf(*x.kids[0]);
                merge(h, valueOf(*x.kids[1]));
                return h;
            }
            if (x.text == "+" || x.text == "-") {
                const Expr& a = *x.kids[0];
                const Expr& b = *x.kids[1];
                const bool left = a.type.ptrlike() || a.type.k == TK::Array;
                if (!left && !(b.type.ptrlike() || b.type.k == TK::Array)) return h;
                h = valueOf(left ? a : b);
                long long k = 0;
                if (!constant(left ? b : a, k) || k != 0) h.interior = true;
            }
            return h;
        case EK::Ternary: {
            h = valueOf(*x.kids[1]);
            merge(h, valueOf(*x.kids[2]));
            return h;
        }
        case EK::Assign: {  // `p = q = malloc(n)`: what `q` now holds, not a second allocation
            Place to;
            if (x.text == "=" && placeOf(*x.kids[0], to))
                if (const Held* h = heldAt(to)) return *h;
            return valueOf(*x.kids[x.text == "=" ? 1 : 0]);
        }
        case EK::SliceOp:
            if (x.kids[0]->type.k == TK::Array) return h;
            h = valueOf(*x.kids[0]);
            if (x.member.find('l') != std::string::npos) h.interior = true;
            return h;
        case EK::Member:
            if (x.kids[0]->type.k == TK::Slice && x.member == "ptr") return valueOf(*x.kids[0]);
            break;
        case EK::Call: {
            const Func* f = x.target && x.target->body && !x.target->fromHeader ? x.target : nullptr;
            if (!f) return h;
            const std::vector<char> ret = sum_[f].ret, frees = sum_[f].frees, same = sum_[f].same;
            if (!sum_[f].fresh.empty()) {  // new memory or one of the arguments: no telling which
                h.unknown = true;
                h.maybeNew = sum_[f].fresh;
                return h;
            }
            for (size_t i = 0; i < ret.size() && i + 1 < x.kids.size(); i++)
                if (ret[i] && (!same[i] || (frees[i] & 1))) {
                    h.unknown = true;  // found through the argument, or what took its place
                } else if (ret[i]) {
                    const Held a = valueOf(*x.kids[i + 1]);
                    h.objs.insert(a.objs.begin(), a.objs.end());
                }
            return h;
        }
        default: break;
    }
    Place p;
    if (!placeOf(x, p)) return h;
    if (const Held* found = heldAt(p)) return *found;
    // unseen pointer field: name it so aliases are tracked
    if (x.type.ptrlike() && !p.second.empty() && p.second[0] == '.') {
        const int id = object(p.first, p.second, x.loc, true);
        s_.p[p].objs = {id};
        adopt(id, p);
        return s_.p[p];
    }
    return h;
}

void Borrow::forget(const Place& root) {
    for (auto it = s_.p.lower_bound(root); it != s_.p.end() && it->first.first == root.first;)
        it = under(it->first, root) ? s_.p.erase(it) : std::next(it);
    for (auto it = s_.dangles.lower_bound(root); it != s_.dangles.end() && it->first.first == root.first;)
        it = under(it->first, root) ? s_.dangles.erase(it) : std::next(it);
}

}  // namespace hn
