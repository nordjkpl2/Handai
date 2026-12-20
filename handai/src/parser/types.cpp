// Type words, struct/union/enum bodies.
#include "parser_impl.hpp"

#include <sstream>

namespace hn {

// A type name. A struct/enum tag used without its keyword (`Point p`) is a type only where a declaration
// can follow (name, `*`, `)`), so a variable that shares the tag's name still works as an expression.

bool Parser::typeStartAt(size_t k) const {
    const Token& x = at(k);
    if (x.k != T::Ident) return false;
    if (kTypeWords.contains(x.text) || kQualWords.contains(x.text)) return true;
    if (ownedAt(k)) return true;
    if ((kTypeofWords.contains(x.text) || x.text == "_BitInt") && at(k + 1).text == "(") return true;
    if (macroTypeAt(k)) return true;
    if (x.text == "thread_local") return at(k + 1).k == T::Ident && typeStartAt(k + 1);
    if (isQualMacro(x.text)) return at(k + 1).k == T::Ident && !at(k + 1).nl;
    if (x.text == "auto" || x.text == "constexpr") {  // `auto x = ..`, `constexpr int n = ..`
        const Token& n = at(k + 1);
        return (n.k == T::Ident && !kKeywords.contains(n.text)) || n.text == "*" || n.text == "&";
    }
    if (!isKnownTypedef(x.text) || hidden(x.text)) return false;
    if (at(k + 1).text == ".") return false;  // `P.make()`: a static method
    if (!isTagName(x.text) || inOwned_) return true;
    const Token& n = at(k + 1);
    if (n.text == "&" && at(k + 2).k == T::Ident && at(k + 3).text == "=") return true;  // `Point &p = ...`
    return (n.k == T::Ident && !kKeywords.contains(n.text)) || (n.k == T::Punct && (n.text == "*" || n.text == ")")) ||
           (inParams_ && n.text == ",") ||
           (n.k == T::Punct && n.text == "[" && at(k + 2).k == T::Punct && at(k + 2).text == "]");
}

// `owned<T>`: `owned` is a word of ours only when a type follows the `<`.

bool Parser::ownedAt(size_t k) const {
    if (at(k).k != T::Ident || at(k).text != "owned" || at(k + 1).text != "<") return false;
    const Token& n = at(k + 2);
    if (n.k != T::Ident) return false;
    if (kTypeWords.contains(n.text) || kQualWords.contains(n.text) || isKnownTypedef(n.text)) return true;
    if (!cpp_ || kKeywords.contains(n.text)) return false;
    size_t j = k + 3;  // a C++ class has no declaration hn reads: `owned<T> name`
    while (at(j).text == "*") j++;
    return at(j).text == ">" && at(j + 1).k == T::Ident;
}

// undeclared type name from a C header: `Name x`, `Name* x = ...`

bool Parser::unknownTypeAhead() const {
    if (cur().k != T::Ident || kKeywords.contains(cur().text)) return false;
    if (cpp_ && (isId("new") || isId("delete") || isId("throw") || isId("co_return") || isId("co_yield") || isId("co_await")))
        return false;
    size_t k = 1;
    while (at(k).k == T::Punct && at(k).text == "*") k++;
    if (cpp_ && (at(k).text == "&" || at(k).text == "&&")) {  // `Name& x`
        const Token &name = at(k + 1), &a = at(k + 2);
        return name.k == T::Ident && !name.nl && !kKeywords.contains(name.text) &&
               (a.text == "=" || a.text == ":" || a.text == ";" || a.text == "," || a.text == ")" || a.nl || a.k == T::Eof);
    }
    const Token& n = at(k);
    if (n.k != T::Ident || kKeywords.contains(n.text)) return false;
    if (k == 1) return !n.nl;
    if (at(1).nl || n.nl) return false;
    const Token& after = at(k + 1);  // `a * b` as a whole statement does nothing, so this is a declaration
    return after.k == T::Eof || after.nl ||
           (after.k == T::Punct && (after.text == "=" || after.text == ";" || after.text == "," || after.text == "["));
}

// never declared: leave it to the C compiler

void Parser::headerType(const std::string& name) {
    if (isKnownTypedef(name)) return;
    declareHeaderType(name, TK::Other);
    declareArithType(name);
}

// `unsigned`, `long long`: alone they are no declaration, so a type word on the next line continues them
static bool onlySizeWords(const std::vector<std::string>& ws) {
    for (const std::string& w : ws)
        if (w != "unsigned" && w != "signed" && w != "long" && w != "short" && w != "_Complex" && w != "__complex__") return false;
    return !ws.empty();
}

std::vector<std::string> Parser::typeWords() {
    std::vector<std::string> words;
    bool base = false;
    while (cur().k == T::Ident) {
        const std::string w = cur().text;
        // a type does not continue on the next line, except `int\n__attribute__((x))\nf(` and `unsigned\nlong x`
        if (base && cur().nl && !atAttribute() && !(kTypeWords.contains(w) && onlySizeWords(words))) break;
        if (atAttribute()) { words.push_back(attribute()); continue; }
        if (w == "_BitInt" && at(1).text == "(") { words.push_back(attribute()); base = true; continue; }  // C23
        if (w == "thread_local" && typeStartAt(0)) { words.push_back(w); p_++; continue; }
        if ((w == "auto" || w == "constexpr") && typeStartAt(0)) {  // neither is written to the C
            (w == "auto" ? sawAuto_ : sawConstexpr_) = true;
            p_++;
            continue;
        }
        if (!base && kTypeofWords.contains(w) && at(1).text == "(") { words.push_back(typeofWord()); base = true; continue; }
        if (!base && macroTypeAt(0)) { words.push_back(macroTypeWord()); base = true; continue; }
        if (kQualWords.contains(w)) { words.push_back(w); p_++; continue; }
        if (isQualMacro(w) && at(1).k == T::Ident && !at(1).nl) { words.push_back(w); p_++; continue; }
        // `int WINAPI WinMain(`, `void CALLBACK cb(`: a calling convention from a header
        if (base && allCaps(w) && at(1).k == T::Ident && !kAttrWords.contains(at(1).text) && at(2).text == "(") {
            declareQualMacro(w);
            words.push_back(w);
            p_++;
            continue;
        }
        if (w == "struct" || w == "union" || w == "enum") {
            if (base) break;
            words.push_back(w);
            p_++;
            std::string attrs;
            while (atAttribute()) attrs += attribute() + " ";
            words.push_back(tagged(w, attrs));
            base = true;
            continue;
        }
        if (kTypeWords.contains(w)) { words.push_back(w); p_++; base = true; continue; }
        // `unsigned __INT16_TYPE__` (GCC macro for a plain C type): the same as `__UINT16_TYPE__`
        if (words.size() == 1 && (words[0] == "unsigned" || words[0] == "signed") && w.starts_with("__INT") &&
            typeStartAt(0)) {
            words[0] = words[0] == "unsigned" ? "__U" + w.substr(2) : w;
            p_++;
            continue;
        }
        if (!base && ownedAt(0)) { words.push_back(ownedWord()); base = true; continue; }
        if (!base && typeStartAt(0)) { words.push_back(w); p_++; base = true; continue; }
        if (!base && unknownTypeAhead()) {
            headerType(w);
            words.push_back(w);
            p_++;
            base = true;
            continue;
        }
        break;
    }
    return words;
}

std::string Parser::typeofWord() {
    const bool unqual = cur().text == "typeof_unqual" || cur().text == "__typeof_unqual__";
    // GNU spellings work in every -std, C23 ones don't
    const std::string kw = unqual ? "__typeof_unqual__(" : "__typeof__(";
    p_ += 2;  // typeof (
    Type t;
    if (typeStartAt(0)) {
        const size_t from = p_;
        t = parseType();
        if (unqual) {  // the C compiler is the one that strips the qualifiers
            t.c = kw;
            for (size_t i = from; i < p_; i++) t.c += (i > from ? " " : "") + t_[i].text;
            t.c += ")";
            t.spelled = true;
        }
    } else {
        const size_t from = p_;
        ExprP e = parseExpr();
        std::string text = kw;
        for (size_t i = from; i < p_; i++) text += (i > from ? " " : "") + t_[i].text;
        t = Type{TK::Other, text + ")"};
        t.spelled = true;
        t.unqual = unqual;
        t.of = std::shared_ptr<Expr>(std::move(e));
    }
    expectP(")");
    std::string key = "typeof#" + std::to_string(typeofs_.size());
    typeofs_[key] = std::move(t);
    return key;
}

// `vector(8, short)`: a function-like macro whose body starts with a type. Kept as written, an opaque type.

bool Parser::macroTypeAt(size_t k) const {
    const Token& x = at(k);
    if (x.k != T::Ident || at(k + 1).text != "(" || !defs_.contains(x.text)) return false;
    std::string call = x.text;  // the call as written, expanded with its arguments
    for (size_t i = k + 1, deep = 0; at(i).k != T::Eof; i++) {
        call += " " + at(i).text;
        if (at(i).text == "(") deep++;
        else if (at(i).text == ")" && --deep == 0) break;
    }
    std::set<std::string> active;
    const std::string body = expand(call, active, 0);
    std::istringstream in(body);
    std::string first;
    while (in >> first && (first == "__attribute__" || first == "__extension__")) {
        if (first == "__extension__") continue;
        int deep = 0;  // skip `(( ... ))`
        for (std::string w; in >> w;)
            if (w == "(") deep++;
            else if (w == ")" && --deep == 0) break;
    }
    if (first == x.text) return false;  // object-like, or not called
    return kTypeWords.contains(first) || kQualWords.contains(first) || first == "struct" || first == "union" ||
           first == "enum" || isKnownTypedef(first);
}

std::string Parser::macroTypeWord() {
    std::string text = cur().text;
    p_++;
    for (int deep = 0;; p_++) {
        if (cur().k == T::Eof) fail("missing ')'");
        // one word, so a vector macro can be marked as one; a space only where two names would join
        const bool join = (std::isalnum((unsigned char)text.back()) || text.back() == '_') &&
                          (std::isalnum((unsigned char)cur().text[0]) || cur().text[0] == '_');
        text += (join ? " " : "") + cur().text;
        if (cur().text == "(") deep++;
        else if (cur().text == ")" && --deep == 0) { p_++; break; }
    }
    Type t{TK::Other, text};
    t.spelled = true;
    std::set<std::string> active;
    const std::string body = expand(text, active, 0);
    if (body.contains("vector_size") || body.contains("ext_vector_type"))
        declareArithType(text);
    std::string key = "typeof#" + std::to_string(typeofs_.size());
    typeofs_[key] = std::move(t);
    return key;
}

std::string Parser::ownedWord() {
    p_ += 2;  // owned <
    inOwned_ = true;  // here a tag name is followed by `>`
    if (cpp_ && cur().k == T::Ident && !kKeywords.contains(cur().text) && !typeStartAt(0)) headerType(cur().text);
    auto words = typeWords();
    inOwned_ = false;
    int ptr = pointers();
    Type elem = sliceSuffix(baseType(words, ptr));
    if (isP(">>") || elem.k == TK::Owned) fail("owned<owned<T>> is not supported");
    expectP(">");
    if (elem.k == TK::Array || elem.k == TK::FuncPtr || elem.k == TK::Void || elem.k == TK::Slice)
        fail("owned<T> needs a value type (scalar, pointer, struct or union)");
    Type t;
    t.k = TK::Owned;
    t.c = elem.c + "*";
    t.elem = std::make_shared<Type>(std::move(elem));
    std::string key = "owned<" + t.c + ">";
    ownedTypes_[key] = std::move(t);
    return key;
}

// Type words and `*`s -> Type.

Type Parser::baseType(const std::vector<std::string>& words, int ptr) {
    for (auto& w : words) {
        auto it = ownedTypes_.find(w);
        if (it == ownedTypes_.end()) continue;
        if (ptr) fail("a pointer to owned<T> is not supported");
        return it->second;
    }
    for (auto& w : words) {
        auto it = typeofs_.find(w);
        if (it == typeofs_.end()) continue;
        Type t = it->second;
        for (auto& q : words)
            if (q == "const" || q == "volatile") t.c = q + " " + t.c;
        for (int i = 0; i < ptr; i++) {
            Type pt{TK::Ptr, t.c + "*"};
            pt.elem = std::make_shared<Type>(t);
            t = std::move(pt);
        }
        if (ptr) t.quals = ptrQual_;
        return t;
    }
    Type t = classify(words, ptr);
    if (ptr) t.quals = ptrQual_;
    return t;
}

// After `struct`/`union`/`enum`: `Tag`, `Tag { ... }`, or an anonymous `{ ... }`. Returns the tag.

std::string Parser::tagged(const std::string& kw, const std::string& attrs) {
    std::string tag;
    Loc loc = cur().loc;
    if (cur().k == T::Ident) { tag = cur().text; p_++; }
    else if (!isP("{") && !isP(":")) fail("expected a tag name");
    Type underlying;
    if (kw == "enum" && isP(":") && at(1).k == T::Ident && (kTypeWords.contains(at(1).text) || isKnownTypedef(at(1).text))) {
        p_++;
        auto w = typeWords();
        underlying = baseType(w, 0);
    }
    bool def = isP("{");
    lastDefTag_ = def ? tag : "";
    if (tag.empty()) tag = "__hn_anon" + std::to_string(++*anonCounter_);
    if (kw == "enum" && def && !underlying.known() && enumHasData(t_, p_)) {  // `enum Pay { Cash, Card(int) }`
        if (blockDepth_) fail("an enum with data is declared at file level");
        declareType(tag, TK::Other, "struct " + tag, true);
        p_++;  // {
        dataEnum(tag, loc);
        lastDefTag_ = tag;
        return tag;
    }
    if (kw == "enum") declareType(tag, TK::Int, "enum " + tag, true);
    else declareType(tag, TK::Other, kw + " " + tag, true);  // before the body: fields may point to the type
    if (def) {
        auto s = mkS(kw == "enum" ? SK::Enum : SK::Struct, loc);
        s->name = tag;
        s->isUnion = kw == "union";
        s->attrs = attrs;
        s->type = underlying;
        p_++;  // {
        if (kw == "enum") enumBody(*s);
        else structBody(*s);
        while (atAttribute()) s->attrs += attribute() + " ";
        lastDefTag_ = tag;  // the body may have defined other tags
        pending_.push_back(std::move(s));
    }
    return tag;
}

void Parser::structBody(Stmt& s) {
    while (!isP("}")) {
        if (cur().k == T::Eof) fail("missing '}'");
        skipAttrs();
        if (isId("_Static_assert") || isId("static_assert")) { s.stmts.push_back(staticAssert()); continue; }
        if (cur().k == T::Directive) { s.stmts.push_back(directiveStmt()); continue; }
        if (macroLine()) { s.stmts.push_back(rawMacro()); continue; }
        const size_t before = pending_.size(), start = p_;
        while (isId("static")) p_++;
        auto words = typeWords();
        if (words.empty()) fail("expected a field type");
        // `union { ... };` / `struct { ... };` without a name: its members belong to this struct
        if ((words[0] == "struct" || words[0] == "union") && words.back().starts_with("__hn_anon") &&
            pending_.size() > before && (isP(";") || isP("}") || cur().nl)) {
            auto d = mkS(SK::Decl, cur().loc);
            d->anon = std::move(pending_.back());
            pending_.pop_back();
            s.stmts.push_back(std::move(d));
            acceptP(";");
            continue;
        }
        if (deferMethod(s, start)) continue;
        do {
            int ptr = pointers();
            auto d = mkS(SK::Decl, cur().loc);
            Loc nl = cur().loc;
            Type ty = isP(":") ? baseType(words, ptr) : declarator(words, ptr, d->name, nl, false);
            d->loc = nl;
            if (acceptP(":")) d->bits = parseTernary();
            d->attrs = trailingAttrs();
            d->type = ty;
            s.stmts.push_back(std::move(d));
        } while (acceptP(","));
        endStmt();
    }
    p_++;  // }
}

// `enum Pay { Cash, Card(unsigned short last4), Wire(int a, int b) }` becomes what one writes by hand in C:
//     enum Pay__tag { Pay_Cash, Pay_Card, Pay_Wire };
//     struct Pay__Card { unsigned short last4; };   struct Pay__Wire { int a; int b; };   (only variants with data)
//     union Pay__u { struct Pay__Card Card; struct Pay__Wire Wire; };
//     struct Pay { int tag; union Pay__u u; };
//     static struct Pay Card(unsigned short last4) { struct Pay r; r.tag = Pay_Card; r.u.Card.last4 = last4; return r; }
// Same size as the hand-written C. Constructors are static so they inline. Switch is handled in sema/enums.cpp.
void Parser::dataEnum(const std::string& tag, Loc loc) {
    DataEnum de;
    de.tag = tag;
    std::vector<ExprP> values;  // `Cash = 1`: the tag's value, as in a plain enum
    while (!isP("}")) {
        if (cur().k == T::Eof) fail("missing '}'");
        Variant v;
        v.name = expectIdent("a variant name");
        if (acceptP("(")) {
            bool variadic = false;
            paramList(v.fields, variadic);
            expectP(")");
            if (variadic) fail("a variant cannot take '...'");
            for (auto& f : v.fields)
                if (f.name.empty()) fail("give each field of '" + v.name + "' a name, as in " + v.name + "(int x)");
        }
        values.push_back(acceptP("=") ? parseTernary() : nullptr);
        declareVariant(v.name, tag, !v.fields.empty());
        de.variants.push_back(std::move(v));
        if (!acceptP(",") && !cur().nl) break;  // a line break separates items too
    }
    expectP("}");

    auto namedType = [&](const std::string& n, const char* kw) {
        declareType(n, TK::Other, std::string(kw) + " " + n, true);
        return baseType({kw, n}, 0);
    };
    auto field = [&](const std::string& name, const Type& type) {
        auto d = mkS(SK::Decl, loc);
        d->name = name;
        d->type = type;
        return d;
    };
    const std::string tagEnum = tag + "__tag", unionName = tag + "__u";
    auto en = mkS(SK::Enum, loc);
    en->name = tagEnum;
    for (size_t i = 0; i < de.variants.size(); i++) {
        en->stmts.push_back(field(tag + "_" + de.variants[i].name, typeOfKind(TK::Int)));
        en->stmts.back()->e = std::move(values[i]);
    }
    pending_.push_back(std::move(en));

    auto un = mkS(SK::Struct, loc);
    un->name = unionName;
    un->isUnion = true;
    for (auto& v : de.variants) {
        if (v.fields.empty()) continue;
        auto st = mkS(SK::Struct, loc);
        st->name = tag + "__" + v.name;
        for (auto& f : v.fields) st->stmts.push_back(field(f.name, f.type));
        un->stmts.push_back(field(v.name, namedType(st->name, "struct")));
        pending_.push_back(std::move(st));
    }
    const Type self = namedType(tag, "struct");
    Type unionType = namedType(unionName, "union");
    pending_.push_back(std::move(un));
    auto st = mkS(SK::Struct, loc);
    st->name = tag;
    st->stmts.push_back(field("tag", typeOfKind(TK::Int)));
    st->stmts.push_back(field("u", unionType));
    pending_.push_back(std::move(st));

    auto ident = [&](const std::string& n) { return mk(EK::Ident, loc, n); };
    auto member = [&](ExprP base, const std::string& m) {
        auto e = mk(EK::Member, loc, ".");
        e->member = m;
        e->kids.push_back(std::move(base));
        return e;
    };
    auto assign = [&](ExprP l, ExprP r) {
        auto e = mk(EK::Assign, loc, "=");
        e->kids.push_back(std::move(l));
        e->kids.push_back(std::move(r));
        auto s = mkS(SK::Expr, loc);
        s->e = std::move(e);
        return s;
    };
    for (auto& v : de.variants) {
        Func f;
        f.name = v.name;
        f.loc = loc;
        f.isStatic = true;
        f.ret = self;
        f.params = v.fields;
        auto body = mkS(SK::Block, loc);
        body->stmts.push_back(field("hn_r", self));
        body->stmts.push_back(assign(member(ident("hn_r"), "tag"), ident(tag + "_" + v.name)));
        for (auto& p : v.fields)
            body->stmts.push_back(assign(member(member(member(ident("hn_r"), "u"), v.name), p.name), ident(p.name)));
        auto ret = mkS(SK::Return, loc);
        ret->e = ident("hn_r");
        body->stmts.push_back(std::move(ret));
        f.body = std::move(body);
        synth_.push_back(std::move(f));
    }
    dataEnums_[tag] = std::move(de);
}

void Parser::enumBody(Stmt& s) {
    while (!isP("}")) {
        if (cur().k == T::Eof) fail("missing '}'");
        if (cur().k == T::Directive) {
            if (directiveWord(cur().text) == "define") noteMacro(cur().text);
            s.stmts.push_back(directiveStmt());
            continue;
        }
        if (cur().k == T::Ident && macros_.contains(cur().text) && at(1).text != "," && at(1).text != "=" && at(1).text != "}") {
            auto m = mkS(SK::Directive, cur().loc);
            m->name = rawGroup();
            if (acceptP(",")) m->name += ",";
            s.stmts.push_back(std::move(m));
            continue;
        }
        auto d = mkS(SK::Decl, cur().loc);
        skipAttrs();
        d->name = expectIdent("an enumerator name");
        d->type = typeOfKind(TK::Int);
        if (acceptP("=")) d->e = parseTernary();
        s.stmts.push_back(std::move(d));
        if (!acceptP(",") && !cur().nl) break;  // a line break separates items too
    }
    expectP("}");
}

}  // namespace hn
