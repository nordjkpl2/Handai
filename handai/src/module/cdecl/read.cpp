// readDeclarations: splits preprocessed C into code and `#define`s, then hands each to its reader.
#include <cctype>

#include "../headers.hpp"
#include "macros.hpp"
#include "reader.hpp"
#include "tokens.hpp"

namespace hn {

CDecls readDeclarations(const std::string& text) {
    CDecls d;
    std::vector<Tok> code;
    std::map<std::string, std::string> objects;
    std::set<std::string> functions;
    for (size_t i = 0; i < text.size();) {
        size_t eol = text.find('\n', i);
        if (eol == std::string::npos) eol = text.size();
        size_t first = i;
        while (first < eol && (text[first] == ' ' || text[first] == '\t')) first++;
        if (first < eol && text[first] == '#') {
            const bool define = text.compare(first, 8, "#define ") == 0;
            if (define || text.compare(first, 7, "#undef ") == 0) {
                size_t n = first + (define ? 8 : 7), e = n;
                while (e < eol && nameChar(text[e])) e++;
                const std::string name = text.substr(n, e - n);
                objects.erase(name);
                functions.erase(name);
                if (define && e < eol && text[e] == '(') {
                    functions.insert(name);
                } else if (define) {
                    std::string body = text.substr(e, eol - e);
                    while (!body.empty() && std::isspace((unsigned char)body.back())) body.pop_back();
                    objects[name] = body;
                }
            }
        } else {
            tokenize(text, i, eol, code);
        }
        i = eol + 1;
    }
    readCode(std::move(code), d);
    typeMacros(d, std::move(objects));
    for (const std::string& f : functions) {
        d.funcMacros.insert(f);
        d.macros.emplace(f, Type{});
    }
    return d;
}

}  // namespace hn

