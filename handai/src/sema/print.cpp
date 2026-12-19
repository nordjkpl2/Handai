// print / write: the format is checked and lowered to printf's here.
#include "sema_impl.hpp"

namespace hn {

// print("x = {}\n", x) -> printf("x = %d\n", x), with the format checked at compile time.
Type Sema::formatCall(Expr& e, const Builtin& b) {
    e.builtin = &b;
    P_.usedBuiltins.insert(&b);
    std::vector<Type> args;
    for (size_t i = 1; i < e.kids.size(); i++) args.push_back(expr(*e.kids[i]));
    if (e.kids.size() < 2 || e.kids[1]->k != EK::Str || e.kids[1]->text[0] != '"') {
        err(e.loc, "the first argument of '" + b.name + "' must be a string literal");
        return typeOfKind(TK::Void);
    }
    const std::string& lit = e.kids[1]->text;
    std::string in = lit.substr(1, lit.size() - 2), out;
    size_t holes = 0;
    e.casts.assign(args.size() - 1, "");
    for (size_t i = 0; i < in.size(); i++) {
        char c = in[i];
        if (c == '\\' && i + 1 < in.size()) { out += c; out += in[++i]; continue; }
        if (c == '"') {  // end of one adjacent literal: keep the seam, so escapes stay apart
            size_t next = in.find('"', i + 1);
            if (next == std::string::npos) next = in.size() - 1;
            out += in.substr(i, next - i + 1);
            i = next;
            continue;
        }
        if (c == '%') { out += "%%"; continue; }
        if (c == '{' && i + 1 < in.size() && in[i + 1] == '{') { out += '{'; i++; continue; }
        if (c == '}' && i + 1 < in.size() && in[i + 1] == '}') { out += '}'; i++; continue; }
        if (c == '{') {
            if (i + 1 >= in.size() || in[i + 1] != '}') {
                err(e.kids[1]->loc, "only '{}' placeholders are supported yet");
                return typeOfKind(TK::Void);
            }
            i++;
            if (holes + 1 < args.size()) {  // args[0] is the format string itself
                out += spec(args[holes + 1], e.casts[holes], *e.kids[holes + 2]);
            } else {
                out += "%d";  // reported below
            }
            holes++;
            continue;
        }
        out += c;
    }
    if (holes != args.size() - 1)
        err(e.loc, "format string has " + std::to_string(holes) + " '{}' but " + std::to_string(args.size() - 1) + " argument(s) given");
    e.fmt = out;
    return typeOfKind(TK::Void);
}

std::string Sema::spec(const Type& t0, std::string& cast, const Expr& arg) {
    Type t = decay(t0);
    switch (t.k) {
        case TK::Bool: case TK::Short: case TK::Int: return "%d";
        case TK::UShort: case TK::UInt: return "%u";
        case TK::Char: return "%c";
        case TK::SChar: case TK::Long: case TK::LLong: cast = "(long long)"; return "%lld";
        case TK::UChar: case TK::ULong: case TK::ULLong: cast = "(unsigned long long)"; return "%llu";
        case TK::Float: case TK::Double: return "%g";
        case TK::LDouble: return "%Lg";
        case TK::Str: return "%s";
        case TK::Ptr: case TK::FuncPtr: cast = "(void*)"; return "%p";
        default:
            if (t.known() && !P_.cpp) {
                err(arg.loc, "cannot print a value of this type with '{}'");
            } else if (haveInclude_ || P_.cpp) {  // a header or macro gave it: the C compiler picks (lib/core/any.h)
                P_.usesAny = true;
                cast = "HN_ANY";
                return "%s";
            }
            return "%d";
    }
}

}  // namespace hn
