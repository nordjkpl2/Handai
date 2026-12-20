// Initializer lists and designators.
#include "sema_impl.hpp"

#include <cstdlib>

namespace hn {

// One link of `.x[2] = v` against `target`; returns nothing, checks the value at the end of the chain.

void Sema::designated(Expr& d, const Type& target, const Stmt* st) {
    const Type* want = nullptr;
    if (!d.member.empty()) {
        if (!st) {
            if (target.known() && target.k != TK::Other) err(d.loc, "field designator '." + d.member + "' in a non-struct initializer");
        } else if (const Stmt* m = member(*st, d.member)) {
            want = &m->type;
        } else {
            err(d.loc, "no member '" + d.member + "' in '" + target.c + "'");
        }
    } else {
        for (size_t i = 1; i < d.kids.size(); i++) expr(*d.kids[i]);
        if (target.k == TK::Array) want = target.elem.get();
        else if (target.known()) err(d.loc, "array designator in a non-array initializer");
    }
    Expr& val = *d.kids[0];
    if (val.k == EK::Designated) designated(val, want ? *want : Type{}, want && want->k == TK::Other ? structOf(*want) : nullptr);
    else initValue(val, want);
}

void Sema::initValue(Expr& val, const Type* want) {
    if (val.k == EK::InitList) {
        initList(val, want ? *want : Type{});
        return;
    }
    Type vt = expr(val);
    if (vt.k == TK::Owned && !(want && want->k == TK::Owned && val.k != EK::Ident))  // a field takes a new one
        err(val.loc, val.k == EK::Ident && want && want->k == TK::Owned
                         ? "an owned<T> field is filled with a new owned(value) here, not a variable"
                         : "an owned<T> cannot be stored inside another value yet (use *p to copy the contents)");
    else if (want && !convert(val, *want, vt) && !compatible(*want, vt))
        err(val.loc, "cannot initialize '" + want->c + "' with '" + shown(vt) + "'");
}

// `{ ... }` against the type it initializes: arrays element by element, structs field by field.

void Sema::initList(Expr& l, const Type& target) {
    l.type = target;
    if (target.k == TK::Slice) {  // {ptr, len}, or {} for an empty slice
        if (l.kids.size() > 2) err(l.loc, "a slice initializer is {pointer, length}");
        for (size_t i = 0; i < l.kids.size(); i++) {
            if (l.kids[i]->k == EK::Designated || l.kids[i]->k == EK::InitList) { err(l.kids[i]->loc, "a slice initializer is {pointer, length}"); continue; }
            Type vt = expr(*l.kids[i]);
            if (i == 0 && vt.known() && !decay(vt).ptrlike() && vt.k != TK::Other) err(l.kids[i]->loc, "the first slice value must be a pointer");
            if (i == 1 && vt.known() && !vt.integral()) err(l.kids[i]->loc, "the slice length must be an integer");
        }
        if (l.kids.size() == 1) err(l.loc, "a slice initializer needs a length: {pointer, length}");
        return;
    }
    if (target.k == TK::Owned) err(l.loc, "an owned<T> is made with owned(value)");
    const Stmt* st = target.k == TK::Other ? structOf(target) : nullptr;
    if (st && lenient_.contains(st)) st = nullptr;
    bool directives = false;  // `#embed`, `#ifdef`: how many values there are is up to the C compiler
    for (auto& kid : l.kids) directives |= kid->k == EK::Directive;
    if (directives) st = nullptr;
    size_t pos = 0, count = 0;
    for (auto& kid : l.kids) {
        if (kid->k == EK::Directive) continue;
        if (kid->k == EK::Designated) {
            if (st && !kid->member.empty())
                for (size_t i = 0; i < st->stmts.size(); i++)
                    if (st->stmts[i]->name == kid->member) pos = i + 1;
            designated(*kid, target, st);
            continue;
        }
        const Type* want = nullptr;
        if (target.k == TK::Array) {
            want = target.elem.get();
            count++;
        } else if (st) {
            while (pos < st->stmts.size() && !st->stmts[pos]->anon &&
                   (st->stmts[pos]->name.empty() || st->stmts[pos]->k != SK::Decl))
                pos++;  // `: 3` padding, static asserts
            if (pos >= st->stmts.size()) err(kid->loc, "too many initializers for '" + target.c + "'");
            else if (!st->stmts[pos]->anon) {
                want = &st->stmts[pos++]->type;
                // `{1, 2, 3, 4}` for `{ struct S s; struct T t; }`: C fills the inner aggregates without braces
                // (brace elision), so from here on counting members would be wrong: the C compiler checks the rest.
                const bool aggregate = want->k == TK::Array || (want->k == TK::Other && structOf(*want));
                if (aggregate && kid->k != EK::InitList && !(kid->k == EK::Str && want->k == TK::Array)) { st = nullptr; want = nullptr; }
            } else pos++;
        }
        initValue(*kid, want);
    }
    if (!directives && target.k == TK::Array && target.len && target.len->k == EK::Int &&
        count > std::strtoull(target.len->text.c_str(), nullptr, 0))
        err(l.loc, "too many initializers for an array of " + target.len->text);
}

}  // namespace hn
