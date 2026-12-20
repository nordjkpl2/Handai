// Preprocessor lines, local headers, attributes, and macro shapes kept for the C compiler.
#include "parser_impl.hpp"

#include <cctype>
#include <sstream>
#include "../common/files.hpp"

namespace hn {

// File-level macros that are #undef'ined or redefined (outside any #if).

std::set<std::string> Parser::changingMacros() const {
    std::map<std::string, std::string> defined;
    std::set<std::string> undone, changing;
    int braces = 0, ifs = 0;
    for (const Token& x : t_) {
        if (x.k == T::Punct) braces += x.text == "{" ? 1 : x.text == "}" ? -1 : 0;
        if (x.k != T::Directive) continue;
        const std::string d = directiveWord(x.text);
        if (d == "if" || d == "ifdef" || d == "ifndef") ifs++;
        else if (d == "endif") ifs--;
        if (ifs || braces || (d != "define" && d != "undef")) continue;
        const std::string name = macroName(x.text);
        if (d == "undef") {
            if (defined.contains(name)) changing.insert(name);
            undone.insert(name);
        } else {
            auto it = defined.find(name);
            if (it != defined.end() && (it->second != x.text || undone.contains(name))) changing.insert(name);
            defined[name] = x.text;
        }
    }
    return changing;
}

std::string Parser::skipAttrs() {  // C23/C++ `[[...]]`: returns the text as written
    std::string text;
    while (isP("[") && at(1).k == T::Punct && at(1).text == "[") {
        int depth = 0;
        do {
            if (cur().k == T::Eof) fail("missing ']]'");
            if (isP("[")) depth++;
            else if (isP("]")) depth--;
            else if (isId("maybe_unused")) maybeUnused_ = true;
            text += cur().text + (cur().k == T::Ident && at(1).k == T::Ident ? " " : "");
            p_++;
        } while (depth > 0);
        text += " ";
    }
    return text;
}

// Offset just past the `(...)` that starts at offset k, or 0.

size_t Parser::pastGroup(size_t k) const {
    if (at(k).text != "(") return 0;
    int depth = 0;
    do {
        if (at(k).k == T::Eof) return 0;
        if (at(k).text == "(") depth++;
        else if (at(k).text == ")") depth--;
        k++;
    } while (depth > 0);
    return k;
}

// `FOREACH(x, list) {`: a call cannot be followed by a block, so this is a macro that heads one.

bool Parser::macroBlockAhead() const {
    if (cur().k != T::Ident || kKeywords.contains(cur().text) || kTypeWords.contains(cur().text)) return false;
    const size_t k = pastGroup(1);
    return k && at(k).text == "{" && (!at(k).nl || macros_.contains(cur().text));
}

// Names a macro invocation mentions: it may declare them.

std::vector<std::string> Parser::mentioned(size_t from, size_t to) const {
    std::vector<std::string> out;
    for (size_t i = from; i < to; i++) {
        const Token& x = t_[i];
        if (x.k != T::Ident || kKeywords.contains(x.text) || kTypeWords.contains(x.text)) continue;
        if (i > from && (t_[i - 1].text == "." || t_[i - 1].text == "->")) continue;
        if (i + 1 < t_.size() && t_[i + 1].text == "(") continue;
        out.push_back(x.text);
    }
    return out;
}

StmtP Parser::rawFunction(Program& prog) {
    auto s = mkS(SK::Directive, cur().loc);
    for (auto& n : mentioned(p_ + 2, p_ + pastGroup(1) - 1)) prog.headerMacros.insert(n);
    int depth = 0;
    bool body = false;
    while (!body || depth > 0) {
        if (cur().k == T::Eof) fail("missing '}'");
        if (isP("{")) { depth++; body = true; }
        else if (isP("}")) depth--;
        if (!s->name.empty()) s->name += cur().nl || cur().k == T::Directive ? "\n" : " ";
        s->name += cur().text;
        if (cur().k == T::Directive) s->name += "\n";
        p_++;
    }
    return s;
}

StmtP Parser::macroBlock() {
    auto s = mkS(SK::MacroBlock, cur().loc);
    s->args = mentioned(p_ + 2, p_ + pastGroup(1) - 1);
    s->name = rawGroup();
    s->body = parseBlock();
    return s;
}

void Parser::noteMacro(const std::string& text) {
    size_t i = text.find("define") + 6;
    while (i < text.size() && std::isspace((unsigned char)text[i])) i++;
    size_t e = i;
    while (e < text.size() && (std::isalnum((unsigned char)text[e]) || text[e] == '_')) e++;
    const std::string name = text.substr(i, e - i);
    macros_.insert(name);
    if (e < text.size() && text[e] == '(') return;
    std::istringstream body(text.substr(e));  // only qualifiers (or nothing): not part of a type
    std::string w;
    while (body >> w)
        if (!kQualWords.contains(w) && w != "static" && w != "extern" && !w.starts_with("__declspec(") &&
            !w.starts_with("__attribute__(("))
            return;
    declareQualMacro(name);
}

// `#include "x.h"`: learn its types, functions and macros. Whatever we cannot parse stays opaque, as for
// system headers, and the C compiler remains the judge.

void Parser::includeLocal(const std::string& text, Program& prog) {
    const size_t a = text.find('"'), b = a == std::string::npos ? a : text.find('"', a + 1);
    if (b == std::string::npos || dir_.empty() || !seenHeaders_) return;
    const std::string path = dir_ + "/" + text.substr(a + 1, b - a - 1);
    if (!seenHeaders_->insert(path).second) return;
    std::string source;
    if (!readFile(path, source)) return;
    try {
        const std::vector<Token> tokens = lex(source);
        Parser h(tokens);
        h.dir_ = path.substr(0, path.find_last_of("/\\"));
        h.seenHeaders_ = seenHeaders_;
        h.anonCounter_ = anonCounter_;
        h.macros_ = macros_;
        h.defs_ = defs_;
        Program p = h.program();
        macros_ = h.macros_;
        defs_ = h.defs_;
        for (auto& s : p.headerItems) prog.headerItems.push_back(std::move(s));
        for (auto& s : p.types) prog.headerItems.push_back(std::move(s));
        for (auto& s : p.globals) prog.headerItems.push_back(std::move(s));
        for (auto& m : p.headerMacros) prog.headerMacros.insert(m);
        for (auto& d : p.directives)
            if (directiveWord(d.text) == "define") {
                h.macros_.clear();
                h.noteMacro(d.text);
                prog.headerMacros.insert(h.macros_.begin(), h.macros_.end());
            }
        for (auto& fn : p.funcs) {
            fn.fromHeader = true;
            prog.funcs.push_back(std::move(fn));
        }
    } catch (const CompileError&) {
    }
}

// A line (or struct member) that is only a macro: `NAME` or `NAME(...)`.

bool Parser::macroLine() const {
    if (cur().k != T::Ident || !macros_.contains(cur().text)) return false;
    size_t k = 1;
    if (at(k).text == "(") {
        int depth = 0;
        do {
            if (at(k).k == T::Eof) return false;
            if (at(k).text == "(") depth++;
            else if (at(k).text == ")") depth--;
            k++;
        } while (depth > 0);
    }
    return at(k).k == T::Eof || at(k).nl || (at(k).k == T::Punct && (at(k).text == ";" || at(k).text == "}"));
}

// The tokens from here on as written, kept for the C compiler.

std::string Parser::rawGroup() {
    std::string out = t_[p_++].text;
    while (cur().k == T::Ident && at(0).text != "(" && (kQualWords.contains(cur().text) || cur().text == "goto"))
        out += " " + t_[p_++].text;
    if (!isP("(") || cur().nl) return out;
    int depth = 0;
    do {
        if (cur().k == T::Eof) fail("missing ')'");
        if (isP("(")) depth++;
        else if (isP(")")) depth--;
        out += " " + t_[p_++].text;
    } while (depth > 0);
    return out;
}

// `int x __attribute__((unused));`, `void f(void) __asm__("sym");`

std::string Parser::trailingAttrs() {
    std::string out;
    while (atAttribute() || ((isId("__asm__") || isId("__asm") || isId("asm")) && at(1).text == "(")) out += " " + rawGroup();
    return out;
}

StmtP Parser::rawMacro() {
    auto s = mkS(SK::Directive, cur().loc);
    s->name = rawGroup();
    if (acceptP(";")) s->name += ";";
    return s;
}

bool Parser::atAsm() const {
    if (cur().k != T::Ident || (cur().text != "asm" && cur().text != "__asm__" && cur().text != "__asm")) return false;
    const std::string& n = at(1).text;
    return n == "(" || n == "volatile" || n == "__volatile__" || n == "goto";
}

StmtP Parser::asmStmt() {
    auto s = mkS(SK::Directive, cur().loc);
    s->name = rawGroup() + ";";
    acceptP(";");
    return s;
}

StmtP Parser::directiveStmt() {
    auto s = mkS(SK::Directive, cur().loc);
    s->name = cur().text;
    p_++;
    return s;
}

StmtP Parser::staticAssert() {
    auto s = mkS(SK::StaticAssert, cur().loc);
    p_++;
    expectP("(");
    s->e = parseAssign();
    if (acceptP(",")) {
        if (cur().k != T::Str) fail("expected a message string");
        s->name = cur().text;
        p_++;
    }
    expectP(")");
    endStmt();
    return s;
}

// `__attribute__((x))`, `_Alignas(64)`: the tokens from here to the matching ')' as one string.

std::string Parser::attribute() {
    std::string out = t_[p_++].text;
    int depth = 0;
    do {
        if (cur().k == T::Eof) fail("missing ')'");
        if (isP("(")) depth++;
        else if (isP(")")) depth--;
        if (out.back() != '(' && !isP(")") && !isP("(") && !isP(",")) out += " ";
        out += cur().text;
        p_++;
    } while (depth > 0);
    return out;
}

}  // namespace hn
