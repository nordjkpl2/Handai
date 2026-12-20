// Expanding a macro line for the checks only (X-macros, `n##_count`): the C compiler still expands it for real.
#include "parser_impl.hpp"

#include <algorithm>
#include <cctype>

#include "../common/directive.hpp"

namespace hn {

namespace {

// Identifiers, numbers, `##`, and single characters; `\` newlines and spaces only separate.
std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = s[i];
        if (std::isspace(c) || (c == '\\' && i + 1 < s.size() && (s[i + 1] == '\n' || s[i + 1] == '\r'))) { i++; continue; }
        size_t e = i + 1;
        if (std::isalnum(c) || c == '_')
            while (e < s.size() && (std::isalnum((unsigned char)s[e]) || s[e] == '_')) e++;
        else if (c == '"' || c == '\'')
            while (e < s.size() && s[e] != c) e += s[e] == '\\' ? 2 : 1;
        else if (c == '#' && e < s.size() && s[e] == '#') e++;
        if (c == '"' || c == '\'') e = std::min(e + 1, s.size());
        out.push_back(s.substr(i, e - i));
        i = e;
    }
    return out;
}

bool isName(const std::string& w) { return !w.empty() && (std::isalpha((unsigned char)w[0]) || w[0] == '_'); }

std::string join(const std::vector<std::string>& v, size_t a, size_t b) {
    std::string out;
    for (size_t i = a; i < b; i++) out += (out.empty() ? "" : " ") + v[i];
    return out;
}

}  // namespace

void Parser::noteDef(const std::string& text) { defs_[macroName(text)] = text; }

std::string Parser::expand(const std::string& text, std::set<std::string>& active, int depth) const {
    const std::vector<std::string> w = split(text);
    std::string out;
    for (size_t i = 0; i < w.size(); i++) {
        auto it = defs_.find(w[i]);
        if (depth > 32 || it == defs_.end() || active.contains(w[i])) { out += w[i] + " "; continue; }
        // "#define NAME(a, b) body" -> params, body
        const std::string& d = it->second;
        size_t at = d.find(w[i], d.find("define") + 6) + w[i].size();
        std::vector<std::string> params, args;
        const bool fnLike = at < d.size() && d[at] == '(';
        if (fnLike) {
            const size_t close = d.find(')', at);
            if (close == std::string::npos) { out += w[i] + " "; continue; }
            for (auto& p : split(d.substr(at + 1, close - at - 1)))
                if (p != ",") params.push_back(p);
            at = close + 1;
            if (i + 1 >= w.size() || w[i + 1] != "(") { out += w[i] + " "; continue; }
            size_t k = i + 2, from = k;
            for (int deep = 0; k < w.size(); k++) {
                if (w[k] == "(") deep++;
                else if (w[k] == ")" && deep-- == 0) break;
                else if (w[k] == "," && deep == 0) { args.push_back(join(w, from, k)); from = k + 1; }
            }
            if (k > from || !args.empty()) args.push_back(join(w, from, k));
            i = k;
        }
        const std::vector<std::string> body = split(d.substr(at));
        std::string sub;
        for (size_t b = 0; b < body.size(); b++) {
            size_t p = 0;
            while (p < params.size() && params[p] != body[b]) p++;
            const bool isParam = p < params.size(), pasted = (b && body[b - 1] == "##") || (b + 1 < body.size() && body[b + 1] == "##");
            if (body[b] == "##") { while (!sub.empty() && sub.back() == ' ') sub.pop_back(); continue; }
            if (body[b] == "#" && b + 1 < body.size()) { sub += "\"\" "; b++; continue; }  // `#a`: a string
            const std::string val = isParam ? (p < args.size() ? args[p] : "") : body[b];
            sub += (isParam && !pasted ? expand(val, active, depth + 1) : val) + (b + 1 < body.size() && body[b + 1] == "##" ? "" : " ");
        }
        active.insert(it->first);
        out += expand(sub, active, depth + 1) + " ";
        active.erase(it->first);
    }
    return out;
}

std::vector<std::string> Parser::expandedNames(const std::string& line) const {
    std::set<std::string> active;
    std::vector<std::string> out;
    for (auto& w : split(expand(line, active, 0)))
        if (isName(w) && !std::isdigit((unsigned char)w[0])) out.push_back(w);
    return out;
}

}  // namespace hn
