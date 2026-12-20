// Uses, moves, and pointers stored or handed on.
#include "borrow_impl.hpp"

#include <algorithm>

namespace hn {

// ---- uses, moves, stores ----

void Borrow::use(const VarInfo* v, Loc l) {
    auto it = s_.v.find(v);
    if (it == s_.v.end()) return;
    VState& st = it->second;
    uses_[v]++;
    if (st.moved && owner(v) && !movedNow_.contains(v))  // moved in this same expression: full() says it
        err(l, "use of moved value " + q(v) + " (moved at " + ln(st.movedAt) + ")");
    if (!st.poison.empty()) {
        diag(st.poisonIsError, l, st.poison);
        st.poison.clear();
    }
}

void Borrow::noteAliases(const VarInfo* v, const Origins& o) {
    for (const Origin& x : o)
        if (!x.ext && x.root != v && P_.owns(x.root->type)) aliasesOf_[fn_][x.root].insert(v);
}

void Borrow::poisonBorrowers(const VarInfo* root, const std::string& why) {
    for (auto& [w, st] : s_.v) {
        if (w == root || !st.borrows.contains({root, false})) continue;
        st.poison = q(w) + " points into " + q(root) + ", which " + why;
        st.poisonIsError = true;
        st.borrows.erase({root, false});
    }
}

// A value whose ownership passes on: into `dest`, or (null) to a taker or the caller. Returns what it holds.

Origins Borrow::moveFrom(Expr& e, const VarInfo* dest) {
    if (!dest) {  // the taker or the caller would free() it, not knowing better
        const std::string freedBy = e.k == EK::OwnedNew ? e.text : e.k == EK::Ident && e.var ? e.var->deleter : "";
        if (!freedBy.empty())
            err(e.loc, "this value is freed by " + freedBy + ", so it can only be lent: it cannot be returned or taken");
    }
    if (e.k == EK::Member && e.type.k == TK::Owned) {  // the struct would free it again
        err(e.loc, "cannot move an owned<T> out of a field: lend *" + e.member + " or set a new one");
        return evalValue(e);
    }
    if (e.k == EK::Ident && e.var && P_.owns(e.var->type)) {
        const VarInfo* v = e.var;
        use(v, e.loc);
        if (cond_) err(e.loc, "cannot move " + q(v) + " inside &&, || or ?: (use an if)");
        if (!owner(v)) {
            err(e.loc, q(v) + " is only borrowed here ('mut'): declare it 'take' to give it away");
            return {};
        }
        VState& st = s_.v[v];
        const Origins held = st.borrows;
        st.moved = true;
        st.movedAt = e.loc;
        if (report_) e.moved = true;
        movedNow_[v] = e.loc;
        if (dest && dest != v) {  // the same memory under a new name: borrows follow it
            for (auto& [w, other] : s_.v)
                if (other.borrows.erase({v, false})) {
                    other.borrows.insert({dest, false});
                    aliasesOf_[fn_][dest].insert(w);
                }
            if (pinnedOf_[fn_].contains(v)) pinnedOf_[fn_].insert(dest);
        } else if (!dest) {
            poisonBorrowers(v, "was moved away at " + ln(e.loc));
        }
        return held;
    }
    return evalValue(e);
}

// A pointer value ends up somewhere that outlives this statement's view of it.

void Borrow::escape(const Origins& value, const Origins& into, Loc l, const Type& type) {
    for (const Origin& o : value) {
        if (o.ext) {
            if (o.root->param < 0) continue;
            const size_t from = (size_t)o.root->param;
            bool intoParam = false;
            for (const Origin& t : into)
                if (t.ext && t.root->param >= 0) {
                    summary().flows.insert({(int)from, t.root->param});
                    intoParam = true;
                }
            if (!intoParam) summary().keeps[from] = 1;
        } else if (!isStaticVar(o.root)) {
            if (owner(o.root)) pinnedOf_[fn_].insert(o.root);
            if (owner(o.root) || arena(o.root) || type.k == TK::Slice)
                err(l, "this stores a pointer into " + q(o.root) + " somewhere that outlives it");
        }
    }
}

// passed to opaque code (C lib, fn pointer): may be kept

void Borrow::unseen(const Origins& value) {
    for (const Origin& o : value) {
        if (o.ext) {
            if (o.root->param >= 0) summary().keeps[(size_t)o.root->param] = 1;
        } else if (owner(o.root)) {
            pinnedOf_[fn_].insert(o.root);
        }
    }
}

// `into` is the memory written, `value` what the stored pointer points at.

void Borrow::store(const Origins& into, const Origins& value, Loc l, const Type& type) {
    if (value.empty()) return;
    if (into.empty()) {  // through a plain C pointer: unchecked, as in C
        unseen(value);
        return;
    }
    for (const Origin& t : into) {
        if (t.ext || isStaticVar(t.root)) {
            escape(value, into, l, type);
        } else {
            unite(s_.v[t.root].borrows, value);
            noteAliases(t.root, value);
        }
    }
}

}  // namespace hn
