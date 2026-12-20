// Calls: what a call does to what it is given and returns (our functions, C functions, lambdas and containers that
// keep a pointer, `mut` and taken arguments). The rest of the expressions are in expr.cpp.
#include "borrow_impl.hpp"

#include <algorithm>

namespace hn {

Origins Borrow::call(Expr& e) {
    if (e.builtin && !e.builtin->sorter.empty()) {  // sort: moves the elements around, keeps nothing
        Expr& seq = *e.kids[1];
        if (seq.toSlice) place(seq);
        else eval(seq);
        return {};
    }
    if (e.builtin) {  // print / write: read the values and keep nothing
        for (size_t i = 2; i < e.kids.size(); i++) eval(*e.kids[i]);
        return {};
    }
    const Func* f = e.target && e.target->body && !e.target->fromHeader ? e.target : nullptr;
    if (!f) return containerStore(e) ? Origins{} : cCall(e);

    const Summary callee = sum_[f];  // a copy: recursion may update the one in the map
    std::vector<Origins> args(e.kids.size() - 1);
    std::vector<const VarInfo*> taken(args.size(), nullptr);
    for (size_t i = 0; i < args.size(); i++) {
        Expr& a = *e.kids[i + 1];
        if (i >= f->params.size()) {  // variadic
            args[i] = eval(a);
            unseen(args[i]);
            escapeHeap(a);
            continue;
        }
        if (callee.takes[i]) {
            if (a.k == EK::Ident && a.var && P_.owns(a.var->type)) taken[i] = a.var;
            moveFrom(a, nullptr);
            continue;
        }
        args[i] = a.addr || a.toSlice ? place(a) : eval(a);
        if (callee.keeps[i]) {
            unseen(args[i]);
            escapeHeap(a);
        }
        if (a.addr) exposed(a);
        if (a.addr && a.k == EK::Ident && a.var) indexChanged(a.var);
    }
    for (auto& [from, to] : callee.flows)
        if (from != to && (size_t)from < args.size() && (size_t)to < args.size()) {
            store(args[(size_t)to], args[(size_t)from], e.loc, f->params[(size_t)from].type);
            escapeHeap(*e.kids[(size_t)from + 1]);
        }
    exclusive(e, *f, args, taken);
    calleeEffects(e, *f, callee);
    stashed(e, callee, args);

    Origins r;
    if (carries(f->ret))
        for (size_t i = 0; i < args.size() && i < f->params.size(); i++)
            if (callee.ret[i]) unite(r, args[i]);
    return r;
}

bool Borrow::closure(const Expr& e) const {
    const Expr& x = stripCasts(e);
    if (isLambda(x)) return true;
    if (x.k == EK::Ident) return x.var && closures_.contains(x.var);
    if (x.k == EK::Raw) {
        for (auto& k : x.kids)
            if (closure(*k)) return true;
        return false;
    }
    if (x.k == EK::Call && x.kids.size() == 2) {
        const std::string n = cName(x);
        return (n == "std::move" || n == "std::forward") && closure(*x.kids[1]);
    }
    return false;
}

// only containers that surely keep it: lambdas, pointer-holding containers
bool Borrow::containerStore(Expr& e) {
    static const std::set<std::string> keepers = {"push_back", "emplace_back", "push_front", "emplace_front", "push",
                                                  "emplace", "insert", "insert_or_assign", "try_emplace", "assign"};
    Expr& callee = *e.kids[0];
    if (!P_.cpp || e.target || callee.k != EK::Member || !keepers.contains(callee.member)) return false;
    Expr& base = *callee.kids[0];
    const Origins into = callee.text == "->" ? eval(base) : place(base);
    const Expr* root = &base;
    while (root->k == EK::Member && root->text == ".") root = root->kids[0].get();
    const VarInfo* v = root->k == EK::Ident ? root->var : nullptr;
    Origins where = into;
    if (v && v->isParam && isReference(v->type)) where = {{v, true}};  // the caller's container
    for (size_t i = 1; i < e.kids.size(); i++) {
        Expr& a = *e.kids[i];
        const Origins value = a.toSlice ? place(a) : eval(a);
        const bool lambda = closure(a);
        if (lambda || (keepsPointers(base.type) && carries(a.type))) {
            store(where, value, a.loc, a.type);
            if (lambda && v) closures_.insert(v);
        } else {
            unseen(value);
        }
        escapeHeap(a);
    }
    return true;
}

// callee stores the arg in a global: it must outlive that
void Borrow::stashed(Expr& e, const Summary& s, const std::vector<Origins>& args) {
    for (auto& [i, left] : s.stashes) {
        if ((size_t)i >= args.size()) continue;
        const VarInfo* global = left.first;
        // follow what it holds, as after `g = p` or `tab[2] = p`; in `tab[i] = p`, `i` is what we pass for it
        std::string path = left.second;
        bool known = !path.empty() || global->type.ptrlike();
        if (path.contains('\1')) {
            known = false;
            for (size_t j = 0; e.target && j < e.target->params.size() && j + 1 < e.kids.size(); j++) {
                const VarInfo* index = e.target->params[j].var;
                if (!index || !path.starts_with("[" + indexTag(index)) || path.find(']') != path.size() - 1) continue;
                const Expr& at = stripCasts(*e.kids[j + 1]);
                long long k = 0;
                if (constant(at, k)) path = "[" + std::to_string(k) + "]";
                else if (at.k == EK::Ident && at.var && !isStaticVar(at.var) && !at.var->byRef())
                    path = "[" + indexTag(at.var) + at.text + "]";
                else break;
                known = true;
                break;
            }
        }
        if (known) {
            Held h = valueOf(*e.kids[(size_t)i + 1]);
            escapeObjs(h.objs);
            if (!h.objs.empty()) s_.p[{global, path}] = std::move(h);
        }
        for (const Origin& o : args[(size_t)i]) {
            if (o.ext || isStaticVar(o.root)) continue;
            const std::vector<const VarInfo*>& top = scopes_[0].vars;  // lives as long as the program in `main`
            if (fn_->name == "main" && std::find(top.begin(), top.end(), o.root) != top.end()) continue;
            s_.dangles[{global, ""}] = {o.root, e.loc};
        }
    }
}

// Two parts of one variable that cannot overlap: `p.a` and `p.b`, `v[0]` and `v[1]`.
bool Borrow::disjoint(const Expr& a, const Expr& b) const {
    auto path = [&](const Expr& e, std::vector<std::string>& out) -> const VarInfo* {
        const Expr* x = &e;
        for (;;) {
            long long k = 0;
            if (x->k == EK::Member && x->text == "." && x->kids[0]->type.k != TK::Slice) out.insert(out.begin(), x->member);
            else if (x->k == EK::Index && x->kids[0]->type.k == TK::Array && constant(*x->kids[1], k))
                out.insert(out.begin(), std::to_string(k));
            else break;
            x = x->kids[0].get();
        }
        return x->k == EK::Ident ? x->var : nullptr;
    };
    std::vector<std::string> pa, pb;
    const VarInfo* va = path(a, pa);
    if (!va || va != path(b, pb)) return false;
    for (size_t i = 0; i < pa.size() && i < pb.size(); i++)
        if (pa[i] != pb[i]) {
            const Type& t = va->type;
            return !(t.k == TK::Other && t.c.starts_with("union "));
        }
    return false;
}

// `mut` arg must be the only path to that memory; a taken arg can't also be borrowed

void Borrow::exclusive(Expr& e, const Func& f, const std::vector<Origins>& args, const std::vector<const VarInfo*>& taken) {
    for (size_t i = 0; i < args.size() && i < f.params.size(); i++) {
        for (size_t j = 0; j < args.size() && j < f.params.size(); j++) {
            if (i == j) continue;
            if (taken[i]) {
                bool borrowed = false;
                for (const Origin& o : args[j]) borrowed |= o.root == taken[i];
                if (borrowed) err(e.kids[j + 1]->loc, "this argument borrows " + q(taken[i]) + ", which the same call takes away");
            } else if (f.params[i].mode == PMode::Mut) {
                if (f.params[j].mode == PMode::Mut && j < i) continue;  // reported once
                if (disjoint(*e.kids[i + 1], *e.kids[j + 1])) continue;
                for (const Origin& o : args[i])
                    if (args[j].contains(o)) {
                        err(e.kids[j + 1]->loc, q(o.root) + " is passed as 'mut' and used again in the same call");
                        break;
                    }
            }
        }
    }
}

Origins Borrow::temporary(const Expr& e, const Origins& held) {
    if (scopes_.empty()) return {};  // at file level it is static
    std::unique_ptr<VarInfo>& v = temps_[&e];
    if (!v) {
        v = std::make_unique<VarInfo>();
        v->name = e.type.c.empty() ? "(..){..}" : "(" + e.type.c + "){..}";
        v->type = e.type;
        v->loc = e.loc;
    }
    std::vector<const VarInfo*>& here = scopes_.back().vars;
    if (std::find(here.begin(), here.end(), v.get()) == here.end()) here.push_back(v.get());
    s_.v[v.get()] = VState{};
    s_.v[v.get()].borrows = held;
    return {{v.get(), false}};
}

// What a pointer points at: the typedef's target (HANDLE -> void), else the spelling without its last '*'.
static Type pointee(const Type& t) {
    if (t.elem) return *t.elem;
    std::string c = t.c;
    if (!c.empty() && c.back() == '*') c.pop_back();
    return typeFromC(c);
}

// The result of a C call may point into an argument only when both point at the same kind of thing:
// `strchr(s, c)` (char) and `memchr(p, ..)` (void) do, `FindFirstFileW(path, ..)` (HANDLE = void*, path wchar_t*) not.
static bool mayPointInto(const Type& ret, const FuncSig* sig, size_t i) {
    if (!sig || i >= sig->params.size() || !ret.ptrlike() || !sig->params[i].ptrlike()) return true;
    const Type a = pointee(ret), b = pointee(sig->params[i]);
    return a.k == b.k || !a.known() || !b.known();
}

Origins Borrow::cCall(Expr& e) {
    std::string name = cName(e);
    if (name.empty() && !e.target) {  // through a pointer: it may be holding `free`
        eval(*e.kids[0]);
        const Expr* f = &stripCasts(*e.kids[0]);
        if (f->k == EK::Unary && f->text == "*") f = f->kids[0].get();
        Place p;
        if (placeOf(*f, p))
            if (const Held* h = heldAt(p)) name = h->releases;
    }
    const bool closes = name == "fclose" || name == "pclose" || name == "_pclose";
    if ((name == "free" || closes) && e.kids.size() == 2) {
        Expr& a = *e.kids[1];
        const Expr& x = stripCasts(a);
        // releasing is not a use of the value: only what leads to it is read
        if (x.k == EK::Ident && x.var) use(x.var, x.loc);
        else if (x.k == EK::Member || x.k == EK::Index || (x.k == EK::Unary && x.text == "*")) place(const_cast<Expr&>(x));
        else eval(a);
        release(a, e.loc, name);
        return {};
    }
    Origins r;
    const bool harmless = keepsNothing(name) || name == "realloc";
    const bool macro = !name.empty() && P_.headerMacros.contains(name);
    const auto& funcs = P_.cheaders.get().funcs;
    const auto found = name.empty() ? funcs.end() : funcs.find(name);
    const FuncSig* sig = found == funcs.end() ? nullptr : found->second.get();
    for (size_t i = 1; i < e.kids.size(); i++) {
        Expr& a = *e.kids[i];
        if (name == "offsetof") break;
        if (macro) exposed(a);  // a macro may write its argument
        const Origins o = a.toSlice ? place(a) : eval(a);
        // captures don't escape the runner (`std::count_if`)
        const bool lambda = closure(a) && name != "std::move" && name != "std::forward";
        if (!harmless && !isAlloc(e)) {
            if (!lambda) unseen(o);
            escapeHeap(a);
        }
        if (!lambda && mayPointInto(e.type, sig, i - 1)) unite(r, o);
    }
    libraryBounds(e, name);
    if ((name == "memcpy" || name == "memmove" || name == "memset") && e.kids.size() > 1) {
        // what we knew about the fields written over is gone
        const Expr& to = stripCasts(*e.kids[1]);
        Place root;
        const bool address = to.k == EK::Unary && to.text == "&";
        if (address ? placeOf(*to.kids[0], root) : placeOf(to, root))
            for (const Place& r : {root, address ? root : home(root)})
                for (auto it = s_.p.begin(); it != s_.p.end();)
                    it = it->first.first == r.first && it->first.second.size() > r.second.size() &&
                                 it->first.second.starts_with(r.second)
                             ? s_.p.erase(it)
                             : std::next(it);
    }
    for (size_t i = 1; i < e.kids.size(); i++) {  // `memmove(a + i, ..)` rewrites elements
        const Expr* base = e.kids[i].get();
        while (base->k == EK::Cast || base->k == EK::Binary || (base->k == EK::Unary && base->text == "&") ||
               (base->k == EK::Index && base != e.kids[i].get()))
            base = base->kids[0].get();
        if (base->k == EK::Ident && base->var) forgetElements(base->var, "");
    }
    if (name == "realloc" && e.kids.size() == 3) release(*e.kids[1], e.loc, "realloc");
    if (!harmless && !isAlloc(e)) {  // unknown code: it may change globals and what the arguments lead to
        for (size_t i = 1; i < e.kids.size(); i++) {
            const Expr& a = stripCasts(*e.kids[i]);
            Place root;
            const bool address = a.k == EK::Unary && a.text == "&";
            if (address ? !placeOf(*a.kids[0], root) : (!a.type.ptrlike() || !placeOf(a, root))) continue;
            for (const Place& r : {root, address ? root : home(root)})
                for (auto it = s_.p.begin(); it != s_.p.end();)
                    it = it->first.first == r.first && it->first.second.size() > r.second.size() ? s_.p.erase(it) : std::next(it);
        }
        for (auto it = s_.p.begin(); it != s_.p.end();) it = it->first.first->isGlobal ? s_.p.erase(it) : std::next(it);
    }
    if (neverReturns(name)) s_.live = false;
    return isAlloc(e) || givesItsOwn(name) || !carries(e.type) ? Origins{} : r;
}

// `p++`, `p += n`: no longer at the start of its memory.
void Borrow::movedAlong(const Expr& target) {
    if (target.k == EK::Ident && target.var) indexChanged(target.var);
    Place p;
    if (!target.type.ptrlike() || !placeOf(target, p)) return;
    if (Held* h = heldAt(p)) {
        h->interior = true;
        h->null = false;
    }
}

}  // namespace hn
