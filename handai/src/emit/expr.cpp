// Expressions, and print / write.
#include "emitter.hpp"

namespace hn {

// `top`: no outer parentheses needed.

std::string Emitter::expr(const Expr& e, bool top) {
    std::string s = exprInner(e, top);
    if (e.addr) return "&(" + s + ")";  // argument of a `mut` parameter
    if (e.toSlice) {  // an array passed where a slice is expected
        usesSlice_ = true;
        return "((hn_slice){(void*)" + s + ", sizeof(" + s + ") / sizeof((" + s + ")[0])})";
    }
    return s;
}

std::string Emitter::converted(const Type& to, const Expr& e) {
    const std::string v = expr(e, true);
    if (!P_.cpp || (to.k != TK::Ptr && to.k != TK::Str && to.k != TK::FuncPtr)) return v;
    if (e.type.k != TK::Ptr || !e.type.c.contains("void*") || to.c.contains("void*"))
        return v;
    return "(" + declarator(to, "") + ")(" + v + ")";
}

std::string Emitter::argsOf(const Expr& e) {
    std::string s = e.member;
    for (size_t i = 0; i < e.kids.size(); i++) s += (i ? ", " : "") + expr(*e.kids[i], true);
    return s + (e.member == "{" ? "}" : ")");
}

// `s.ptr` reads as `(T*)s.ptr`, which C cannot assign to: `=` writes the void* field, the others move it in elements of
// T through hn_step (lib/core/slice.h, inline), which names the slice once: `xs[i++].ptr++` runs `i++` once.
std::string Emitter::slicePtrWrite(const Expr& e) {
    const bool assign = e.k == EK::Assign, step = (e.k == EK::Unary || e.k == EK::Postfix) && (e.text == "++" || e.text == "--");
    if (!assign && !step) return "";
    const Expr& x = *e.kids[0];
    if (x.k != EK::Member || x.member != "ptr") return "";
    const Type& bt = x.kids[0]->type;
    const bool viaPtr = x.text == "->" && bt.k == TK::Ptr && bt.elem && bt.elem->k == TK::Slice;
    if (bt.k != TK::Slice && !viaPtr) return "";
    usesSlice_ = true;
    const std::string field = expr(*x.kids[0]) + x.text + "ptr";
    if (e.text == "=") return "(" + field + " = " + expr(*e.kids[1], true) + ")";
    const Type& el = viaPtr ? *bt.elem->elem : *bt.elem;
    const std::string by = step ? std::string("1") : "(" + expr(*e.kids[1], true) + ")";
    const char op = e.text[0];  // `+` or `-`: C has no other arithmetic on a pointer
    return "((" + declarator(el, "*") + ")" + (e.k == EK::Postfix ? "hn_stepp" : "hn_step") + "(&" + field + ", " +
           (op == '-' ? "-" : "") + "(ptrdiff_t)" + by + " * (ptrdiff_t)sizeof(" + declarator(el, "") + ")))";
}

std::string Emitter::exprInner(const Expr& e, bool top) {
    if (std::string w = slicePtrWrite(e); !w.empty()) return w;
    auto wrap = [&](const std::string& s) { return top ? s : "(" + s + ")"; };
    switch (e.k) {
        case EK::Int: case EK::Float: case EK::Str: case EK::Char: return e.text;
        case EK::Ident:
            if (e.text == "this") return "hn_this";  // a method's object: `this` is a C++ keyword
            if (atFileScope_)
                if (auto c = constInts_.find(e.text); c != constInts_.end()) return c->second;
            if (P_.cpp && e.moved && e.var && P_.owning(e.var->type)) {  // a struct: its fields let go, inlined
                std::string out = "[&] { auto hn_t = " + e.text + "; ";
                for (const std::string& f : *P_.owning(e.var->type)) out += e.text + "." + f + " = nullptr; ";
                return out + "return hn_t; }()";
            }
            if (P_.cpp && e.moved) return "hn_take(" + e.text + ")";  // the guard of this variable lets go
            return e.byRef ? "(*" + e.text + ")" : e.text;
        case EK::Unary: return wrap(e.text + expr(*e.kids[0]));
        case EK::Postfix: return wrap(expr(*e.kids[0]) + e.text);
        case EK::Binary:  // a comma is always wrapped: unwrapped it would split an argument list
            if (e.text == ",") return "(" + expr(*e.kids[0]) + ", " + expr(*e.kids[1]) + ")";
            return wrap(expr(*e.kids[0]) + " " + e.text + " " + expr(*e.kids[1]));
        case EK::Assign:
            return wrap(expr(*e.kids[0]) + " " + e.text + " " +
                        (e.text == "=" ? converted(e.kids[0]->type, *e.kids[1]) : expr(*e.kids[1], true)));
        case EK::Raw:
            if (!e.text.empty() && e.text[0] == '[') return e.text;  // a lambda: its kids are not arguments
            return e.text + (e.member.empty() ? "" : argsOf(e));
        case EK::Ternary: return wrap(expr(*e.kids[0]) + " ? " + expr(*e.kids[1]) + " : " + expr(*e.kids[2]));
        case EK::Cast: return "((" + declarator(e.ctype, "") + ")" + expr(*e.kids[0]) + ")";
        case EK::SizeofT: return e.text + "(" + declarator(e.ctype, "") + ")";  // sizeof, _Alignof
        case EK::SizeofE: return e.text + "(" + expr(*e.kids[0], true) + ")";
        case EK::TypeArg: return declarator(e.ctype, "");
        case EK::Directive: return e.text;  // only met in an initializer list, which places it
        case EK::OwnedNew:
            if (!e.text.empty()) return "(" + expr(*e.kids[0], true) + ")";  // an adopted pointer: nothing to do
            return ownNew(*e.type.elem, expr(*e.kids[0], true));
        case EK::Arena:
            if (e.text == "make") return "hn_arena_make(" + expr(*e.kids[0], true) + ")";
            if (e.text == "free") return "hn_arena_free(&" + expr(*e.kids[0]) + ")";
            return ownNew(*e.type.elem, expr(*e.kids[1], true), expr(*e.kids[0]));
        case EK::LabelAddr: return wrap("&&" + e.text);
        case EK::StmtExpr: {
            std::ostringstream inner;
            std::swap(o_, inner);
            block(*e.body);
            std::swap(o_, inner);
            return "(" + inner.str() + ")";
        }
        case EK::Generic: {
            std::string s = "_Generic(" + expr(*e.kids[0], true);
            for (size_t i = 1; i < e.kids.size(); i++)
                s += ", " + (e.types[i - 1].known() ? declarator(e.types[i - 1], "") : std::string("default")) + ": " +
                     expr(*e.kids[i], true);
            return s + ")";
        }
        case EK::Index: {
            const Type& bt = e.kids[0]->type;
            if (bt.k == TK::Slice) {  // *(T*)hn_at(s, i, sizeof(T)): an lvalue, checked
                usesSlice_ = true;
                const Type& el = *bt.elem;
                return "(*(" + declarator(el, "*") + ")hn_at(" + expr(*e.kids[0], true) + ", " + expr(*e.kids[1], true) +
                       ", sizeof(" + declarator(el, "") + ")))";
            }
            return expr(*e.kids[0]) + "[" + expr(*e.kids[1], true) + "]";
        }
        case EK::SliceOp: {
            usesSlice_ = true;
            const Type& bt = e.kids[0]->type;
            bool hasLo = e.member.contains('l'), hasHi = e.member.contains('h');
            size_t k = 1;
            std::string lo = hasLo ? expr(*e.kids[k++], true) : "0";
            std::string hi = hasHi ? expr(*e.kids[k], true) : "HN_END";
            std::string sz = "sizeof(" + declarator(*e.type.elem, "") + ")";
            if (bt.k == TK::Slice || bt.k == TK::Array)
                return "hn_sub(" + expr(*e.kids[0], true) + ", " + lo + ", " + hi + ", " + sz + ")";
            return "hn_subp((void*)(" + expr(*e.kids[0], true) + "), " + lo + ", " + hi + ", " + sz + ")";
        }
        case EK::Member: {
            const Type& bt = e.kids[0]->type;
            const bool viaPtr = e.text == "->" && bt.k == TK::Ptr && bt.elem && bt.elem->k == TK::Slice;
            if ((bt.k == TK::Slice || viaPtr) && e.member == "ptr") {  // typed view of the raw pointer
                usesSlice_ = true;
                const Type& el = viaPtr ? *bt.elem->elem : *bt.elem;
                return "((" + declarator(el, "*") + ")" + expr(*e.kids[0]) + e.text + "ptr)";
            }
            return expr(*e.kids[0]) + (e.arrow ? "->" : e.text) + e.member;
        }
        case EK::Compound: return "((" + declarator(e.ctype, "") + ")" + expr(*e.kids[0]) + ")";
        case EK::InitList: {
            if (e.kids.empty()) return P_.cpp ? "{}" : "{0}";  // {} is not C before C23
            std::string s = "{";
            for (size_t i = 0; i < e.kids.size(); i++) {
                const Expr& k = *e.kids[i];
                if (k.k == EK::Directive) {
                    if (k.member.contains('<')) s += ",";
                    s += "\n" + k.text + "\n";
                    if (k.member.contains('>')) s += ",";
                    continue;
                }
                if (i && e.kids[i - 1]->k != EK::Directive) s += ", ";
                s += expr(k, true);
            }
            return s + "}";
        }
        case EK::Designated: {  // `[i].x = v`: only the last link of a chain has the `=`
            std::string head = !e.member.empty() ? "." + e.member
                               : "[" + expr(*e.kids[1], true) +
                                     (e.kids.size() > 2 ? " ... " + expr(*e.kids[2], true) : "") + "]";
            return head + (e.kids[0]->k == EK::Designated ? "" : " = ") + expr(*e.kids[0], true);
        }
        case EK::Call: {
            if (e.builtin) return e.builtin->sorter.empty() ? formatCall(e) : sortCall(e);
            std::string s = expr(*e.kids[0]) + "(";
            for (size_t i = 1; i < e.kids.size(); i++) {
                const bool known = e.target && i - 1 < e.target->params.size() && !e.kids[i]->addr;
                s += (i > 1 ? ", " : "") +
                     (known ? converted(e.target->params[i - 1].type, *e.kids[i]) : expr(*e.kids[i], true));
            }
            if (e.target)  // defaults of the parameters left out
                for (size_t i = e.kids.size() - 1; i < e.target->params.size(); i++)
                    s += (i ? ", " : "") + expr(*e.target->params[i].def, true);
            s += ")";
            const std::string sync = waits(e);
            return sync.empty() ? s : "(" + sync + "(), " + s + ")";
        }
        case EK::Lambda: return "";  // written by sortCall
    }
    return "";
}

// One function per element type and order. The comparison is an inline function the sort calls by name, so the C
// compiler puts it in the loop.
std::string Emitter::sortCall(const Expr& e) {
    usesSlice_ = true;
    const Type& elem = *e.kids[1]->type.elem;
    const std::string type = declarator(elem, "");
    std::string a = "a", b = "b", order = "*a < *b";
    if (e.kids.size() > 2) {
        a = e.kids[2]->text;
        b = e.kids[2]->member;
        order = expr(*e.kids[2]->kids[0], true);
    }
    std::string& name = sorts_[type + "\n" + a + "\n" + b + "\n" + order];
    if (name.empty()) {
        name = "hn_sort_" + std::to_string(sorts_.size() - 1);
        sortCode_ += "static inline int " + name + "_less(" + declarator(elem, "*" + a) + ", " + declarator(elem, "*" + b) +
                     ") {\n    return " + order + ";\n}\n" + e.builtin->sorter + "(" + name + ", " + type + ", " + name +
                     "_less)\nstatic inline void " + name + "_slice(hn_slice s) { " + name + "((" + declarator(elem, "*") +
                     ")s.ptr, s.len); }\n";
    }
    return name + "_slice(" + expr(*e.kids[1], true) + ")";
}

std::string Emitter::fmtArgs(const Expr& e) {
    std::string s;
    for (size_t i = 2; i < e.kids.size(); i++) {
        const std::string& c = e.casts[i - 2];
        if (c == "HN_ANY") s += ", HN_ANY(" + expr(*e.kids[i], true) + ")";
        else s += ", " + (c.empty() ? expr(*e.kids[i], true) : c + expr(*e.kids[i]));
    }
    return s;
}

// The format without placeholders as a plain string literal body.

std::string Emitter::plain(const std::string& fmt) {
    std::string raw;
    for (size_t i = 0; i < fmt.size(); i++) {
        if (fmt[i] == '%' && i + 1 < fmt.size() && fmt[i + 1] == '%') i++;  // sema doubled every '%'
        raw += fmt[i];
    }
    return raw;
}

// No placeholders: the text and its length, nothing parsed at run time. Otherwise a printf-style call.
std::string Emitter::formatCall(const Expr& e) {
    if (e.kids.size() == 2) {
        std::string raw = plain(e.fmt);
        return e.builtin->text + "(\"" + raw + "\", sizeof(\"" + raw + "\") - 1)";
    }
    return e.builtin->values + "(\"" + e.fmt + "\"" + fmtArgs(e) + ")";
}

// A call into C that the package of a used name lists as waiting (`#pragma hn waits`): whatever was printed must be
// on screen first. Returns the function that makes it so, empty if none is needed.
std::string Emitter::waits(const Expr& e) {
    const Expr& callee = *e.kids[0];
    if (callee.k != EK::Ident || defined_.contains(callee.text)) return "";
    for (const Builtin* b : P_.usedBuiltins) {
        if (b->waitCalls.contains(callee.text)) return b->sync;
        for (size_t i = 1; i < e.kids.size(); i++)
            if (e.kids[i]->k == EK::Ident && b->waitArgs.contains(e.kids[i]->text)) return b->sync;
    }
    return "";
}

}  // namespace hn
