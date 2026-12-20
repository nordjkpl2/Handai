#include "lexer.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>

#include "../common/directive.hpp"

namespace hn {

namespace {
bool identStart(char c) { return std::isalpha((unsigned char)c) || c == '_'; }
bool identChar(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

const char* const kPunct3[] = {"<<=", ">>=", "...", "<=>", "->*", "..=", nullptr};
const char* const kPunct2[] = {"->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||",
                               "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "=>", "..", nullptr};
const struct { const char* from; const char* to; } kDigraphs[] = {
    {"<:", "["}, {":>", "]"}, {"<%", "{"}, {"%>", "}"}, {nullptr, nullptr}};

bool isIfZero(const std::string& d) {
    if (directiveWord(d, 0) != "if") return false;
    size_t k = d.find("if") + 2;
    while (k < d.size() && std::isspace((unsigned char)d[k])) k++;
    if (k >= d.size() || d[k] != '0') return false;
    k++;
    while (k < d.size() && std::isspace((unsigned char)d[k])) k++;
    return k == d.size() || d.compare(k, 2, "//") == 0 || d.compare(k, 2, "/*") == 0;
}

// `own`: such names the program defines itself, so their calls stay ordinary C calls.
// `rescan`: such a definition came after a call already read as text.
std::vector<Token> scan(const std::string& s, const BareNames& bare, const std::set<std::string>& soft,
                        std::set<std::string>& own, bool& rescan) {
    std::vector<Token> out;
    std::set<std::string> textNames = soft;  // names that take unquoted text: `soft`, and those of a `using` above
    std::set<std::string> imported;          // those of a `using`: bad text is an error
    std::set<std::string> readAsText;  // names that had at least one unquoted call
    const size_t n = s.size();
    size_t i = 0, lineStart = 0;
    int line = 1;
    bool newline = true;  // a newline was seen since the last token
    bool bol = true;      // no token yet on this line
    std::string brackets; // open ( [ { : newlines only matter when empty or top is '{'

    auto at = [&](size_t k) { return k < n ? s[k] : '\0'; };
    auto col = [&](size_t start) { return int(start - lineStart) + 1; };
    auto nlSignificant = [&] { return brackets.empty() || brackets.back() == '{'; };
    auto push = [&](T k, std::string text, size_t start) -> Token& {
        Token t;
        t.k = k;
        t.text = std::move(text);
        t.loc = {line, col(start)};
        t.at = start;
        t.end = start + t.text.size();
        t.nl = newline && nlSignificant();
        out.push_back(std::move(t));
        newline = false;
        bol = false;
        return out.back();
    };
    auto fail = [&](size_t start, const std::string& m) { throw CompileError{{line, col(start)}, m}; };
    auto newLine = [&](size_t next) { line++; lineStart = next; newline = true; bol = true; };

    // `print(hello {name}\n)` is read as `print("hello {}\n", name)`: same code, no runtime cost.
    // Called with `i` right after the name; leaves everything alone if this is not unquoted text.
    auto bareText = [&](const std::string& name) {
        size_t open = i;
        while (at(open) == ' ' || at(open) == '\t') open++;
        if (at(open) != '(') return;
        size_t k = open + 1;
        while (k < n && std::isspace((unsigned char)s[k])) k++;
        if (at(k) == '"' || at(k) == ')' || (at(k) == '/' && (at(k + 1) == '/' || at(k + 1) == '*'))) return;

        push(T::Punct, "(", open);
        const size_t textStart = open + 1;
        std::string fmt = "\"";
        std::vector<std::pair<size_t, std::string>> holes;  // position and source of each `{expr}`
        int depth = 0;
        size_t j = textStart;
        for (;; j++) {
            char c = at(j);
            if (j >= n || c == '\n' || c == '\r') fail(open, "unquoted " + name + " text needs its ')' on the same line");
            if (c == '\\' && j + 1 < n && s[j + 1] != '\n' && s[j + 1] != '\r') {
                char d = s[++j];
                if (d == '(' || d == ')') fmt += d;
                else if (d == '{' || d == '}') fmt += std::string(2, d);
                else { fmt += c; fmt += d; }
            } else if (c == '(') {
                depth++;
                fmt += c;
            } else if (c == ')') {
                if (depth-- == 0) break;
                fmt += c;
            } else if (c == '{' && at(j + 1) != '{') {
                size_t e = j + 1;
                for (int braces = 0; e < n && s[e] != '\n'; e++) {
                    if (s[e] == '{') braces++;
                    else if (s[e] == '}' && braces-- == 0) break;
                }
                if (at(e) != '}') fail(j, "missing '}' in " + name + " text (write \\{ for a brace)");
                std::string src = s.substr(j + 1, e - j - 1);
                if (src.find_first_not_of(" \t") == std::string::npos)
                    fail(j, "unquoted text needs a name inside the braces: {x} (write \\{\\} for braces)");
                holes.push_back({j + 1, src});
                fmt += "{}";
                j = e;
            } else if (c == '{' || c == '}') {
                fmt += std::string(2, c);
                if (at(j + 1) == c) j++;
            } else if (c == '"') {
                fmt += "\\\"";
            } else {
                fmt += c;
            }
        }
        push(T::Str, fmt + "\"", textStart);
        for (auto& h : holes) {
            push(T::Punct, ",", h.first);
            std::vector<Token> inner = scan(h.second, bare, soft, own, rescan);
            inner.pop_back();  // Eof
            for (auto& t : inner) {
                t.loc = {line, col(h.first) + t.loc.col - 1};
                t.nl = false;
                out.push_back(std::move(t));
            }
        }
        push(T::Punct, ")", j);
        i = j + 1;
        readAsText.insert(name);
    };

    while (i < n) {
        char c = s[i];
        if (c == '\n') { i++; newLine(i); continue; }
        if (std::isspace((unsigned char)c)) { i++; continue; }
        if (c == '/' && at(i + 1) == '/') { while (i < n && s[i] != '\n') i++; continue; }
        if (c == '/' && at(i + 1) == '*') {
            size_t st = i;
            i += 2;
            while (i < n && !(s[i] == '*' && at(i + 1) == '/')) {
                if (s[i] == '\n') newLine(i + 1);
                i++;
            }
            if (i >= n) fail(st, "unterminated comment");
            i += 2;
            continue;
        }
        if (c == '#' && bol) {  // preprocessor line, passed through to the C output
            size_t st = i;
            std::string txt;
            while (i < n && s[i] != '\n') {
                if (s[i] == '\\' && (at(i + 1) == '\n' || (at(i + 1) == '\r' && at(i + 2) == '\n'))) { txt += "\\\n"; i += at(i + 1) == '\r' ? 3 : 2; line++; lineStart = i; continue; }
                txt += s[i++];
            }
            while (!txt.empty() && std::isspace((unsigned char)txt.back())) txt.pop_back();
            push(T::Directive, txt, st);
            if (directiveWord(txt, 0) == "define") {  // `#define print(x) ..`: the program's own
                const std::string name = macroName(txt);
                if (soft.contains(name) && own.insert(name).second && readAsText.contains(name)) rescan = true;
            }
            if (isIfZero(txt)) {  // the dead branch need not even be C: jump to its #else/#elif/#endif
                int depth = 0;
                while (i < n) {
                    i++;  // the newline
                    newLine(i);
                    size_t k = i;
                    while (at(k) == ' ' || at(k) == '\t') k++;
                    if (at(k) == '#') {
                        const std::string d = directiveWord(s, k);
                        if (d == "if" || d == "ifdef" || d == "ifndef") depth++;
                        else if (d == "endif" && depth) depth--;
                        else if (!depth && (d == "endif" || d == "else" || d.starts_with("elif"))) break;
                    }
                    while (i < n && s[i] != '\n') i++;
                }
            }
            continue;
        }
        {  // C++ raw strings: R"x(..)x", also LR, uR, UR, u8R
            const size_t len = (c == 'u' && at(i + 1) == '8') ? 2 : (c == 'L' || c == 'u' || c == 'U') ? 1 : 0;
            if (at(i + len) == 'R' && at(i + len + 1) == '"') {
                const size_t st = i, open = s.find('(', i + len + 2);
                if (open != std::string::npos && open - (i + len + 2) <= 16) {
                    const std::string close = ")" + s.substr(i + len + 2, open - (i + len + 2)) + "\"";
                    const size_t e = s.find(close, open + 1);
                    if (e == std::string::npos) fail(st, "unterminated literal");
                    push(T::Str, s.substr(st, e + close.size() - st), st);
                    for (; i < e + close.size(); i++)
                        if (s[i] == '\n') { line++; lineStart = i + 1; }
                    continue;
                }
            }
        }
        {  // L"..", u"..", U"..", u8"..", L'x'
            size_t len = (c == 'u' && at(i + 1) == '8') ? 2 : (c == 'L' || c == 'u' || c == 'U') ? 1 : 0;
            if (len && (at(i + len) == '"' || at(i + len) == '\'')) {
                size_t st = i;
                const char q = at(i + len);
                for (i += len + 1; i < n && s[i] != q; i++) {
                    if (s[i] == '\n') fail(st, "unterminated literal");
                    if (s[i] == '\\') i++;
                }
                if (i >= n) fail(st, "unterminated literal");
                i++;
                push(q == '"' ? T::Str : T::Char, s.substr(st, i - st), st);
                continue;
            }
        }
        if (identStart(c)) {
            size_t st = i;
            while (i < n && identChar(s[i])) i++;
            std::string id = s.substr(st, i - st);
            if (id == "using" && bol) {
                size_t j = i;
                while (j < n && (s[j] == ' ' || s[j] == '\t')) j++;
                if (at(j) == '<' || at(j) == '"') {
                    Token& t = push(T::Using, id, st);
                    i = j;
                    while (true) {
                        size_t k = i;
                        while (k < n && (s[k] == ' ' || s[k] == '\t')) k++;
                        if (at(k) == '"') {  // a file of the project, kept with its quotes
                            size_t close = s.find_first_of("\"\n", k + 1);
                            if (close == std::string::npos || s[close] != '"') fail(k, "missing '\"' in using");
                            t.names.push_back(s.substr(k, close - k + 1));
                            i = close + 1;
                            continue;
                        }
                        if (at(k) != '<') break;
                        size_t close = s.find('>', k);
                        size_t eol = s.find('\n', k);
                        if (close == std::string::npos || (eol != std::string::npos && close > eol))
                            fail(k, "missing '>' in using");
                        t.names.push_back(s.substr(k + 1, close - k - 1));
                        if (bare)
                        for (const std::string& name : bare(t.names.back())) {
                            textNames.insert(name);
                            imported.insert(name);
                        }
                        i = close + 1;
                    }
                    continue;
                }
            }
            if (id == "include" && bol) {  // `include <a.h><b.h> "c.h"`: one `#include` line per header, no `#`
                size_t j = i;
                const auto skipBlank = [&](size_t k) { while (at(k) == ' ' || at(k) == '\t') k++; return k; };
                j = skipBlank(j);
                if (at(j) == '<' || at(j) == '"') {
                    while (at(j) == '<' || at(j) == '"') {
                        const size_t close = s.find_first_of(at(j) == '<' ? ">\n" : "\"\n", j + 1);
                        if (close == std::string::npos || s[close] == '\n')
                            fail(j, at(j) == '<' ? "missing '>' in include" : "missing '\"' in include");
                        newline = true;  // each header is a line of its own
                        Token& t = push(T::Directive, "#include " + s.substr(j, close - j + 1), j);
                        t.end = close + 1;
                        j = skipBlank(close + 1);
                    }
                    i = j;
                    continue;
                }
            }
            const bool first = bol;
            push(T::Ident, id, st);
            if (textNames.contains(id)) {
                static const Token none;  // the name is the first thing in the file
                const Token& prev = out.size() > 1 ? out[out.size() - 2] : none;
                const std::string& p = prev.text;
                bool afterWord = prev.k == T::Ident && p != "else" && p != "do" && p != "return" && p != "case" && p != "defer";
                bool typeWord = p == "void" || p == "int" || p == "char" || p == "long" || p == "short" ||
                                p == "float" || p == "double" || p == "unsigned" || p == "signed";
                bool pointer = prev.k == T::Punct && p == "*";
                if ((afterWord && (!first || typeWord)) || pointer) {  // `void print(...)`, `Fn print`, `(*print)`
                    own.insert(id);
                    if (readAsText.contains(id)) rescan = true;
                } else if (!own.contains(id) && (first || p == "{" || p == "}" || p == ";" || p == ")" || p == ":" ||
                                              p == "else" || p == "do" || p == "defer")) {
                    if (imported.contains(id)) {
                        bareText(id);
                    } else {  // automatic: what is not text is left as written
                        const size_t tokens = out.size(), pos = i;
                        const bool wasNewline = newline, wasBol = bol;
                        try {
                            bareText(id);
                            size_t after = i;  // `Type\nprint(...) {`: a definition, not a call
                            while (after < n && std::isspace((unsigned char)s[after])) after++;
                            if (i != pos && at(after) == '{') {
                                out.resize(tokens);
                                i = pos;
                                newline = wasNewline;
                                bol = wasBol;
                                own.insert(id);
                                rescan = true;
                            }
                        } catch (const CompileError&) {
                            out.resize(tokens);
                            i = pos;
                            newline = wasNewline;
                            bol = wasBol;
                        }
                    }
                }
            }
            continue;
        }
        if (std::isdigit((unsigned char)c) || (c == '.' && std::isdigit((unsigned char)at(i + 1)))) {
            size_t st = i;
            bool hex = c == '0' && (at(i + 1) == 'x' || at(i + 1) == 'X');
            bool isf = false;
            while (i < n) {
                char d = s[i];
                if (std::isalnum((unsigned char)d) || d == '_') {
                    if (hex ? (d == 'p' || d == 'P') : (d == 'e' || d == 'E')) {  // 1e-3, 0x1p-3
                        isf = true;
                        if (at(i + 1) == '+' || at(i + 1) == '-') i++;
                    }
                    i++;
                } else if (d == '.' && at(i + 1) != '.') {  // `0..n` is a range, not `0.`
                    isf = true;
                    i++;
                } else if (d == '\'' && std::isalnum((unsigned char)at(i + 1))) {  // 1'000'000
                    i++;
                } else break;
            }
            std::string number = s.substr(st, i - st);
            number.erase(std::remove(number.begin(), number.end(), '\''), number.end());
            push(isf ? T::Float : T::Int, number, st);
            continue;
        }
        if (c == '"' || c == '\'') {
            size_t st = i++;
            while (i < n && s[i] != c) {
                if (s[i] == '\n') fail(st, "unterminated literal");
                if (s[i] == '\\') i++;
                i++;
            }
            if (i >= n) fail(st, "unterminated literal");
            i++;
            push(c == '"' ? T::Str : T::Char, s.substr(st, i - st), st);
            continue;
        }
        // punctuation: longest match
        size_t st = i;
        std::string p;
        size_t len = 0;
        for (auto q = kPunct3; *q && p.empty(); ++q)
            if (s.compare(i, 3, *q) == 0) p = *q;
        for (auto q = kDigraphs; q->from && p.empty(); ++q)
            if (s.compare(i, 2, q->from) == 0) p = q->to, len = 2;
        for (auto q = kPunct2; *q && p.empty(); ++q)
            if (s.compare(i, 2, *q) == 0) p = *q;
        if (p.empty()) {
            if (!std::strchr("+-*/%&|^~!<>=?:;,.()[]{}", c)) fail(st, std::string("unexpected character '") + c + "'");
            p = std::string(1, c);
        }
        i += len ? len : p.size();
        if (p == "(" || p == "[" || p == "{") {
            push(T::Punct, p, st);
            brackets += p[0];
        } else if (p == ")" || p == "]" || p == "}") {
            if (!brackets.empty()) brackets.pop_back();
            push(T::Punct, p, st);
        } else {
            push(T::Punct, p, st);
        }
    }
    Token eof;
    eof.k = T::Eof;
    eof.loc = {line, col(i)};
    eof.nl = true;
    out.push_back(eof);
    return out;
}

}  // namespace

std::vector<Token> lex(const std::string& src, const BareNames& bare, SoftNames* soft) {
    static const std::set<std::string> none;
    std::set<std::string> own;
    for (;;) {
        bool rescan = false;
        std::vector<Token> out = scan(src, bare, soft ? soft->names : none, own, rescan);
        if (rescan) continue;  // at most once per print name
        if (soft) soft->own = std::move(own);
        return out;
    }
}

}  // namespace hn
