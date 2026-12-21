// The public entry points of the parser stage.
#include "parser_impl.hpp"

namespace hn {

Program parse(const std::vector<Token>& tokens, const std::string& dir, ParseSession& session) {
    Parser p(tokens);
    p.dir_ = dir.empty() ? "." : dir;
    p.seenHeaders_ = &session.headers;
    p.anonCounter_ = &session.anon;
    p.macros_ = session.macros;
    p.guardBase_ = session.guards;
    p.module_ = session.module;
    p.headerTypes_ = session.headerTypes;
    p.cpp_ = session.cpp;
    p.copyUnread_ = session.copyUnread;
    p.text_ = session.text;
    Program prog = p.program();
    prog.warnings = std::move(p.warnings_);
    for (auto& m : p.macros_) prog.headerMacros.insert(m);
    session.macros = p.macros_;
    session.guards += (int)prog.directives.size();
    return prog;
}

Program parse(const std::vector<Token>& tokens, const std::string& dir) {
    resetTypeNames();
    ParseSession session;
    return parse(tokens, dir, session);
}

void declareTags(const std::vector<Token>& tokens) {
    int depth = 0;
    for (size_t i = 0; i + 2 < tokens.size(); i++) {
        const std::string& w = tokens[i].text;
        if (tokens[i].k == T::Punct) depth += w == "{" ? 1 : w == "}" ? -1 : 0;
        if (depth || tokens[i].k != T::Ident || (w != "struct" && w != "union" && w != "enum")) continue;
        if (tokens[i + 1].k != T::Ident || tokens[i + 2].text != "{") continue;
        const std::string& tag = tokens[i + 1].text;
        const bool data = w == "enum" && enumHasData(tokens, i + 2);
        declareType(tag, w == "enum" && !data ? TK::Int : TK::Other, (data ? "struct" : w) + " " + tag, true);
    }
}

void Parser::expectP(const char* s) {
    if (!acceptP(s)) fail(std::string("expected '") + s + "'");
}

std::string Parser::expectIdent(const char* what) {
    if (cur().k != T::Ident || kKeywords.contains(cur().text)) fail(std::string("expected ") + what);
    return t_[p_++].text;
}

// A statement ends at `;`, newline, `}` or EOF. A keyword also ends one (`if (x) return 1 else return 2`);
// valid C never has that without `;`, so C keeps its meaning.

bool Parser::atStmtEnd() const {
    static const std::set<std::string> kStarts = {"return", "else", "break", "continue", "goto", "if",
                                                  "for", "while", "do", "switch", "case", "default"};
    return isP(";") || cur().nl || isP("}") || cur().k == T::Eof || (cur().k == T::Ident && kStarts.contains(cur().text));
}

void Parser::endStmt() {
    if (acceptP(";")) return;
    if (atStmtEnd()) return;
    fail("expected ';' or end of line");
}

}  // namespace hn
