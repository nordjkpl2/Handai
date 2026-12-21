// C++ inside a program: the forms hn follows (so its checks still see the values), and the copying of everything
// else as written, for the C++ compiler.
#include "parser_impl.hpp"

namespace hn {

// The source from token `from` up to the end of token `to - 1`.
std::string Parser::sourceOf(size_t from, size_t to) const {
    if (to <= from) return "";
    if (text_ && t_[to - 1].end <= text_->size() && t_[from].at <= t_[to - 1].end)
        return text_->substr(t_[from].at, t_[to - 1].end - t_[from].at);
    std::string out;
    for (size_t i = from; i < to; i++) out += (i == from ? "" : t_[i].nl ? "\n" : " ") + t_[i].text;
    return out;
}

std::vector<std::string> Parser::namesIn(size_t from, size_t to) const {
    std::vector<std::string> out;
    for (size_t i = from; i < to; i++) {
        const Token& x = t_[i];
        if (x.k != T::Ident || kKeywords.contains(x.text) || kTypeWords.contains(x.text)) continue;
        if (i > from && (t_[i - 1].text == "." || t_[i - 1].text == "->")) continue;
        out.push_back(x.text);
    }
    return out;
}

void Parser::skipBalanced() {
    int depth = 0;
    do {
        if (cur().k == T::Eof) fail("missing a closing bracket");
        if (isP("(") || isP("[") || isP("{")) depth++;
        else if (isP(")") || isP("]") || isP("}")) depth--;
        p_++;
    } while (depth > 0);
}

// At file level: what only C++ has, copied whole. `isFunction`: it goes among the functions, after the globals.
bool Parser::cppItemAhead(bool& isFunction) const {
    isFunction = false;
    if (cur().k != T::Ident) return false;
    const std::string& w = cur().text;
    if (w == "class" || w == "namespace" || w == "template" || w == "using" || w == "friend") return true;
    if (w == "enum" && (at(1).text == "class" || at(1).text == "struct")) return true;
    // `constexpr int sq(int x) { .. }`: kept in its place, since a constant initializer after it needs the body
    if (w == "consteval" || w == "constexpr") {
        for (size_t k = 1; at(k).k != T::Eof; k++) {
            const std::string& x = at(k).text;
            if (x == "=" || x == ";" || x == "{") return false;  // a constant: hn reads it
            if (x != "(") continue;
            const size_t end = pastGroup(k);
            return end && (at(end).text == "{" || at(end).text == "->" || at(end).text == "noexcept" ||
                           at(end).text == "const" || at(end).text == "requires");
        }
    }
    if (w == "extern" && at(1).text == "\"C++\"") return true;
    if (w == "struct" || w == "union") {
        size_t k = 1;
        if (at(k).k == T::Ident) k++;
        if (at(k).text == ":") return true;
        if (at(k).text != "{") return false;
        // methods, constructors, access words or default values: a C++ class
        int depth = 0;
        for (; at(k).k != T::Eof; k++) {
            const std::string& x = at(k).text;
            if (x == "{") depth++;
            else if (x == "}") { if (!--depth) return false; }
            else if (depth == 1 && (x == "(" || x == "=" || x == "~" || x == "operator" || x == "public" ||
                                    x == "private" || x == "protected" || x == "static"))
                return true;
        }
        return false;
    }
    // `int Shape::area() {`, `bool operator<(..)`, `auto f() {`
    for (size_t k = 0; at(k).k != T::Eof; k++) {
        const std::string& x = at(k).text;
        if (x == "operator" || (at(k).k == T::Ident && x.contains("::") && at(k + 1).text == "(" && k > 0))
            return isFunction = true;
        if (x == "(" || x == ";" || x == "=" || x == "{") break;
    }
    if (w == "auto" && at(1).k == T::Ident && at(2).text == "(") return isFunction = true;
    return false;
}

// At `name(`: a variable built with these arguments (`std::thread t(run)`), not a function. As in C++, what can
// be a declaration is one: only arguments that are values make it a variable.
bool Parser::constructorAhead() const {
    const Token& a = at(2);
    const size_t end = pastGroup(1);
    if (!end || at(end).text == "{" || at(end).text == ":" || a.text == ")" || a.text == "...") return false;
    if (a.k == T::Int || a.k == T::Float || a.k == T::Str || a.k == T::Char || a.text == "[" || a.text == "&" ||
        a.text == "*" || a.text == "-" || a.text == "!")
        return true;
    if (a.k != T::Ident || typeStartAt(2)) return false;
    const std::string& n = at(3).text;
    return n == "." || n == "->" || n == "(" || n == "+" || n == "/";
}

// Where the body of the `if (..)`, `for (..)`, `else`.. at p_ starts (p_ itself for any other statement). The end of
// the header's line is not the end of the statement: a `;` there would take the body out of it.
size_t Parser::bodyAt() const {
    size_t k = 0;
    for (;;) {
        const Token& x = at(k);
        if (x.k == T::Directive || x.text == "else" || x.text == "do") {
            k++;
        } else if (x.k == T::Ident && (x.text == "if" || x.text == "for" || x.text == "while" || x.text == "switch")) {
            const size_t open = at(k + 1).text == "constexpr" ? k + 2 : k + 1;
            const size_t end = at(open).text == "(" ? pastGroup(open) : 0;
            if (!end) return p_ + k;
            k = end;
        } else {
            return p_ + k;
        }
    }
}

// From here to the end of the item or statement, as written.
StmtP Parser::cppRaw(bool item) {
    auto s = mkS(SK::Directive, cur().loc);
    const size_t from = p_;
    const bool oneLine = !item || isId("using");  // may end at the end of its line, without `;`
    const size_t body = item ? from : bodyAt();
    int depth = 0;
    while (cur().k != T::Eof) {
        if (isP("(") || isP("[") || isP("{")) {
            depth++;
        } else if (isP(")") || isP("]") || isP("}")) {
            if (!depth) break;  // the block around ends here
            depth--;
            if (!depth && isP("}")) {
                p_++;
                if (acceptP(";")) break;
                if (isId("catch") || isId("else") || isId("while") || (!cur().nl && (cur().k == T::Ident || isP("*"))))
                    continue;
                break;
            }
        } else if (!depth && isP(";")) {
            p_++;
            break;
        }
        p_++;
        if (oneLine && !depth && cur().nl && p_ > body) {
            static const std::set<std::string> carries = {"+", "-", "*", "/", "=", ",", "<", ">", "&&", "||",
                                                          ".", "->", ":", "?", "<<", ">>", "{", "(", "&", "|"};
            if (!carries.contains(t_[p_ - 1].text) && !carries.contains(cur().text)) break;
        }
    }
    if (p_ == from) fail("hn cannot read this");
    s->asWritten = true;
    s->name = sourceOf(from, p_);
    if (s->name.empty() || s->name.back() != ';') s->name += ";";
    s->args = namesIn(from, p_);
    // `auto [a, b] = ...` declares: say which, so `a = 1` afterwards assigns. Inside `( )` or `{ }`, as in
    // `for (auto& [k, v] : m)`, the names end with what they are in.
    int inside = 0;
    for (size_t i = from; i + 1 < p_; i++)
        if (t_[i].text == "(" || t_[i].text == "{") inside++;
        else if (t_[i].text == ")" || t_[i].text == "}") inside--;
        else if (!inside && (t_[i].text == "auto" || t_[i].text == "&" || t_[i].text == "&&") && t_[i + 1].text == "[")
            for (size_t k = i + 2; k < p_ && t_[k].text != "]"; k++)
                if (t_[k].k == T::Ident) s->args.push_back("+" + t_[k].text);
    return s;
}

// The same in a C program, with a warning. A bracket left open is a typo, not C that hn does not know: `why` stands.
StmtP Parser::cRaw(bool item, const CompileError& why) {
    const size_t from = p_;
    int depth = 0, ifs = 0;
    StmtP s;
    try {
        s = cppRaw(item);
    } catch (const CompileError&) {
        throw why;
    }
    for (size_t i = from; i < p_; i++) {
        const std::string& x = t_[i].text;
        if (t_[i].k == T::Directive) {
            const std::string d = directiveWord(x);
            ifs += d.starts_with("if") ? 1 : d == "endif" ? -1 : 0;
        }
        if (t_[i].k == T::Punct) depth += x == "(" || x == "[" || x == "{" ? 1 : x == ")" || x == "]" || x == "}" ? -1 : 0;
    }
    if (depth || (item && ifs)) throw why;  // file level: items move, so an #if must not be cut in two
    warnings_.push_back({false, why.loc, "hn cannot read this, so it goes to the C compiler as written, unchecked: " + why.msg});
    return s;
}

// C of the file level that hn could not read: types go among the types, the rest after the globals. The names it
// may declare (outside its braces and parameters) are known from here on, as macros are.
void Parser::placeRawItem(size_t from, StmtP raw, Program& prog) {
    int depth = 0;
    std::string last;
    for (size_t i = from; i < p_; i++) {
        const Token& x = t_[i];
        if (x.text == "(" || x.text == "[" || x.text == "{") depth++;
        else if (x.text == ")" || x.text == "]" || x.text == "}") depth--;
        if (x.k != T::Ident || kKeywords.contains(x.text) || kTypeWords.contains(x.text)) continue;
        if (depth && t_[i - 1].text != "*") continue;
        macros_.insert(x.text);
        last = x.text;
    }
    const bool isTypedef = t_[from].text == "typedef";
    const bool tag = t_[from].text == "struct" || t_[from].text == "union" || t_[from].text == "enum";
    if (isTypedef) {
        macros_.erase(last);
        declareType(last, TK::Other, last, false);
    }
    const bool onlyType = tag && p_ - from > 2 && t_[p_ - 1].text == ";" && t_[p_ - 2].text == "}" && t_[from + 2].text == "{";
    (isTypedef || onlyType ? prog.types : prog.rawFuncs).push_back(std::move(raw));
}

// `try { } catch (const E& e) { }`: the blocks are read as any other.
StmtP Parser::cppTry() {
    auto g = mkS(SK::Group, cur().loc);
    auto line = [&](const std::string& text) {
        auto d = mkS(SK::Directive, cur().loc);
        d->name = text;
        g->stmts.push_back(std::move(d));
    };
    line("try");
    p_++;
    g->stmts.push_back(parseBlock());
    while (isId("catch")) {
        const size_t from = p_++;
        skipBalanced();
        line(sourceOf(from, p_));
        g->stmts.push_back(parseBlock());
    }
    return g;
}

// `(a, b)` or `{a, b}` after a type: read as expressions, so the checks see what they use.
ExprP Parser::cppArgs(ExprP e) {
    const bool brace = isP("{");
    e->member = brace ? "{" : "(";
    p_++;
    const char* close = brace ? "}" : ")";
    while (!isP(close)) {
        e->kids.push_back(isP("{") ? parseInitList() : parseAssign());
        if (!acceptP(",")) break;
    }
    expectP(close);
    return e;
}

// The forms that start an expression only in C++. Null: not one of them.
ExprP Parser::cppPrimary() {
    const Loc loc = cur().loc;
    if (isP("[")) {  // a lambda, whole
        const size_t from = p_;
        skipBalanced();
        if (isP("(")) skipBalanced();
        while (!isP("{")) {
            if (cur().k == T::Eof || isP(";")) fail("expected the body of the lambda");
            p_++;
        }
        skipBalanced();
        auto e = mk(EK::Raw, loc, sourceOf(from, p_));
        e->names = namesIn(from, p_);
        return e;
    }
    if (cur().k != T::Ident) return nullptr;
    if (cur().text == "new") {
        const size_t from = p_++;
        if (isP("(")) skipBalanced();  // placement
        const size_t type = p_;
        while (cur().k == T::Ident || isP("*")) {
            p_++;
            if (cur().nl) break;
        }
        if (p_ == type) fail("expected a type after 'new'");
        const std::string name = sourceOf(type, p_);
        while (isP("[") && !cur().nl) skipBalanced();
        const bool array = t_[p_ - 1].text == "]";
        auto e = mk(EK::Raw, loc, sourceOf(from, p_));
        e->ctype = typeFromC(name + "*");
        if (!array && (isP("(") || isP("{")) && !cur().nl) return cppArgs(std::move(e));
        return e;
    }
    if (cur().text == "delete" || cur().text == "throw") {
        std::string op = cur().text + " ";
        p_++;
        if (op == "delete " && isP("[") && at(1).text == "]") {
            p_ += 2;
            op = "delete[] ";
        }
        if (op == "throw " && (isP(";") || isP("}") || cur().nl)) return mk(EK::Raw, loc, "throw");
        auto e = mk(EK::Unary, loc, op);
        e->kids.push_back(parseUnary());
        return e;
    }
    if (at(1).text == "{" && !at(1).nl && !kKeywords.contains(cur().text)) {  // `Name{...}` builds a value
        auto e = mk(EK::Raw, loc, cur().text);
        p_++;
        return cppArgs(std::move(e));
    }
    return nullptr;
}

}  // namespace hn
