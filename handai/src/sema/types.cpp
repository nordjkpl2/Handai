// Type rules: C's conversions, what may go where, struct lookup.
#include "sema_impl.hpp"

#include <algorithm>
#include <climits>
#include <cstdlib>

namespace hn {

// ---- types ----

Type Sema::arith(const Type& a, const Type& b) {
    if (a.k == TK::LDouble || b.k == TK::LDouble) return typeOfKind(TK::LDouble);
    if (a.k == TK::Double || b.k == TK::Double) return typeOfKind(TK::Double);
    if (a.k == TK::Float || b.k == TK::Float) return typeOfKind(TK::Float);
    TK k = std::max({a.k, b.k, TK::Int});
    return typeOfKind(k);
}

// A variable keeps its type: a string cannot become a number and vice versa.

bool Sema::compatible(const Type& toWritten, const Type& fromWritten) {
    const Type to = known(toWritten), from = known(fromWritten);
    // what a header gives is C's to judge: knowing its type must not refuse a program that built without knowing
    if (from.fromHeader && from.k != TK::Owned && to.k != TK::Owned && to.k != TK::Slice) return true;
    if (to.k == TK::Owned) return from.k == TK::Owned && sameElem(*to.elem, *from.elem);
    if (from.k == TK::Owned) {  // a raw pointer may look at an owned value
        if (to.k == TK::Str) return from.elem->k == TK::Char;
        return !to.known() || to.k == TK::Ptr || to.k == TK::Other;
    }
    if (!to.known() || !from.known()) return true;
    if (to.k == TK::Str && from.num() && from.k != TK::Int) return false;
    if (to.num() && from.k == TK::Str) return false;
    if (to.k == TK::Void || from.k == TK::Void) return false;
    if (to.k == TK::Slice) return from.k == TK::Slice && sameElem(*to.elem, *from.elem);  // arrays: see convert
    if (from.k == TK::Slice) return false;
    if (to.k == TK::FuncPtr)
        return from.k == TK::FuncPtr ? sameSig(*to.fn, *from.fn) : (from.k == TK::Ptr || from.integral() || from.k == TK::Other);
    if (from.k == TK::FuncPtr) return to.k == TK::Ptr || to.k == TK::Bool || to.k == TK::Other;
    return true;
}

// loose match: numbers exact, any pointer matches any pointer

bool Sema::sameElem(const Type& aWritten, const Type& bWritten) {
    const Type a = known(aWritten), b = known(bWritten);
    if (!a.known() || !b.known()) return true;
    if (a.num() && b.num()) return a.k == b.k;
    if (a.ptrlike() && b.ptrlike()) return true;
    if (a.k != b.k) return false;
    if (a.k == TK::Slice || a.k == TK::Array || a.k == TK::Owned) return sameElem(*a.elem, *b.elem);
    if (a.k == TK::FuncPtr) return sameSig(*a.fn, *b.fn);
    return baseKey(a.c) == baseKey(b.c);
}

bool Sema::sameSig(const FuncSig& a, const FuncSig& b) {
    if (a.params.size() != b.params.size() || a.variadic != b.variadic || !sameElem(a.ret, b.ret)) return false;
    for (size_t i = 0; i < a.params.size(); i++)
        if (!sameElem(a.params[i], b.params[i])) return false;
    return true;
}

// `to` receives `e` of type `from`: an array becomes a slice, `owned(v)` takes the wanted element type.

bool Sema::convert(Expr& e, const Type& to, const Type& from) {
    // two copies of one arena would both free its memory at their block's end
    if (from.k == TK::Other && from.c == "hn_arena" && e.k != EK::Arena) {
        err(e.loc, "an arena cannot be copied: pass &a, or use a.new(v) where it is");
        return true;
    }
    if (to.k == TK::Slice && from.k == TK::Array && sameElem(*to.elem, *from.elem)) { e.toSlice = true; return true; }
    if (to.k == TK::Owned && e.k == EK::OwnedNew) {
        const Type& v = *from.elem;
        const bool fits = !v.known() || (to.elem->num() && v.num()) ||
                          (to.elem->k == TK::Other ? sameElem(*to.elem, v) : compatible(*to.elem, v));
        if (fits) e.type = to;
        return fits;
    }
    return false;
}

std::shared_ptr<FuncSig> Sema::sigOf(const Func& f) {
    auto s = std::make_shared<FuncSig>();
    s->ret = f.ret;
    for (auto& p : f.params) s->params.push_back(p.type);
    s->variadic = f.variadic;
    return s;
}

std::string Sema::shown(const Type& t) {
    if (t.k == TK::Owned) return "owned<" + t.elem->c + ">";
    return t.c.empty() ? "this value" : t.c;
}

// ---- type helpers ----

void Sema::visitType(Type& t) {  // array length expressions are real expressions
    if (t.of) {  // typeof(expr): take the kind of the value, keep the spelling
        Type r = expr(*t.of);
        t.k = r.k;
        t.fn = r.fn;
        t.len = r.len;
        t.elem = r.elem;
        if (r.ptrlike() && !r.elem) t.elem = std::make_shared<Type>(pointee(r));
        if (r.k == TK::Other && arithOpaque(r)) t.c = r.c;
        return;
    }
    if (t.k == TK::Ptr && t.elem && t.elem->of) visitType(const_cast<Type&>(*t.elem));
    if (t.k != TK::Array && t.k != TK::Slice) return;
    if (t.k == TK::Array && t.len) expr(*t.len);
    if (t.elem && t.elem->k == TK::Owned) err(t.len ? t.len->loc : Loc{}, "an array or slice of owned<T> is not supported yet");
    if (t.elem) visitType(const_cast<Type&>(*t.elem));
}

// Arrays decay to pointers in value contexts, as in C.

Type Sema::decay(const Type& t) {
    if (t.k != TK::Array) return t;
    if (t.elem->k == TK::Array) {
        Type p{TK::Ptr, "void*"};
        p.elem = t.elem;
        return p;
    }
    return typeFromC(t.elem->c + "*");
}

Type Sema::sliceOf(const Type& elem) {
    Type s;
    s.k = TK::Slice;
    s.elem = std::make_shared<Type>(elem);
    s.c = elem.c + "[]";
    return s;
}

Type Sema::ownedOf(const Type& elem) {
    Type s;
    s.k = TK::Owned;
    s.elem = std::make_shared<Type>(elem);
    s.c = elem.c + "*";
    return s;
}

Type Sema::ptrTo(const Type& t) {
    if (t.k == TK::Array || t.k == TK::Slice || t.k == TK::FuncPtr) return {TK::Ptr, "void*"};
    return typeFromC(t.c + "*");
}

Type Sema::pointee(const Type& t) {
    if (t.elem) return *t.elem;
    std::string c = t.c;
    if (!c.empty()) c.pop_back();
    return typeFromC(c);
}

std::string Sema::baseKey(const std::string& c) {  // "const struct P" -> "struct P"
    std::string out, w;
    auto flush = [&] {
        if (!w.empty() && w != "const" && w != "volatile") out += (out.empty() ? "" : " ") + w;
        w.clear();
    };
    for (char ch : c) { if (ch == ' ') flush(); else w += ch; }
    flush();
    return out;
}

// Literal case labels, to catch duplicates. Empty = not a plain literal.

std::string Sema::constKey(const Expr& e) {
    if (e.k == EK::Int) return std::to_string(std::strtoull(e.text.c_str(), nullptr, 0));
    if (e.k == EK::Char) return "c" + e.text;
    if (e.k == EK::Unary && e.text == "-" && e.kids[0]->k == EK::Int)
        return "-" + std::to_string(std::strtoull(e.kids[0]->text.c_str(), nullptr, 0));
    return "";
}

const Stmt* Sema::member(const Stmt& s, const std::string& name) {  // looks inside anonymous members too
    for (auto& f : s.stmts) {
        if (f->anon) {
            if (const Stmt* m = member(*f->anon, name)) return m;
        } else if (f->name == name) {
            return f.get();
        }
    }
    return nullptr;
}

Type Sema::intLiteral(const std::string& s) {
    if (s.find("wb") != std::string::npos || s.find("WB") != std::string::npos) return {};  // C23 _BitInt: width unknown here
    std::string suf;
    for (size_t i = s.size(); i-- > 0 && (s[i] == 'u' || s[i] == 'U' || s[i] == 'l' || s[i] == 'L');) suf += s[i];
    bool u = suf.find_first_of("uU") != std::string::npos;
    int l = (int)std::count_if(suf.begin(), suf.end(), [](char c) { return c == 'l' || c == 'L'; });
    if (l >= 2) return typeOfKind(u ? TK::ULLong : TK::LLong);
    if (l == 1) return typeOfKind(u ? TK::ULong : TK::Long);
    if (u) return typeOfKind(TK::UInt);
    unsigned long long v = std::strtoull(s.c_str(), nullptr, 0);
    if (v <= (unsigned long long)INT_MAX) return typeOfKind(TK::Int);
    if (s.size() > 1 && s[0] == '0') {  // hex and octal constants take unsigned types too, as in C
        if (v <= (unsigned long long)UINT_MAX) return typeOfKind(TK::UInt);
        if (v > (unsigned long long)LLONG_MAX) return typeOfKind(TK::ULLong);
    }
    return typeOfKind(TK::LLong);
}

}  // namespace hn
