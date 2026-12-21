// The names C++ headers give, read by libclang, so `vector<int> v` after `using namespace std` parses as a type.
#include <algorithm>

#include "../common/directive.hpp"
#include "cpp_templates.hpp"
#include "libclang/headers.hpp"
#include "libclang/loader.hpp"
#include "load_impl.hpp"

namespace hn {

namespace {

// `#include <vector>` -> `<vector>`
std::string target(const std::string& directive) {
    const size_t a = directive.find_first_of("<\"");
    const size_t b = a == std::string::npos ? a : directive.find_first_of(">\"", a + 1);
    return b == std::string::npos ? "" : directive.substr(a, b - a + 1);
}

// `using namespace a::b;` -> "a::b" (before joinCppNames: the parts are still apart)
void usedNamespaces(const std::vector<Token>& t, std::set<std::string>& out) {
    for (size_t i = 0; i + 2 < t.size(); i++) {
        if (t[i].text != "using" || t[i + 1].text != "namespace") continue;
        std::string name;
        for (size_t k = i + 2; k < t.size() && t[k].text != ";" && !(k > i + 2 && t[k].nl); k++) name += t[k].text;
        if (name.starts_with("::")) name.erase(0, 2);
        out.insert(name);
    }
}

// `std::vector` seen as `vector` when `std` is used, or when it is global
std::string visible(const std::string& full, const std::set<std::string>& used) {
    const size_t cut = full.rfind("::");
    if (cut == std::string::npos) return full;
    return used.contains(full.substr(0, cut)) ? full.substr(cut + 2) : "";
}

}  // namespace

void cppHeaderNames(const std::vector<Source>& sources, const std::vector<std::string>& flags, std::set<std::string>& types, std::set<std::string>& templates,
                    std::vector<Diag>& warnings) {
    std::vector<std::string> includes, dirs;
    std::set<std::string> used;
    Loc at;
    for (const Source& s : sources) {
        if (!s.package.empty()) continue;
        if (std::find(dirs.begin(), dirs.end(), s.dir.string()) == dirs.end()) dirs.push_back(s.dir.string());
        usedNamespaces(s.tokens, used);
        for (const Token& t : s.tokens) {
            if (t.k != T::Directive || directiveWord(t.text) != "include" || !cppHeader(t.text)) continue;
            const std::string inc = target(t.text);
            if (includes.empty()) at = t.loc;
            if (std::find(includes.begin(), includes.end(), inc) == includes.end()) includes.push_back(inc);
        }
    }
    if (includes.empty()) return;
    CppDecls d;
    std::string error;
    std::vector<std::string> reading;  // the flags that change what a header declares
    for (const std::string& f : flags)
        for (const char* p : {"-I", "-D", "-U", "-std=", "-m", "-f"})
            if (f.starts_with(p)) { reading.push_back(f); break; }
    if (!readCppHeaders(includes, dirs, reading, d, error)) {
        warnings.push_back({false, at, libclang() ? "C++ headers not read, their names stay opaque: " + error
                                                  : "C++ headers not read, their names stay opaque: " + libclangWhy()});
        return;
    }
    for (const std::string& n : d.types) {
        types.insert(n);
        if (std::string v = visible(n, used); !v.empty()) types.insert(v);
    }
    // class and alias templates only: a function template named like a local (`count < n > m`) must stay a compare
    for (const std::string& n : d.templates) {
        if (!d.types.contains(n)) continue;
        templates.insert(n);
        if (std::string v = visible(n, used); !v.empty()) templates.insert(v);
    }
}

}  // namespace hn
