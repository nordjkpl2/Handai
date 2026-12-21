// Statements.
#include "parser_impl.hpp"

namespace hn {

StmtP Parser::parseBlock() {
    auto b = mkS(SK::Block, cur().loc);
    expectP("{");
    blockDepth_++;
    const size_t hides = hidden_.size();
    while (!isP("}")) {
        if (cur().k == T::Eof) fail("missing '}'");
        b->stmts.push_back(parseStmt());
    }
    hidden_.resize(hides);
    blockDepth_--;
    p_++;
    return b;
}

// `defer stmt` (C2y, also spelled `_Defer`). Where C has a meaning for the words, it keeps it: `defer(x)` is a
// call, `defer = 1` an assignment, and a program with its own `defer` type or macro is left alone.
bool Parser::atDefer() const {
    if (!isId("defer") && !isId("_Defer")) return false;
    if (macros_.contains(cur().text) || isKnownTypedef(cur().text)) return false;
    return at(1).text == "{" || (at(1).k == T::Ident && !at(1).nl);
}

std::string Parser::takeLabel() {
    std::string l;
    l.swap(loopLabel_);
    return l;
}

bool Parser::inParens(const char* punct) const {
    int depth = 0;
    for (size_t k = 0; at(k).k != T::Eof; k++) {
        const std::string& x = at(k).text;
        if (x == "(" || x == "[" || x == "{") depth++;
        else if (x == ")" || x == "]" || x == "}") { if (!depth--) return false; }
        else if (!depth && x == punct) return true;
    }
    return false;
}

// `if (init; value)`, `if (T x = value)`, the same for switch. Fills s->e and returns the init (or null).
StmtP Parser::condInit(StmtP& s) {
    StmtP init;
    if (inParens(";")) {
        if (startsDecl()) {
            init = parseDecl(true, nullptr);
        } else {
            init = exprStmts(cur().loc);
            expectP(";");
        }
    } else if (startsDecl() && at(1).text != "(" && at(1).text != "{" && inParens("=")) {
        condDecl_ = true;
        init = parseDecl(false, nullptr);
        condDecl_ = false;
        if (init->k != SK::Decl) fail("a condition declares one variable");
        s->e = mk(EK::Ident, init->loc, init->name);
        return init;
    }
    s->e = parseExpr();
    return init;
}

// The init lives in a block around the statement: `{ init; if (...) ... }`.
StmtP Parser::withInit(StmtP init, StmtP s) {
    if (!init) return s;
    auto b = mkS(SK::Block, s->loc);
    b->stmts.push_back(std::move(init));
    b->stmts.push_back(std::move(s));
    return b;
}

// What hn cannot read goes to the C or C++ compiler as written.
StmtP Parser::parseStmt() {
    // `check(short, 8, v, +)`: a macro call that only means something expanded goes to the C compiler as written
    const bool macroCall = cur().k == T::Ident && at(1).text == "(" && defs_.contains(cur().text);
    if (!cpp_ && !copyUnread_ && !macroCall) return parseStmtC();
    if (cpp_ && isId("try") && at(1).text == "{") return cppTry();
    if (cpp_ && isId("using")) return cppRaw(false);
    // `auto [a, b] = ...`: C would read `auto[..]`, an element of `auto`
    size_t k = isId("const") || isId("static") || isId("constexpr") ? 1 : 0;
    if (cpp_ && at(k).text == "auto") {
        k++;
        if (at(k).text == "&" || at(k).text == "&&") k++;
        if (at(k).text == "[") return cppRaw(false);
    }
    const size_t start = p_;
    const int depth = blockDepth_;
    const size_t hides = hidden_.size();
    try {
        return parseStmtC();
    } catch (const CompileError& e) {
        p_ = start;
        blockDepth_ = depth;
        hidden_.resize(hides);
        pending_.clear();
        loopLabel_.clear();
        return cpp_ || macroCall ? cppRaw(false) : cRaw(false, e);
    }
}

StmtP Parser::parseStmtC() {
    maybeUnused_ = false;
    std::string lead = skipAttrs();  // `[[likely]]` etc.: kept for the C compiler
    StmtP s = parseStmtC0();
    if (s) s->lead = std::move(lead);
    return s;
}

StmtP Parser::parseStmtC0() {
    sawAuto_ = sawConstexpr_ = false;
    Loc loc = cur().loc;
    if (isP("{")) return parseBlock();
    if (isP(";")) { p_++; return mkS(SK::Block, loc); }
    if (cur().k == T::Directive) return directiveStmt();
    while (isId("__extension__")) p_++;
    if (atAsm()) return asmStmt();
    if (atDefer()) {
        p_++;
        auto s = mkS(SK::Defer, loc);
        s->body = parseBody();
        return s;
    }
    if (isId("parfor") && at(1).k == T::Punct && at(1).text == "(") {  // contextual: `parfor` as a name stays a name
        StmtP s = parseFor();
        if (s->k != SK::For) fail("parfor takes one loop variable: for (T i = a; i < n; i++)");
        s->parallel = true;
        return s;
    }
    // `arena a(size)`: contextual like `parfor`. Read as `hn_arena a = make(size); defer free(&a)`.
    if (isId("arena") && at(1).k == T::Ident && at(2).text == "(" && !macros_.contains("arena") &&
        !isKnownTypedef("arena") && !isTagName("arena")) {
        p_++;
        auto g = mkS(SK::Group, loc);
        auto d = mkS(SK::Decl, loc);
        d->name = expectIdent("the arena's name");
        d->type = Type(TK::Other, "hn_arena");
        d->type.spelled = true;
        expectP("(");
        d->e = mk(EK::Arena, loc, "make");
        d->e->kids.push_back(parseExpr());
        expectP(")");
        endStmt();
        auto f = mkS(SK::Defer, loc);
        f->body = mkS(SK::Expr, loc);
        f->body->e = mk(EK::Arena, loc, "free");
        f->body->e->kids.push_back(mk(EK::Ident, loc, d->name));
        g->stmts.push_back(std::move(d));
        g->stmts.push_back(std::move(f));
        return g;
    }
    if (macroBlockAhead()) return macroBlock();
    if (cur().k == T::Ident) {
        const std::string w = cur().text;
        if (w == "goto") {
            p_++;
            auto s = mkS(SK::Goto, loc);
            if (acceptP("*")) s->e = parseExpr();  // GNU computed goto
            else s->name = expectIdent("a label");
            endStmt();
            return s;
        }
        if (at(1).k == T::Punct && at(1).text == ":" && !kKeywords.contains(w)) {
            p_ += 2;
            auto s = mkS(SK::Label, loc);
            s->name = w;
            if (isId("for") || isId("while") || isId("do") || isId("switch")) loopLabel_ = w;
            return s;
        }
        if (w == "_Static_assert" || w == "static_assert") return staticAssert();
        if (w == "return") {
            p_++;
            auto s = mkS(SK::Return, loc);
            if (!atStmtEnd())
                s->e = parseExpr();
            endStmt();
            return s;
        }
        if (w == "break" || w == "continue") {
            p_++;
            auto s = mkS(w == "break" ? SK::Break : SK::Continue, loc);
            if (cur().k == T::Ident && !cur().nl && !kKeywords.contains(cur().text)) s->name = t_[p_++].text;  // C2y
            endStmt();
            return s;
        }
        if (w == "if") {
            p_++;
            auto s = mkS(SK::If, loc);
            StmtP init;
            if (acceptP("(")) {
                init = condInit(s);
                expectP(")");
            } else s->e = parseExpr();  // `if !buf return -2`: no parens when the condition does not start with `(`
            s->body = parseBody();
            if (isId("else")) {
                p_++;
                s->els = isId("if") ? parseStmt() : parseBody();
            }
            return withInit(std::move(init), std::move(s));
        }
        if (w == "while") {
            p_++;
            auto s = mkS(SK::While, loc);
            s->label = takeLabel();
            bool par = acceptP("(");
            s->e = parseExpr();
            if (par) expectP(")");
            s->body = parseBody();
            return s;
        }
        if (w == "for") return parseFor();
        if (w == "do") {
            p_++;
            auto s = mkS(SK::DoWhile, loc);
            s->label = takeLabel();
            s->body = parseBody();
            if (!isId("while")) fail("expected 'while' after the do body");
            p_++;
            expectP("(");
            s->e = parseExpr();
            expectP(")");
            endStmt();
            return s;
        }
        if (w == "switch") {
            p_++;
            auto s = mkS(SK::Switch, loc);
            s->label = takeLabel();
            StmtP init;
            if (acceptP("(")) {
                init = condInit(s);
                expectP(")");
            } else s->e = parseExpr();  // `switch x {`, as `if`
            if (!isP("{")) fail("expected '{' after the switch value");
            s->body = parseBlock();
            return withInit(std::move(init), std::move(s));
        }
        if (w == "case") {
            p_++;
            auto s = mkS(SK::Case, loc);
            s->e = parseTernary();
            if (acceptP("...")) s->step = parseTernary();  // GNU `case a ... b:`
            expectP(":");
            return s;
        }
        if (w == "default") {
            p_++;
            expectP(":");
            return mkS(SK::Default, loc);
        }
        if (w == "typedef") return parseTypedef();
        if (w == "const" && at(1).text == "static" && !at(1).nl) {  // `const static int x`: `static const int x`
            p_ += 2;
            std::vector<std::string> ws = typeWords();
            ws.insert(ws.begin(), "const");
            // shortcut: a struct body in these words stays pending for the next declaration; fine for scalars/arrays
            return parseDecl(false, &ws, true);
        }
        if (w == "static") {
            p_++;
            return parseDecl(false, nullptr, true);
        }
        if (w == "extern") {
            p_++;
            return parseDecl(false, nullptr, false, true);
        }
        if (startsDecl()) return parseDecl(false, nullptr);
    }
    StmtP s = exprStmts(loc);
    endStmt();
    return s;
}

// `a = 1, b = 2` as a statement: separate statements, so each one may declare its variable.

StmtP Parser::exprStmts(Loc loc) {
    auto g = mkS(SK::Group, loc);
    do {
        auto s = mkS(SK::Expr, cur().loc);
        s->e = parseAssign();
        g->stmts.push_back(std::move(s));
    } while (acceptP(","));
    if (g->stmts.size() == 1) return std::move(g->stmts[0]);
    return g;
}

bool Parser::rangeAhead() const {  // a ':' before any ';', not belonging to a '?'
    int depth = 0, asks = 0;
    for (size_t k = 0; at(k).k != T::Eof; k++) {
        const std::string& x = at(k).text;
        if (x == "(" || x == "[" || x == "{") depth++;
        else if (x == ")" || x == "]" || x == "}") { if (!depth--) return false; }
        else if (depth) continue;
        else if (x == ";") return false;
        else if (x == "?") asks++;
        else if (x == ":" && !asks--) return true;
    }
    return false;
}

// `for (x : xs)` is a reference to each element; `for (int x : xs)` / `for (auto x : xs)` a copy, as in C++.

StmtP Parser::rangeFor(StmtP s, bool par) {
    s->k = SK::RangeFor;
    sawAuto_ = false;
    std::vector<std::string> words;
    if (!(cur().k == T::Ident && at(1).text == ":")) words = typeWords();
    const int ptr = pointers();
    const bool amp = acceptP("&") || acceptP("&&");
    Loc nl = cur().loc;
    auto d = mkS(SK::Decl, nl);
    d->name = expectIdent("the loop variable");
    expectP(":");
    d->isConst = std::find(words.begin(), words.end(), "const") != words.end();
    const bool onlyQuals = std::all_of(words.begin(), words.end(), [](const std::string& w) { return kQualWords.contains(w); });
    s->byRef = amp || (!sawAuto_ && onlyQuals && !ptr);
    if (!onlyQuals) d->type = baseType(words, ptr);
    s->e = parseExpr();
    if (acceptP("..") || (s->upTo = acceptP("..="))) {  // `for (i : a..b)`: integers a up to b
        s->step = parseExpr();
        s->byRef = false;
    }
    if (par) expectP(")");
    s->init = std::move(d);
    s->body = parseBody();
    sawAuto_ = false;
    return s;
}

StmtP Parser::parseFor() {
    Loc loc = cur().loc;
    p_++;
    auto s = mkS(SK::For, loc);
    s->label = takeLabel();
    const bool par = acceptP("(");  // `for i = 0; i < n; i++ {` and `for x : xs {`, as `if`
    if (rangeAhead()) return rangeFor(std::move(s), par);
    if (isP(";")) {
        p_++;
    } else if (startsDecl()) {
        s->init = parseDecl(true, nullptr);
    } else {
        s->init = exprStmts(cur().loc);
        expectP(";");
    }
    if (!isP(";")) s->e = parseExpr();
    expectP(";");
    if (!isP(")") && (par || !isP("{"))) s->step = parseExpr();
    if (par) expectP(")");
    s->body = parseBody();
    // multiple decls can't share a for-init: hoist to `{ a; b; for (; ...) }`
    if (s->init && s->init->k == SK::Group) {
        auto b = mkS(SK::Block, loc);
        b->stmts.push_back(std::move(s->init));
        b->stmts.push_back(std::move(s));
        return b;
    }
    return s;
}

StmtP Parser::mkS(SK k, Loc loc) {
    auto s = std::make_unique<Stmt>();
    s->k = k;
    s->loc = loc;
    return s;
}

// always a block, so a lone `x = 5` doesn't declare in the outer scope

StmtP Parser::asBlock(StmtP s) {
    if (s->k == SK::Block) return s;
    auto b = mkS(SK::Block, s->loc);
    b->stmts.push_back(std::move(s));
    return b;
}

// `if (0) label: stmt`: the label is a statement of its own here, so the one after it joins it in the body
// (else only the label would be the body and `stmt` would always run).
StmtP Parser::parseBody() {
    if (cur().k == T::Directive) {  // braces around it would hold half of an #if
        const std::string d = directiveWord(cur().text);
        if (d.starts_with("if") || d.starts_with("el") || d == "endif") fail("the body of a statement starts at a #" + d);
    }
    StmtP s = parseStmt();
    if (s->k != SK::Label || isP("}") || cur().k == T::Eof) return asBlock(std::move(s));
    auto b = mkS(SK::Block, s->loc);
    b->stmts.push_back(std::move(s));
    while (b->stmts.back()->k == SK::Label && !isP("}") && cur().k != T::Eof) b->stmts.push_back(parseStmt());
    return b;
}

bool Parser::startsDecl() const {
    if (cur().k != T::Ident) return false;
    return typeStartAt(0) || atAttribute() || unknownTypeAhead();
}

}  // namespace hn
