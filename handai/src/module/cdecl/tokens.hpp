#pragma once
// Tokens of preprocessed C, for the reader of header declarations (module/cdecl/).
#include <cctype>
#include <string>
#include <vector>

namespace hn {

struct Tok {
    std::string s;
    char k;  // 'i' name, 'n' number, 's' string or character, 'p' punctuation, 0 end
};

inline bool nameStart(char c) { return std::isalpha((unsigned char)c) || c == '_' || c == '$'; }
inline bool nameChar(char c) { return std::isalnum((unsigned char)c) || c == '_' || c == '$'; }

// Appends the tokens of s[from, to) to `out`.
void tokenize(const std::string& s, size_t from, size_t to, std::vector<Tok>& out);

}  // namespace hn
