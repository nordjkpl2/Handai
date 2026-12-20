// Calls: functions, pointers, methods, owned(v).
#include "sema_impl.hpp"

namespace hn {

// Inside a method, a member's name means `this->name` (a local or parameter wins).

bool Sema::selfMember(Expr& e) {
    if (!curFn_ || curFn_->owner.empty() || curFn_->staticMethod) return false;
    Var* v = find(e.text);
    if (v && !v->info->isGlobal) return false;
    auto st = structs_.find(curFn_->owner);
    if (st == structs_.end() || !member(*st->second, e.text)) return false;
    toSelfMember(e);
    return true;
}

ExprP Sema::makeIdent(const std::string& name, Loc l) {
    auto x = std::make_unique<Expr>();
    x->k = EK::Ident;
    x->loc = l;
    x->text = name;
    return x;
}

void Sema::toSelfMember(Expr& e) {
    e.k = EK::Member;
    e.member = e.text;
    e.text = "->";
    e.kids.push_back(makeIdent("this", e.loc));
}

const Func* Sema::methodOf(const Stmt* def, const std::string& name) {
    for (auto& f : P_.funcs) {
        if (f.method != name) continue;
        auto st = structs_.find(f.owner);
        if (st != structs_.end() && st->second == def) return &f;
    }
    return nullptr;
}

// `P.make()`, with P the struct itself: its static method.

bool Sema::staticCall(Expr& callee) {
    const Expr& base = *callee.kids[0];
    if (callee.text != "." || base.k != EK::Ident || find(base.text) || findFunc(base.text, base.loc) || macros_.contains(base.text))
        return false;
    const Stmt* def = nullptr;
    for (const char* kw : {"", "struct ", "union "}) {
        auto it = structs_.find(kw + base.text);
        if (it != structs_.end()) { def = it->second; break; }
    }
    if (!def) return false;
    const Func* f = methodOf(def, callee.member);
    if (!f) err(callee.loc, "'" + base.text + "' has no method '" + callee.member + "'");
    else if (!f->staticMethod) err(callee.loc, "'" + callee.member + "' is not static: call it on a value");
    callee.text = f ? f->name : callee.member;
    callee.k = EK::Ident;
    callee.member.clear();
    callee.kids.clear();
    return true;
}

// `p.get()` becomes `hn_P_get(&p)`.

bool Sema::methodCall(Expr& e) {
    Expr& callee = *e.kids[0];
    if (staticCall(callee)) return false;
    Type bt = expr(*callee.kids[0]);
    Type st = bt;
    const bool arrow = callee.text == "->";
    if (bt.k == TK::Owned) st = *bt.elem;
    else if (arrow && bt.ptrlike()) st = pointee(bt);
    else if (arrow || bt.ptrlike()) return false;
    // `a.new(v)` on an arena: a copy of v inside it, as a plain T* that the borrow stage keeps inside the arena's block
    if (bt.k == TK::Other && bt.c == "hn_arena" && !arrow) {
        if (callee.member != "new" || e.kids.size() != 2) {
            looseArgs(e);
            err(callee.loc, "an arena has one method: a.new(value)");
            e.ctype = {};
            return true;
        }
        Type t = decay(expr(*e.kids[1]));
        if (t.k == TK::Owned || t.k == TK::Void || t.k == TK::Slice || t.k == TK::FuncPtr || e.kids[1]->k == EK::InitList)
            err(e.loc, "a.new(value) needs a scalar, pointer, struct or union value");
        e.k = EK::Arena;
        e.text = "new";
        e.kids[0] = std::move(callee.kids[0]);
        e.type = ptrTo(t);
        e.type.elem = std::make_shared<Type>(t);  // the emitter and the borrow stage read the value's type here
        e.ctype = e.type;
        return true;
    }
    const Stmt* def = structOf(st);
    // `p.ptr()` on an owned<T>: the raw pointer, to hand to C. A member or method of that name wins.
    if (bt.k == TK::Owned && callee.member == "ptr" && e.kids.size() == 1 && st.known() &&
        !(def && (member(*def, "ptr") || methodOf(def, "ptr")))) {
        ExprP self = std::move(callee.kids[0]);
        e.k = EK::Cast;
        e.ctype = ptrTo(st);
        e.kids.clear();
        e.kids.push_back(std::move(self));
        return true;
    }
    if (!def || member(*def, callee.member)) return false;  // a function pointer field keeps its C meaning
    const Func* f = methodOf(def, callee.member);
    if (!f) return false;
    if (f->staticMethod) {
        err(callee.loc, "'" + callee.member + "' is static: call it on the struct name, without a value");
        return false;
    }
    ExprP self = std::move(callee.kids[0]);
    if (!arrow && bt.k != TK::Owned) {
        const bool place = self->k == EK::Ident || self->k == EK::Index || self->k == EK::Member ||
                           self->k == EK::Compound || (self->k == EK::Unary && self->text == "*");
        if (!place) err(self->loc, "call a method on a variable, field or element");
        auto addr = std::make_unique<Expr>();
        addr->k = EK::Unary;
        addr->loc = self->loc;
        addr->text = "&";
        addr->kids.push_back(std::move(self));
        self = std::move(addr);
    }
    callee.k = EK::Ident;
    callee.text = f->name;
    callee.member.clear();
    callee.kids.clear();
    e.kids.insert(e.kids.begin() + 1, std::move(self));
    return false;
}

// Arguments against a signature: count, conversions and type compatibility. `f` gives the parameter modes.

Type Sema::callWith(Expr& e, const FuncSig& sig, const std::string& what, const Func* f) {
    // `q.send(a, b)` for `send(Job j)`: the arguments fill the one struct parameter, as `(Job){a, b}`. Zero cost.
    const size_t self = f && !f->method.empty() ? 1 : 0;
    if (f && !sig.variadic && sig.params.size() == self + 1 && f->params[self].mode == PMode::Value &&
        e.kids.size() - 1 > self + 1 && structOf(sig.params[self])) {
        auto list = std::make_unique<Expr>();
        list->k = EK::InitList;
        list->loc = e.kids[1 + self]->loc;
        for (size_t i = 1 + self; i < e.kids.size(); i++) list->kids.push_back(std::move(e.kids[i]));
        e.kids.resize(1 + self);
        auto lit = std::make_unique<Expr>();
        lit->k = EK::Compound;
        lit->loc = list->loc;
        lit->ctype = sig.params[self];
        lit->kids.push_back(std::move(list));
        e.kids.push_back(std::move(lit));
    }
    size_t n = e.kids.size() - 1;
    for (size_t i = 1; i < e.kids.size(); i++) {
        Expr& a = *e.kids[i];
        Type at = expr(a);
        if (i - 1 >= sig.params.size()) {
            if (at.k == TK::Owned) err(a.loc, "an owned<T> cannot be a variadic argument: pass *p or a field");
            continue;
        }
        const Type& want = sig.params[i - 1];
        const PMode mode = f ? f->params[i - 1].mode : PMode::Value;
        if (mode == PMode::Mut && want.k != TK::Slice && want.k != TK::Owned) {  // passed by pointer
            if (at.k == TK::Owned && sameElem(*at.elem, want)) continue;  // the owned value itself
            const bool place = a.k == EK::Ident || a.k == EK::Index || a.k == EK::Member || (a.k == EK::Unary && a.text == "*");
            if (!place) err(a.loc, "argument " + std::to_string(i) + " of " + what + " is 'mut': pass a variable, field or element");
            else if (at.known() && !sameElem(want, at))
                err(a.loc, "argument " + std::to_string(i) + " of " + what + ": cannot pass '" + shown(at) + "' as 'mut " + want.c + "'");
            checkConst(a);
            a.addr = true;
            continue;
        }
        if (!convert(a, want, at) && !compatible(want, at))
            err(a.loc, "argument " + std::to_string(i) + " of " + what + ": cannot pass '" + shown(at) + "' as '" + shown(want) + "'");
    }
    size_t needed = sig.params.size();
    while (f && needed && f->params[needed - 1].def) needed--;
    if (!(f && f->unprototyped) && (n < needed || (n > sig.params.size() && !sig.variadic))) {
        const size_t self = f && !f->method.empty() ? 1 : 0;  // `this` is not written by the caller
        err(e.loc, what + " takes " + std::to_string(sig.params.size() - self) + " argument(s), got " + std::to_string(n - self));
    }
    return sig.ret;
}

void Sema::looseArgs(Expr& e) {  // arguments of a function we have no signature for
    const std::string name = e.kids[0]->k == EK::Ident ? e.kids[0]->text : "";
    for (size_t i = 1; i < e.kids.size(); i++) {
        if ((name == "offsetof" || name == "__builtin_offsetof") && i == 2) continue;  // a member name, not a value
        Type t = expr(*e.kids[i]);
        if (t.k == TK::Owned && (name == "free" || name == "realloc"))
            err(e.kids[i]->loc, "an owned<T> is freed automatically: do not call " + name + " on it");
    }
}

Type Sema::call(Expr& e) {
    if (e.kids[0]->k == EK::Member) {
        if (methodCall(e)) return e.ctype;
    } else if (e.kids[0]->k == EK::Ident && curFn_ && !curFn_->owner.empty() && !find(e.kids[0]->text)) {
        auto st = structs_.find(curFn_->owner);  // inside a method, `other()` is `this->other()`
        const Func* m = st == structs_.end() ? nullptr : methodOf(st->second, e.kids[0]->text);
        if (m && m->staticMethod) {
            e.kids[0]->text = m->name;
        } else if (m && curFn_->staticMethod) {
            err(e.loc, "a static method has no 'this' to call '" + m->method + "' on");
        } else if (m) {
            toSelfMember(*e.kids[0]);
            methodCall(e);
        }
    }
    Expr& callee = *e.kids[0];
    Var* shadow = callee.k == EK::Ident ? find(callee.text) : nullptr;
    if (callee.k != EK::Ident || shadow) {  // call through a pointer: f(x), (*f)(x), s.op(x), ops[i](x)
        Type ct = expr(callee);
        if (ct.k == TK::FuncPtr) return callWith(e, *ct.fn, "the function pointer", nullptr);
        looseArgs(e);
        if (ct.num() || ct.k == TK::Str) err(e.loc, "called object is not a function");
        return {};
    }
    const std::string name = callee.text;
    if (Func* f = findFunc(name, callee.loc)) {
        checkImport(f->package, name, callee.loc);
        e.target = f;
        callee.text = f->name;
        return callWith(e, *sigOf(*f), "'" + name + "'", f);
    }
    if (name == "owned" && !macros_.contains(name)) return ownedNew(e);
    const Builtin* b = builtinFor(name, callee.loc);
    // no `using`: it's a macro or another file's static
    if (b && !imported(b->package, callee.loc) &&
        (macros_.contains(name) || private_.contains(name) || P_.cheaders.declares(name)))
        b = nullptr;
    if (b && !b->sorter.empty()) {  // ours for a slice or array: a `sort` from a C header keeps its meaning
        const Type seq = e.kids.size() > 1 ? expr(*e.kids[1]) : Type{};
        if (seq.k == TK::Slice || seq.k == TK::Array) {
            if (!checkImport(b->package, name, callee.loc)) return typeOfKind(TK::Void);
            return sortCall(e, *b, seq);
        }
        const bool asked = imported(b->package, callee.loc);  // without `using`, it is an ordinary C name
        b = nullptr;
        if (asked && !haveInclude_) {
            err(callee.loc, name + " orders a slice or an array (a pointer has no length: use p[0:n])");
            looseArgs(e);
            return {};
        }
    }
    // `write(fd, buf, n)` from C stays C: where C has the name, only a literal first argument means ours
    if (b && (!b->keepsC || (e.kids.size() > 1 && e.kids[1]->k == EK::Str))) {
        if (!checkImport(b->package, name, callee.loc)) return typeOfKind(TK::Void);
        if (b->refuse.empty()) return formatCall(e, *b);
        looseArgs(e);
        err(callee.loc, b->refuse);
        return {};
    }
    const bool macro = macros_.contains(name);
    if (!macro && private_.contains(name)) {  // the C would find it: the files are one there
        looseArgs(e);
        err(callee.loc, "'" + name + "' is static in another file, so it is private to that file");
        return {};
    }
    inMacroCall_ += macro;
    const std::string outer = macroCallee_;
    macroCallee_ = name;
    looseArgs(e);
    macroCallee_ = outer;
    inMacroCall_ -= macro;
    if (name == "va_arg" && e.kids.size() == 3 && e.kids[2]->k == EK::TypeArg) return e.kids[2]->ctype;
    if (name == "offsetof" || name == "__builtin_offsetof" || name == "alignof") return {TK::ULLong, "size_t"};
    // header C function: take the return type, cc checks args
    if (!macro && &e != discarded_) {
        if (const CDecls* h = headers()) {
            if (auto f = h->funcs.find(name); f != h->funcs.end()) return taken(known(f->second->ret));
            if (auto m = h->macros.find(name); m != h->macros.end() && m->second.k == TK::FuncPtr)  // another name
                return taken(known(m->second.fn->ret));
        }
    }
    if (!macro && !name.starts_with("__builtin_")) noteMissing(callee.loc, name);
    if (haveInclude_ || macros_.contains(name) || name.starts_with("__builtin_") || lax() || P_.plainC) return {};
    err(callee.loc, "undeclared function '" + name + "'");
    return {};
}

// `sort(xs)` and `sort_by(xs, (a, b) => a.age < b.age)`: the C gets one function per element type and order.

Type Sema::sortCall(Expr& e, const Builtin& b, const Type& seq) {
    const std::string name = e.kids[0]->text;
    const Type elem = *seq.elem;
    if (e.kids.size() != (b.comparator ? 3u : 2u)) {
        err(e.loc, b.comparator ? "write " + name + "(xs, (a, b) => a < b)" : name + "(xs) takes one slice or array");
        return typeOfKind(TK::Void);
    }
    if (elem.k == TK::Array || elem.k == TK::FuncPtr) err(e.loc, name + " cannot move elements of type '" + shown(elem) + "'");
    else if (!elem.ptrlike() && elem.c.contains("const ")) err(e.kids[1]->loc, "cannot sort const elements");
    else checkConst(*e.kids[1]);
    if (seq.k == TK::Array) e.kids[1]->toSlice = true;
    if (b.comparator) comparator(*e.kids[2], elem);
    else if (elem.known() && !elem.num())
        err(e.loc, name + " orders numbers: give the order of '" + shown(elem) + "' with sort_by(xs, (a, b) => ...)");
    e.builtin = &b;
    P_.usedBuiltins.insert(&b);
    return typeOfKind(TK::Void);
}

namespace {

// outer local used by a comparator (a separate C function)
const Expr* outside(const Expr& e, const VarInfo* a, const VarInfo* b) {
    if (e.k == EK::Ident && e.var && !e.var->isGlobal && e.var != a && e.var != b) return &e;
    for (auto& k : e.kids)
        if (k)
            if (const Expr* found = outside(*k, a, b)) return found;
    return nullptr;
}

}  // namespace

void Sema::comparator(Expr& lambda, const Type& elem) {
    if (lambda.k != EK::Lambda) {
        err(lambda.loc, "give the order as (a, b) => condition: true when a goes before b");
        return;
    }
    push();
    VarInfo* a = declare(lambda.text, elem, lambda.loc, false);
    VarInfo* b = declare(lambda.member, elem, lambda.loc, false);
    a->ref = b->ref = true;  // the elements themselves: nothing is copied to compare them
    const Type r = expr(*lambda.kids[0]);
    if (r.k == TK::Void || r.k == TK::Slice || r.k == TK::Other)
        err(lambda.loc, "the order must be a condition: true when " + lambda.text + " goes before " + lambda.member);
    if (const Expr* x = outside(*lambda.kids[0], a, b))
        err(x->loc, "a comparator cannot use the local '" + x->text + "' yet: make it a global, or compare a field");
    pop();
}

// `owned(v)`: a heap copy of v with one owner.

Type Sema::ownedNew(Expr& e) {
    if (e.kids.size() == 3) return adopt(e);
    if (e.kids.size() != 2) {
        looseArgs(e);
        err(e.loc, "write owned(value), or owned(pointer, function_that_frees_it)");
        return {};
    }
    Type t = decay(expr(*e.kids[1]));
    if (t.k == TK::Owned || t.k == TK::Void || t.k == TK::Slice || t.k == TK::FuncPtr || e.kids[1]->k == EK::InitList)
        err(e.loc, "owned(value) needs a scalar, pointer, struct or union value");
    e.k = EK::OwnedNew;
    e.text.clear();
    e.kids.erase(e.kids.begin());
    P_.usesOwned = true;
    e.type = ownedOf(t);
    return e.type;
}

// `owned(fopen(..), fclose)`: ownership of a pointer made elsewhere, with the function that ends it. Nothing is
// allocated. The function is part of the variable, not of the type, so such a value is lent but not given away.

Type Sema::adopt(Expr& e) {
    const Type t = decay(expr(*e.kids[1]));
    const Expr& d = *e.kids[2];
    std::string name = d.k == EK::Ident ? d.text : "";
    if (name.empty() || find(name)) {
        err(d.loc, "name the function that frees it: owned(ptr, fclose)");
    } else if (Func* f = findFunc(name, d.loc)) {
        checkImport(f->package, name, d.loc);
        if (f->params.size() != 1 || f->params[0].mode != PMode::Value || !f->params[0].type.ptrlike())
            err(d.loc, "'" + name + "' must take one pointer: the one it frees");
        name = f->name;
    } else if (!macros_.contains(name) && !(haveInclude_ && headers()->funcs.contains(name))) {
        noteMissing(d.loc, name);
        if (!haveInclude_ && !lax()) err(d.loc, "undeclared function '" + name + "'");
    }
    if (t.known() && !t.ptrlike()) err(e.loc, "owned(pointer, function) needs a pointer");
    ExprP value = std::move(e.kids[1]);
    e.kids.clear();
    e.kids.push_back(std::move(value));
    e.k = EK::OwnedNew;
    e.text = name;
    Type elem = t.ptrlike() ? pointee(t) : Type{};
    if (elem.k == TK::Void) elem = {};  // `malloc`: the declaration says what it points to
    e.type = ownedOf(elem);
    return e.type;
}

std::string Sema::deleterOf(const Expr& e) {
    if (e.k == EK::OwnedNew) return e.text;
    return e.k == EK::Ident && e.var ? e.var->deleter : std::string();
}

bool Sema::imported(const std::string& package, Loc at) const {
    return (size_t)at.file < P_.imports.size() && P_.imports[(size_t)at.file].contains(package);
}

// Each file says what it uses: a name of a package needs `using <package>` in the file that writes it. For an
// automatic package (lib/core/auto.hn) it comes in anyway, with one warning per file.
bool Sema::checkImport(const std::string& package, const std::string& name, Loc at) {
    if (package.empty() || imported(package, at)) return true;
    if (P_.autoPackages.contains(package) && (size_t)at.file < P_.imports.size()) {
        P_.imports[(size_t)at.file].insert(package);
        warn(at, "'" + name + "' is from package <" + package + ">: hn added it, you can write `using <" + package + ">` in this file");
        return true;
    }
    err(at, "'" + name + "' is from <" + package + ">: add `using <" + package + ">` to this file");
    return false;
}

// find `name` in used packages, preferring this file's imports
const Builtin* Sema::builtinFor(const std::string& name, Loc at) const {
    const Builtin* found = nullptr;
    for (const Builtin& b : P_.builtins)
        if (b.name == name && (!found || imported(b.package, at))) found = &b;
    return found;
}

}  // namespace hn
