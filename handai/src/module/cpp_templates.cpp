#include "cpp_templates.hpp"

#include "../common/directive.hpp"

namespace hn {

namespace {

const std::set<std::string> kTypes = {"void", "char", "short", "int", "long", "float", "double", "signed", "unsigned",
                                      "bool", "_Bool", "auto", "size_t", "wchar_t", "char8_t", "char16_t", "char32_t"};
const std::set<std::string> kCasts = {"static_cast", "dynamic_cast", "reinterpret_cast", "const_cast"};
const std::set<std::string> kNotNames = {"return", "if", "else", "while", "for", "do", "switch", "case", "default",
                                         "goto", "break", "continue", "sizeof", "new", "delete", "throw", "operator",
                                         "template", "typedef", "static", "extern", "const", "struct", "union", "enum",
                                         "class", "namespace", "using", "typename"};

const Token& at(const std::vector<Token>& t, size_t i) { return t[i < t.size() ? i : t.size() - 1]; }

bool scopeAt(const std::vector<Token>& t, size_t i) {  // `::`: two colons with nothing between
    return at(t, i).text == ":" && at(t, i + 1).text == ":" && at(t, i + 1).at == at(t, i).at + 1;
}

bool word(const Token& t) { return t.k == T::Ident || t.k == T::Int; }

// From the `<` at `i`: where its `>` is, if what lies between can be template arguments. 0 if not.
size_t closingAngle(const std::vector<Token>& t, size_t i) {
    int depth = 0, parens = 0;
    for (size_t k = i; k < t.size() && k < i + 200; k++) {
        const Token& x = t[k];
        const std::string& s = x.text;
        if (x.k == T::Eof || x.k == T::Directive || (x.nl && k > i)) return 0;
        if (x.k == T::Ident || x.k == T::Int || x.k == T::Char) continue;
        if (s == "<") depth++;
        else if (s == ">") { if (!--depth) return parens ? 0 : k; }
        else if (s == ">>") { depth -= 2; if (depth == 0) return parens ? 0 : k; if (depth < 0) return 0; }
        else if (s == "(" || s == "[") parens++;
        else if (s == ")" || s == "]") { if (!parens--) return 0; }
        else if (s != "," && s != "*" && s != "&" && s != "&&" && s != ":" && s != "..." && s != "-") return 0;
    }
    return 0;
}

// The `>>` that closes the `<` at `i` and one inside it becomes two `>`.
void splitShift(std::vector<Token>& t, size_t i) {
    int depth = 0;
    for (size_t k = i; k < t.size() && k < i + 200 && !(k > i && t[k].nl); k++) {
        if (t[k].text == "<") depth++;
        else if (t[k].text == ">") { if (!--depth) return; }
        else if (t[k].text == ">>") {
            if (depth != 2) return;
            Token second = t[k];
            t[k].text = second.text = ">";
            second.at = t[k].end = t[k].at + 1;
            second.nl = false;
            t.insert(t.begin() + (std::ptrdiff_t)k + 1, second);
            return;
        }
    }
}

}  // namespace

bool cppHeader(const std::string& include) {
    const size_t a = include.find_first_of("<\"");
    if (a == std::string::npos) return false;
    const size_t b = include.find_first_of(">\"", a + 1);
    if (b == std::string::npos) return false;
    const std::string name = include.substr(a + 1, b - a - 1);
    const size_t slash = name.find_last_of("/\\"), dot = name.rfind('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return include[a] == '<';
    const std::string ext = name.substr(dot + 1);
    return ext == "hpp" || ext == "hh" || ext == "hxx";
}

bool looksCpp(const std::vector<Token>& t) {
    int brackets = 0;
    for (size_t i = 0; i < t.size(); i++) {
        const std::string& w = t[i].text;
        if (t[i].k == T::Directive) {
            if (directiveWord(w) == "include" && cppHeader(w)) return true;
            continue;
        }
        if (w == "[") brackets++;
        else if (w == "]" && brackets) brackets--;
        if (scopeAt(t, i) && !brackets && at(t, i + 2).k == T::Ident) return true;  // `[[gnu::x]]` is C
        if (t[i].k != T::Ident) continue;
        const Token& n = at(t, i + 1);
        const std::string& after = at(t, i + 2).text;
        if (w == "class" && n.k == T::Ident && (after == "{" || after == ":" || after == "final")) return true;
        if (w == "namespace" && (n.text == "{" || (n.k == T::Ident && (after == "{" || after == ":")))) return true;
        if (w == "template" && n.text == "<") return true;
        if (w == "using" && n.text == "namespace") return true;
        if (w == "extern" && n.text == "\"C++\"") return true;
    }
    return false;
}

void cppNames(const std::vector<Token>& t, std::set<std::string>& types, std::set<std::string>& templates) {
    for (size_t i = 0; i + 1 < t.size(); i++) {
        const std::string& w = t[i].text;
        if (t[i].k != T::Ident) continue;
        if ((w == "class" || w == "struct" || w == "union" || w == "typename") && t[i + 1].k == T::Ident)
            types.insert(t[i + 1].text);
        if (w == "using" && t[i + 1].k == T::Ident && at(t, i + 2).text == "=") types.insert(t[i + 1].text);
        if (w != "template" || t[i + 1].text != "<") continue;
        size_t k = closingAngle(t, i + 1);
        if (!k) continue;
        // the name that follows: of `class X`, or of the function before its `(`
        for (k++; k < t.size() && t[k].text != "{" && t[k].text != ";"; k++) {
            if (t[k].text == "class" || t[k].text == "struct") {
                templates.insert(at(t, k + 1).text);
                break;
            }
            if (at(t, k + 1).text == "(" && t[k].k == T::Ident) {
                templates.insert(t[k].text);
                break;
            }
        }
    }
}

void joinCppNames(std::vector<Token>& t, const std::set<std::string>& types, const std::set<std::string>& templates) {
    std::vector<Token> out;
    out.reserve(t.size());
    for (size_t i = 0; i < t.size();) {
        // `"x"s`, `"x"_kind`: a user literal, not a string followed by a name
        const Token& n = at(t, i + 1);
        if (t[i].k == T::Str && n.k == T::Ident && n.at == t[i].end && (n.text == "s" || n.text == "sv" || n.text[0] == '_')) {
            Token literal = t[i];
            literal.text += n.text;
            literal.end = n.end;
            literal.k = T::Ident;  // a value of a type only C++ knows
            out.push_back(std::move(literal));
            i += 2;
            continue;
        }
        const bool leading = scopeAt(t, i) && at(t, i + 2).k == T::Ident &&
                             (out.empty() || (out.back().k != T::Ident || kNotNames.contains(out.back().text)));
        if (!leading && (t[i].k != T::Ident || kNotNames.contains(t[i].text))) {
            out.push_back(t[i++]);
            continue;
        }
        std::string name;
        size_t j = i;
        if (leading) {
            name = "::";
            j += 2;
        }
        for (;;) {
            const std::string part = at(t, j).text;
            name += part;
            j++;
            const bool ours = part == "owned" && !templates.contains(part);  // `owned<T>` is hn's own
            if (ours && at(t, j).text == "<") splitShift(t, j);  // `owned<std::vector<int>>`
            if (at(t, j).text == "<" && !at(t, j).nl && !kTypes.contains(part) && !ours) {
                const size_t e = closingAngle(t, j);
                bool take = e && (name.contains("::") || templates.contains(part) || kCasts.contains(part));
                if (e && !take) {  // `vector<int> v`: arguments that can only be types, and what may follow them
                    bool typed = false, all = true;
                    for (size_t k = j + 1; k < e; k++) {
                        if (t[k].k != T::Ident) continue;
                        if (kTypes.contains(t[k].text) || types.contains(t[k].text) || scopeAt(t, k + 1)) typed = true;
                        else if (!scopeAt(t, k - 2) && t[k].text != "const") all = false;
                    }
                    const Token& n = at(t, e + 1);
                    take = typed && all && (n.k == T::Ident || n.text == "(" || n.text == "{" || n.text == "&" ||
                                            n.text == "*" || n.text == ">" || n.text == "," || n.text == ":");
                }
                if (take) {
                    for (size_t k = j; k <= e; k++) {
                        if (k > j && word(t[k]) && word(t[k - 1])) name += " ";
                        name += t[k].text;
                        if (t[k].text == ",") name += " ";
                    }
                    j = e + 1;
                }
            }
            if (scopeAt(t, j) && at(t, j + 2).k == T::Ident && !kNotNames.contains(at(t, j + 2).text)) {
                name += "::";
                j += 2;
                continue;
            }
            break;
        }
        Token joined = t[i];
        joined.k = T::Ident;
        if (j > i + 1) {
            joined.text = name;
            joined.end = at(t, j - 1).end;
        }
        out.push_back(std::move(joined));
        i = j;
    }
    t = std::move(out);
}

}  // namespace hn
