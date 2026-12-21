// Expressions: what each value points into, and assignment. Calls are in call.cpp.
#include "borrow_impl.hpp"

#include <algorithm>

namespace hn {

// ---- expressions: check the uses, return what the value points into ----

Origins Borrow::eval(Expr& e) {
    if (e.k == EK::OwnedNew || (e.k == EK::Call && e.type.k == TK::Owned))
        err(e.loc, "this owned value is not stored anywhere, so nothing could free it: put it in a variable first");
    return evalValue(e);
}

// The memory an lvalue lives in.

Origins Borrow::place(Expr& e) {
    switch (e.k) {
        case EK::Ident:
            if (!e.var) return {};
            use(e.var, e.loc);
            if (e.var->ref) return s_.v[e.var].borrows;
            return {{e.var, e.var->byRef()}};
        case EK::Member: {
            if (e.kids[0]->type.k != TK::Owned && e.text != "->") return place(*e.kids[0]);
            taking_ = false;
            const Origins r = eval(*e.kids[0]);
            if (e.kids[0]->type.k != TK::Owned) derefs(*e.kids[0], e.loc);
            return r;
        }
        case EK::Index: {
            const bool address = taking_;
            taking_ = false;
            eval(*e.kids[1]);
            taking_ = address;
            if (e.kids[0]->type.k != TK::Slice) indexBounds(e);
            taking_ = false;
            if (e.kids[0]->type.k == TK::Array) return place(*e.kids[0]);
            const Origins r = eval(*e.kids[0]);
            derefs(*e.kids[0], e.loc);
            return r;
        }
        case EK::Unary:
            if (e.text == "*") {
                taking_ = false;
                const Origins r = eval(*e.kids[0]);
                derefs(*e.kids[0], e.loc);
                return r;
            }
            return eval(e);
        case EK::Compound: return temporary(e, eval(*e.kids[0]));
        default: return eval(e);
    }
}

// Reading a pointer out of memory: what it points at is whatever was put there.

Origins Borrow::readFrom(const Origins& memory, const Type& type) {
    Origins r;
    if (!carries(type)) return r;
    for (const Origin& o : memory) {
        if (o.ext) r.insert(o);
        auto it = s_.v.find(o.root);
        if (it != s_.v.end() && !o.ext) unite(r, it->second.borrows);
    }
    return r;
}

Origins Borrow::evalValue(Expr& e) {
    switch (e.k) {
        case EK::Int: case EK::Float: case EK::Str: case EK::Char:
        case EK::SizeofT: case EK::SizeofE: case EK::TypeArg: case EK::Directive:
            return {};
        case EK::Ident: {
            const VarInfo* v = e.var;
            if (!v) return {};
            use(v, e.loc);
            readPlace(e);
            if (v->ref) return readFrom(s_.v[v].borrows, v->type);
            if (owner(v)) return {{v, false}};
            if (v->type.k == TK::Array) return {{v, false}};
            auto it = s_.v.find(v);
            return it == s_.v.end() ? Origins{} : it->second.borrows;
        }
        case EK::Unary: {
            if (e.text == "&") {
                if (isOffset(*e.kids[0])) {  // offsetof by hand: only its indexes run
                    for (const Expr* x = e.kids[0].get(); !isNullValue(*x); x = x->kids[0].get())
                        if (x->k == EK::Index) eval(*x->kids[1]);
                    return {};
                }
                taking_ = true;
                const Origins r = place(*e.kids[0]);
                taking_ = false;
                exposed(*e.kids[0]);
                if (e.kids[0]->k == EK::Ident && e.kids[0]->var) {
                    indexChanged(e.kids[0]->var);
                    addressed_.insert(e.kids[0]->var);
                }
                if (e.kids[0]->k == EK::Index && e.kids[0]->kids[0]->k == EK::Ident && e.kids[0]->kids[0]->var)
                    forgetElements(e.kids[0]->kids[0]->var, "");
                return r;
            }
            if (e.text == "*") {
                const Origins mem = eval(*e.kids[0]);
                derefs(*e.kids[0], e.loc);
                readPlace(e);
                return e.type.k == TK::Array ? mem : readFrom(mem, e.type);
            }
            const Origins r = eval(*e.kids[0]);
            if (e.text.starts_with("delete") || e.text == "throw ") escapeHeap(*e.kids[0]);
            if (e.text == "++" || e.text == "--") {
                movedAlong(*e.kids[0]);
                if (e.kids[0]->k == EK::Ident) parentWrites(e.kids[0]->var, e.loc);
            }
            return e.text == "++" || e.text == "--" ? r : Origins{};
        }
        case EK::Postfix: {
            const Origins r = eval(*e.kids[0]);
            movedAlong(*e.kids[0]);
            if (e.kids[0]->k == EK::Ident) parentWrites(e.kids[0]->var, e.loc);
            return r;
        }
        case EK::Binary: {
            Origins a = eval(*e.kids[0]);
            const bool shortCircuit = e.text == "&&" || e.text == "||" || e.text == "?:";
            Origins b;
            if (shortCircuit) {  // the right side runs only for one answer of the left
                const Flow before = s_;
                if (e.text != "?:") assume(*e.kids[0], e.text == "&&");
                cond_++;
                b = eval(*e.kids[1]);
                cond_--;
                const Flow after = s_;
                s_ = join(before, s_);
                keepGiven(s_, after);
            } else {
                b = eval(*e.kids[1]);
            }
            if (e.text == ",") return b;
            if (!(e.type.ptrlike() || !e.type.known())) return {};
            unite(a, b);
            return a;
        }
        case EK::Assign: return assign(e);
        case EK::Ternary: {
            eval(*e.kids[0]);
            const Flow before = s_;
            cond_++;
            assume(*e.kids[0], true);
            Origins a = eval(*e.kids[1]);
            Flow first = std::move(s_);
            s_ = before;
            assume(*e.kids[0], false);
            unite(a, eval(*e.kids[2]));
            cond_--;
            s_ = join(first, s_);
            return a;
        }
        case EK::Call: threadCall(e); return call(e);
        case EK::Cast: {
            Origins r = eval(*e.kids[0]);
            return carries(e.ctype) ? r : Origins{};
        }
        case EK::Index: {
            eval(*e.kids[1]);
            if (e.kids[0]->type.k != TK::Slice) indexBounds(e);
            const Origins mem = e.kids[0]->type.k == TK::Array ? place(*e.kids[0]) : eval(*e.kids[0]);
            if (e.kids[0]->type.k != TK::Array) derefs(*e.kids[0], e.loc);
            readPlace(e);
            return e.type.k == TK::Array ? mem : readFrom(mem, e.type);
        }
        case EK::Member: {
            const Type& bt = e.kids[0]->type;
            if (bt.k == TK::Slice) {
                Origins r = eval(*e.kids[0]);
                return e.member == "ptr" ? r : Origins{};
            }
            const bool through = bt.k == TK::Owned || e.text == "->";
            const Origins mem = through ? eval(*e.kids[0]) : place(*e.kids[0]);
            if (e.text == "->" && bt.k != TK::Owned) derefs(*e.kids[0], e.loc);
            readPlace(e);
            return e.type.k == TK::Array ? mem : readFrom(mem, e.type);
        }
        case EK::SliceOp: {
            for (size_t i = 1; i < e.kids.size(); i++) eval(*e.kids[i]);
            return e.kids[0]->type.k == TK::Array ? place(*e.kids[0]) : eval(*e.kids[0]);
        }
        case EK::Compound: {  // an array one is used through a pointer to it, a struct one is copied
            const Origins held = eval(*e.kids[0]);
            return e.type.k == TK::Array ? temporary(e, held) : held;
        }
        case EK::InitList: {
            Origins r;
            for (auto& k : e.kids) {
                unite(r, k->toSlice ? place(*k) : k->type.k == TK::Owned ? evalValue(*k) : eval(*k));  // a field keeps it
                escapeHeap(*k);
            }
            return r;
        }
        case EK::Designated: {
            if (e.kids.size() > 1) eval(*e.kids[1]);
            return e.kids[0]->type.k == TK::Owned ? evalValue(*e.kids[0]) : eval(*e.kids[0]);
        }
        case EK::OwnedNew: {
            Origins r = eval(*e.kids[0]);
            escapeHeap(*e.kids[0]);
            return carries(*e.type.elem) ? r : Origins{};
        }
        case EK::Arena: {
            if (e.text != "new") return eval(*e.kids[0]), Origins{};
            Origins r = eval(*e.kids[1]);
            escapeHeap(*e.kids[1]);
            if (!carries(*e.type.elem)) r.clear();
            unite(r, place(*e.kids[0]));  // the new value lives in the arena's memory
            return r;
        }
        case EK::Generic: {
            Origins r;
            for (auto& k : e.kids) unite(r, eval(*k));
            return r;
        }
        case EK::StmtExpr: stmt(*e.body); return {};
        case EK::LabelAddr: return {};
        case EK::Lambda: return {};  // it can only see its own parameters and globals
        case EK::Raw: {  // C++: a constructor or a lambda may keep what it is given
            // A lambda points where what it captures points, and at what it captures by reference. A constructor
            // keeps the lambdas it is given (`std::thread t([&] {..})`).
            Origins r;
            const bool lambda = isLambda(e);
            threadCall(e);
            for (auto& k : e.kids) {
                const Origins held = eval(*k);
                escapeHeap(*k);
                if (k->k == EK::Ident) exposed(*k);
                if (!lambda) {
                    if (closure(*k)) unite(r, held);
                    continue;
                }
                if (k->addr && !isReference(k->type) && !isStaticVar(k->var)) r.insert({k->var, k->var->byRef()});
                if (k->addr || (carries(k->type) && k->type.k != TK::Array)) unite(r, held);
            }
            return r;
        }
    }
    return {};
}

Origins Borrow::assign(Expr& e) {
    const Origins r = assignTo(e);
    const Expr* root = e.kids[0].get();
    while (root->k == EK::Member || root->k == EK::Index || (root->k == EK::Unary && root->text == "*"))
        root = root->kids[0].get();
    if (root->k == EK::Ident && root->var) {
        parentWrites(root->var, e.loc);
        if (root == e.kids[0].get()) threadOwner(root->var);  // `t = std::thread(..)`
        if (isStaticVar(root->var)) summary().writes.insert(root->var);
        if (root == e.kids[0].get()) indexChanged(root->var);
        if (root == e.kids[0].get() && e.text == "=") setInt(root->var, e.kids[1].get());
        // `a[i + 1] = x`: which element is not known
        Place p;
        if (e.kids[0]->k == EK::Index && !placeOf(*e.kids[0], p)) forgetElements(root->var, "");
    }
    return r;
}

Origins Borrow::assignTo(Expr& e) {
    Expr& lhs = *e.kids[0];
    Expr& rhs = *e.kids[1];
    if (lhs.k == EK::Member && lhs.type.k == TK::Owned) {  // `s.f = owned(v)`: the old one is freed after
        const Expr& base = *lhs.kids[0];
        const VarInfo* v = base.k == EK::Ident && lhs.text == "." ? base.var : nullptr;
        if (e.text != "=" || !v || !owner(v)) {
            err(e.loc, "an owned<T> field is set only with '=' on a local struct that owns it");
            evalValue(rhs);
            return {};
        }
        use(v, lhs.loc);
        moveFrom(rhs, v);
        if (report_) e.dropOld = true;
        poisonBorrowers(v, "got a new " + lhs.member + " at " + ln(e.loc) + " (the old one was freed)");
        return {};
    }
    if (lhs.k != EK::Ident || !lhs.var || lhs.var->ref) {
        const Origins value = rhs.toSlice ? place(rhs) : eval(rhs);
        Origins into = lhs.k == EK::Ident && !(lhs.var && lhs.var->ref) ? Origins{} : place(lhs);
        // `m[k] = p` on a C++ container: it is the container that keeps it
        if (P_.cpp && lhs.k == EK::Index && lhs.kids[0]->k == EK::Ident && lhs.kids[0]->var &&
            keepsPointers(lhs.kids[0]->var->type)) {
            into = {{lhs.kids[0]->var, false}};
            if (closure(rhs)) closures_.insert(lhs.kids[0]->var);
        }
        Place target;
        bool through = false;
        const bool known = placeOf(lhs, target, &through);
        if (e.text == "=") {
            if (known) assignPlace(target, through, &rhs, valueOf(rhs), e.loc);
            if (!known || through) escapeHeap(rhs);
            if (carries(lhs.type)) {
                store(into, value, e.loc, lhs.type);
                dangling(lhs, into, value, e.loc);
            }
        } else if (known) {
            readPlace(lhs);
            movedAlong(lhs);
        }
        return value;
    }
    const VarInfo* v = lhs.var;
    if (P_.owns(v->type)) {
        if (!e.declares && !owner(v)) {
            err(e.loc, q(v) + " is borrowed by '" + fn_->name + "', so it cannot be assigned (declare it 'take' to own it)");
            evalValue(rhs);
            return {};
        }
        const Origins held = moveFrom(rhs, v);
        if (e.declares) {
            VState st;
            st.borrows = held;
            noteAliases(v, held);
            declare(v, std::move(st));
        } else {
            VState& st = s_.v[v];
            if (!st.moved) {  // it still holds a value: free that one after computing the new one
                if (report_) e.dropOld = true;
                poisonBorrowers(v, "got a new value at " + ln(e.loc) + " (the old one was freed)");
            }
            st.moved = false;
            st.borrows = held;
            st.poison.clear();
            noteAliases(v, held);
        }
        uses_.erase(v);
        movedNow_.erase(v);
        return held;
    }

    const Origins value = rhs.toSlice ? place(rhs) : eval(rhs);
    const Place target{v, ""};
    if (closure(rhs)) closures_.insert(v);
    if (e.declares) {
        VState st;
        if (carries(v->type)) st.borrows = value;
        noteAliases(v, st.borrows);
        const Held h = valueOf(rhs);
        declare(v, std::move(st));
        assignPlace(target, false, &rhs, h, e.loc);
        return value;
    }
    if (e.text != "=") {
        use(v, e.loc);
        readPlace(lhs);
        movedAlong(lhs);
        return value;
    }
    if (v->byRef()) {  // writes the caller's variable
        escapeHeap(rhs);
        if (carries(v->type)) {
            store({{v, true}}, value, e.loc, v->type);
            dangling(lhs, {{v, true}}, value, e.loc);
        }
        return value;
    }
    if (isStaticVar(v)) {
        assignPlace(target, true, &rhs, valueOf(rhs), e.loc);
        if (carries(v->type)) {
            escape(value, {}, e.loc, v->type);
            dangling(lhs, {}, value, e.loc);
        }
        return value;
    }
    auto it = s_.v.find(v);
    if (it == s_.v.end()) return value;
    VState& st = it->second;
    assignPlace(target, false, &rhs, valueOf(rhs), e.loc);
    st.borrows = carries(v->type) ? value : Origins{};
    st.poison.clear();
    noteAliases(v, st.borrows);
    return value;
}

}  // namespace hn
