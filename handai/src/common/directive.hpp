#pragma once
// Reading a preprocessor line: "#  define  MAX(a) ..." has the word "define" and the macro name "MAX".
#include <cctype>
#include <string>

namespace hn {

// The word after the '#' at `hash`.
inline std::string directiveWord(const std::string& text, size_t hash = 0) {
    size_t i = hash + 1;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) i++;
    size_t e = i;
    while (e < text.size() && std::isalpha((unsigned char)text[e])) e++;
    return text.substr(i, e - i);
}

// The name after `#define` / `#undef` / `#ifdef`.
inline std::string macroName(const std::string& text) {
    size_t i = 1;
    while (i < text.size() && std::isspace((unsigned char)text[i])) i++;
    while (i < text.size() && std::isalpha((unsigned char)text[i])) i++;
    while (i < text.size() && std::isspace((unsigned char)text[i])) i++;
    size_t e = i;
    while (e < text.size() && (std::isalnum((unsigned char)text[e]) || text[e] == '_')) e++;
    return text.substr(i, e - i);
}

// "#  define   X" -> "#define X"
inline std::string squeeze(const std::string& d) {
    std::string out;
    for (char c : d) {
        if (c == '\t') c = ' ';
        if (c == ' ' && (out.empty() || out.back() == ' ' || out == "#")) continue;
        out += c;
    }
    return out;
}

}  // namespace hn
