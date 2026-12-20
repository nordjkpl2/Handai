// Expressions and initializer lists.
#include "parser_impl.hpp"

namespace hn {

namespace {

struct Prec { const char* op; int prec; };
const Prec kBinary[] = {{"*", 13}, {"/", 13}, {"%", 13}, {"+", 12}, {"-", 12}, {"<<", 11}, {">>", 11},
                        {"<", 10}, {"<=", 10}, {">", 10}, {">=", 10}, {"==", 9}, {"!=", 9}, {"&", 8},
                        {"^", 7},  {"|", 6},  {"&&", 5}, {"||", 4}};
const char* const kAssignOps[] = {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", nullptr};

}  // namespace

ExprP Parser::parseExpr() {  // with C's comma operator
    ExprP l = parseAssign();
    while (isP(",") && goesOn()) {
        auto e = mk(EK::Binary, cur().loc, ",");
        p_++;
        e->kids.push_back(std::move(l));
        e->kids.push_back(parseAssign());
        l = std::move(e);
    }
    return l;
}

ExprP Parser::parseAssign() {
    ExprP l = parseTernary();
    if (cur().k == T::Punct && goesOn()) {
        for (auto q = kAssignOps; *q; ++q) {
            if (cur().text == *q) {
                Loc loc = cur().loc;
                std::string op = cur().text;
                p_++;
                auto e = mk(EK::Assign, loc, op);
                e->kids.push_back(std::move(l));
                e->kids.push_back(op == "=" && isP("{") && !cpp_ ? parseInitList() : parseAssign());  // `p = {1, 2}`, typed by sema; C++ keeps its own meaning
                return e;
            }
        }
    }
    return l;
}

ExprP Parser::parseTernary() {
    ExprP c = parseBinary(4);
    if (isP("?") && goesOn()) {
        Loc loc = cur().loc;
        p_++;
        if (acceptP(":")) {  // GNU `a ?: b`
            auto b = mk(EK::Binary, loc, "?:");
            b->kids.push_back(std::move(c));
            b->kids.push_back(parseTernary());
            return b;
        }
        auto e = mk(EK::Ternary, loc, "?:");
        e->kids.push_back(std::move(c));
        e->kids.push_back(parseExpr());
        expectP(":");
        e->kids.push_back(parseTernary());
        return e;
    }
    return c;
}

ExprP Parser::parseBinary(int minPrec) {
    const size_t from = p_;
    ExprP l = parseUnary();
    while (cur().k == T::Punct && goesOn()) {
        int prec = -1;
        for (auto& b : kBinary)
            if (cur().text == b.op) prec = b.prec;
        if (prec < minPrec) break;
        Loc loc = cur().loc;
        std::string op = cur().text;
        if (cur().nl && (op == "+" || op == "-" || op == "*" || op == "&")) {  // valid C, but easy to misread
            std::string left;
            for (char ch : sourceOf(from, p_)) left += ch == '\n' || ch == '\r' ? ' ' : ch;
            warnings_.push_back({false, loc, "your expression `" + left + "` was cut by a line break and goes on with `" +
                                                 op + "` on this line, as in C (optional: you can put `" + op + "` at the end of the line before)"});
        }
        p_++;
        auto e = mk(EK::Binary, loc, op);
        e->kids.push_back(std::move(l));
        e->kids.push_back(parseBinary(prec + 1));
        l = std::move(e);
    }
    return l;
}

ExprP Parser::parseUnary() {
    Loc loc = cur().loc;
    if (isP("&&") && at(1).k == T::Ident) {  // GNU: the address of a label
        p_++;
        auto e = mk(EK::LabelAddr, loc, cur().text);
        p_++;
        return e;
    }
    if (isId("__real__") || isId("__imag__")) {  // GNU: the parts of a complex number, an lvalue
        auto e = mk(EK::Unary, loc, cur().text + " ");
        p_++;
        e->kids.push_back(parseUnary());
        return e;
    }
    if (cur().k == T::Punct) {
        const std::string& o = cur().text;
        if (o == "-" || o == "+" || o == "!" || o == "~" || o == "*" || o == "&" || o == "++" || o == "--") {
            std::string op = o;
            p_++;
            auto e = mk(EK::Unary, loc, op);
            e->kids.push_back(parseUnary());
            return e;
        }
        if (o == "(" && (typeStartAt(1) || unknownCast() || headerCast())) {  // cast or compound literal
            if (!typeStartAt(1)) headerType(at(1).text);
            p_++;
            Type ty = parseType();
            expectP(")");
            if (isP("{")) {  // (Point){1, 2}
                if (ty.k == TK::Slice && !ty.spelled) ty.k = TK::Array;  // `(int[]){1, 2}` keeps its C meaning
                auto e = mk(EK::Compound, loc, "compound");
                e->ctype = ty;
                e->kids.push_back(parseInitList());
                return e;
            }
            auto e = mk(EK::Cast, loc, "cast");
            e->ctype = ty;
            e->kids.push_back(parseUnary());
            return e;
        }
    }
    if (isId("sizeof") || isId("_Alignof") || isId("__alignof__") || isId("__alignof")) {
        const std::string kw = cur().text;
        p_++;
        if (isP("(") && (typeStartAt(1) || unknownPointerAt(1) || (at(2).text == ")" && headerTypedef(1)))) {
            if (!typeStartAt(1)) headerType(at(1).text);
            p_++;
            auto e = mk(EK::SizeofT, loc, kw);
            e->ctype = parseType();
            expectP(")");
            return e;
        }
        auto e = mk(EK::SizeofE, loc, kw);
        e->kids.push_back(parseUnary());
        return e;
    }
    return parsePostfix();
}

// `Name*)` can only be a type: an expression cannot end in `*`.

bool Parser::unknownPointerAt(size_t k) const {
    if (at(k).k != T::Ident || kKeywords.contains(at(k).text)) return false;
    size_t e = k + 1;
    while (at(e).text == "*") e++;
    return e > k + 1 && at(e).text == ")";
}

// `(Name*)x`, or `(Name) x` / `(Name) 5`: two operands in a row make no sense as an expression.

bool Parser::unknownCast() const {
    if (unknownPointerAt(1)) return true;
    if (at(1).k != T::Ident || kKeywords.contains(at(1).text) || at(2).text != ")") return false;
    const Token& n = at(3);
    if (n.nl) return false;
    return (n.k == T::Ident && (n.text == "sizeof" || !kKeywords.contains(n.text))) || n.k == T::Int || n.k == T::Float ||
           n.k == T::Str || n.k == T::Char;
}

bool Parser::headerTypedef(size_t k) const {
    return headerTypes_ && at(k).k == T::Ident && !kKeywords.contains(at(k).text) && headerTypes_->get().typedefs.contains(at(k).text);
}

// `(DWORD)-1`, `(socklen_t)(n)`: a subtraction or a call unless the name is a type, which the headers say.
bool Parser::headerCast() const {
    if (at(2).text != ")" || at(3).nl) return false;
    const std::string& n = at(3).text;
    return (n == "-" || n == "+" || n == "&" || n == "*" || n == "~" || n == "!" || n == "(") && headerTypedef(1);
}

ExprP Parser::parsePostfix() {
    ExprP e = parsePrimary();
    while (cur().k == T::Punct && goesOn()) {
        Loc loc = cur().loc;
        if (isP("(")) {
            p_++;
            auto c = mk(EK::Call, loc, "call");
            c->kids.push_back(std::move(e));
            if (!isP(")")) {
                const Expr& callee = *c->kids[0];
                const bool types = callee.k == EK::Ident &&
                                   (callee.text == "va_arg" || callee.text == "offsetof" || callee.text == "__builtin_offsetof" || callee.text == "__builtin_va_arg" || callee.text == "__builtin_types_compatible_p" || callee.text == "alignof");
                do c->kids.push_back(typeArg(types) ? typeArgExpr() : parseAssign());
                while (acceptP(","));
            }
            expectP(")");
            e = std::move(c);
        } else if (isP("++") || isP("--")) {
            auto u = mk(EK::Postfix, loc, cur().text);
            p_++;
            u->kids.push_back(std::move(e));
            e = std::move(u);
        } else if (isP("[")) {
            p_++;
            ExprP lo, hi;
            bool range = false;
            if (!isP(":")) lo = parseExpr();
            if (acceptP(":")) {  // a[lo:hi], a[:hi], a[lo:], a[:]: a slice of the elements
                range = true;
                if (!isP("]")) hi = parseExpr();
            }
            expectP("]");
            if (!range) {
                auto x = mk(EK::Index, loc, "[]");
                x->kids.push_back(std::move(e));
                x->kids.push_back(std::move(lo));
                e = std::move(x);
            } else {
                auto x = mk(EK::SliceOp, loc, "[:]");
                x->kids.push_back(std::move(e));
                x->member = std::string(lo ? "l" : "") + (hi ? "h" : "");
                if (lo) x->kids.push_back(std::move(lo));
                if (hi) x->kids.push_back(std::move(hi));
                e = std::move(x);
            }
        } else if (isP(".") || isP("->")) {
            auto m = mk(EK::Member, loc, cur().text);
            p_++;
            m->member = expectIdent("a member name");
            m->kids.push_back(std::move(e));
            e = std::move(m);
        } else break;
    }
    return e;
}

// `_Generic(x, int: a, default: b)`

ExprP Parser::parseGeneric() {
    auto g = mk(EK::Generic, cur().loc, "_Generic");
    p_++;
    expectP("(");
    g->kids.push_back(typeStartAt(0) ? typeArgExpr() : parseAssign());  // C2y: a type may be what is asked about
    while (acceptP(",")) {
        if (isId("default")) { p_++; g->types.push_back(Type{}); }
        else g->types.push_back(parseType());
        expectP(":");
        g->kids.push_back(parseAssign());
    }
    expectP(")");
    return g;
}

// `{ a, b, .x = c, [2] = d, { nested } }`

ExprP Parser::parseInitList() {
    auto l = mk(EK::InitList, cur().loc, "{}");
    expectP("{");
    bool comma = false;  // one was read after the last value
    while (!isP("}")) {
        if (cur().k == T::Eof) fail("missing '}'");
        if (cur().k == T::Directive) {
            l->kids.push_back(initDirective(comma));
            comma = false;
            continue;
        }
        if (isP(".") || isP("[") || (cur().k == T::Ident && at(1).k == T::Punct && at(1).text == ":"))
            l->kids.push_back(designated());
        else l->kids.push_back(isP("{") ? parseInitList() : parseAssign());
        comma = acceptP(",");
        if (!comma && cur().k != T::Directive) break;
    }
    expectP("}");
    return l;
}

// The line is kept as written. `member` holds the commas around it, which are the source's to place.

ExprP Parser::initDirective(bool commaBefore) {
    auto d = mk(EK::Directive, cur().loc, cur().text);
    p_++;
    d->member = commaBefore ? "<" : "";
    if (acceptP(",")) d->member += ">";
    return d;
}

// `.x = v`, `x: v`, `[i] = v`, and chains `[i].x = v` (the value of a link is the next link)

ExprP Parser::designated() {
    auto d = mk(EK::Designated, cur().loc, "designated");
    ExprP idx, hi;
    if (acceptP(".")) d->member = expectIdent("a field name");
    else if (cur().k == T::Ident) {  // GNU old style `x: v`, emitted as `.x = v`
        d->member = cur().text;
        p_ += 2;
        d->kids.push_back(isP("{") ? parseInitList() : parseAssign());
        return d;
    } else {
        expectP("[");
        idx = parseTernary();
        if (acceptP("...")) hi = parseTernary();  // GNU `[a ... b] =`
        expectP("]");
    }
    if (isP(".") || isP("[")) {
        d->kids.push_back(designated());
    } else {
        expectP("=");
        d->kids.push_back(isP("{") ? parseInitList() : parseAssign());
    }
    if (idx) d->kids.push_back(std::move(idx));
    if (hi) d->kids.push_back(std::move(hi));
    return d;
}

// After a string, a name on the same line can only be a macro that expands to more string.

void Parser::glueString(std::string& text) {
    for (;;) {
        if (cur().k == T::Str) text += " " + t_[p_++].text;
        else if (cur().k == T::Ident && !cur().nl && !kKeywords.contains(cur().text) && !kTypeWords.contains(cur().text))
            text += " " + rawGroup();
        else return;
    }
}

ExprP Parser::parsePrimary() {
    if (cpp_)
        if (ExprP e = cppPrimary()) return e;
    const Token& tk = cur();
    Loc loc = tk.loc;
    switch (tk.k) {
        case T::Int: { auto e = mk(EK::Int, loc, tk.text); p_++; return e; }
        case T::Float: { auto e = mk(EK::Float, loc, tk.text); p_++; return e; }
        case T::Str: {  // adjacent literals are one string; kept apart so escapes do not merge
            auto e = mk(EK::Str, loc, tk.text);
            p_++;
            glueString(e->text);
            return e;
        }
        case T::Char: { auto e = mk(EK::Char, loc, tk.text); p_++; return e; }
        case T::Ident: {
            if (tk.text == "_Generic") return parseGeneric();
            if (kKeywords.contains(tk.text) || kTypeWords.contains(tk.text)) fail("unexpected '" + tk.text + "'");
            if (isKnownTypedef(tk.text) && at(1).text == "{" && !at(1).nl) {  // `Point{1, 2}` is `(Point){1, 2}`
                auto c = mk(EK::Compound, loc, "compound");
                c->ctype = baseType({tk.text}, 0);
                p_++;
                c->kids.push_back(parseInitList());
                return c;
            }
            if (at(1).k == T::Str && !at(1).nl) {  // `VERSION "\n"`: a macro that is part of a string
                auto e = mk(EK::Str, loc, tk.text);
                p_++;
                glueString(e->text);
                return e;
            }
            auto e = mk(EK::Ident, loc, tk.text);
            p_++;
            if (!variantEnum(tk.text).empty() && !variantHasPayload(tk.text) && !isP("(")) {  // `Cash` is `Cash()`
                auto c = mk(EK::Call, loc, "call");
                c->kids.push_back(std::move(e));
                return c;
            }
            return e;
        }
        default: break;
    }
    if (isP("(")) {
        // `(a, b) => expr`: C cannot assign to a parenthesized comma, so `=>` here is ours
        if (at(1).k == T::Ident && at(2).text == "," && at(3).k == T::Ident && at(4).text == ")" && at(5).text == "=>") {
            auto l = mk(EK::Lambda, loc, at(1).text);
            l->member = at(3).text;
            p_ += 6;
            l->kids.push_back(parseTernary());
            return l;
        }
        p_++;
        if (isP("{")) {  // GNU `({ ... })`
            auto s = mk(EK::StmtExpr, loc, "({})");
            s->body = parseBlock();
            expectP(")");
            return s;
        }
        ExprP e = parseExpr();
        expectP(")");
        return e;
    }
    fail("expected an expression");
}

ExprP Parser::mk(EK k, Loc loc, std::string text) {
    auto e = std::make_unique<Expr>();
    e->k = k;
    e->loc = loc;
    e->text = std::move(text);
    return e;
}

// A type where a call expects an expression. A C expression never starts with a type keyword.

bool Parser::typeArg(bool callTakesTypes) const {
    if (cur().k != T::Ident) return false;
    return kTypeWords.contains(cur().text) || (callTakesTypes && typeStartAt(0));
}

ExprP Parser::typeArgExpr() {
    auto e = mk(EK::TypeArg, cur().loc, "type");
    e->ctype = parseType();
    if (e->ctype.k == TK::Slice) {  // C meaning here: `__builtin_types_compatible_p(int[5], int[])`, an incomplete array
        Type a;
        a.k = TK::Array;
        a.elem = e->ctype.elem;
        a.c = e->ctype.c;
        e->ctype = std::move(a);
    }
    return e;
}

}  // namespace hn
