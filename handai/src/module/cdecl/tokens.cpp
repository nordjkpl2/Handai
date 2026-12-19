// Tokens of preprocessed C: names, numbers, strings and punctuation (see tokens.hpp).
#include "tokens.hpp"

#include <algorithm>
#include <cstring>

namespace hn {

void tokenize(const std::string& s, size_t from, size_t to, std::vector<Tok>& out) {
    for (size_t i = from; i < to;) {
        const char c = s[i];
        size_t e = i + 1;
        if (std::isspace((unsigned char)c) || c == '\\') { i = e; continue; }
        if (nameStart(c)) {
            while (e < to && nameChar(s[e])) e++;
            if (e < to && (s[e] == '"' || s[e] == '\'') && e - i <= 2) {  // L"..", u8".."
                const char q = s[e];
                for (e++; e < to && s[e] != q; e++)
                    if (s[e] == '\\') e++;
                e = std::min(e + 1, to);
                out.push_back({s.substr(i, e - i), 's'});
            } else {
                out.push_back({s.substr(i, e - i), 'i'});
            }
        } else if (std::isdigit((unsigned char)c) || (c == '.' && e < to && std::isdigit((unsigned char)s[e]))) {
            while (e < to && (nameChar(s[e]) || s[e] == '.' || ((s[e] == '+' || s[e] == '-') && std::strchr("eEpP", s[e - 1]) &&
                                                               s.compare(i, 2, "0x") != 0)))
                e++;
            out.push_back({s.substr(i, e - i), 'n'});
        } else if (c == '"' || c == '\'') {
            for (; e < to && s[e] != c && s[e] != '\n'; e++)
                if (s[e] == '\\') e++;
            e = std::min(e + 1, to);
            out.push_back({s.substr(i, e - i), 's'});
        } else {
            if (s.compare(i, 3, "...") == 0) e = i + 3;
            out.push_back({s.substr(i, e - i), 'p'});
        }
        i = e;
    }
}

}  // namespace hn
