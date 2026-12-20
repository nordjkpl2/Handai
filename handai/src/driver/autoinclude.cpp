#include "autoinclude.hpp"

#include <algorithm>
#include <set>

#include "../common/directive.hpp"
#include "../lexer/lexer.hpp"
#include "../module/headers.hpp"
#include "../module/package.hpp"
#include "toolchain.hpp"

namespace hn {

// The `#include` lines of lib/core/auto.hn.
void AutoIncludes::readList() {
    listed_ = true;
    const std::filesystem::path list = findInLib("core/auto.hn");
    std::string source;
    if (list.empty() || !readSource(list, source)) return;
    try {
        for (const Token& t : lex(source)) {
            if (t.k != T::Directive || directiveWord(t.text) != "include") continue;
            const size_t a = t.text.find('<'), b = t.text.find('>');
            if (a != std::string::npos && b != std::string::npos && b > a) headers_.push_back(t.text.substr(a, b - a + 1));
        }
    } catch (const CompileError&) {
    }
}

bool AutoIncludes::declares(const std::string& header, const std::string& name) {
    auto it = byHeader_.find(header);
    if (it == byHeader_.end())
        it = byHeader_.emplace(header, readDeclarations(preprocess("#include " + header + "\n", {}, flags_))).first;
    return it->second.declares(name) || it->second.typedefs.contains(name);
}

bool AutoIncludes::add(const std::vector<std::pair<std::string, Loc>>& missing, ExtraIncludes& extra,
                       std::vector<AutoAdded>& added) {
    if (missing.empty()) return false;
    if (!listed_) readList();
    if (headers_.empty()) return false;

    // one pass over all headers picks names worth a per-header lookup
    if (!all_) {
        std::string probe;
        for (const std::string& h : headers_) probe += "#include " + h + "\n";
        all_ = readDeclarations(preprocess(probe, {}, flags_));
    }
    const CDecls& all = *all_;

    std::vector<std::pair<std::string, Loc>> first = missing;  // first use of each name, in the order of the file
    std::sort(first.begin(), first.end(), [](const auto& a, const auto& b) {
        return std::tie(a.second.file, a.second.line, a.second.col) < std::tie(b.second.file, b.second.line, b.second.col);
    });
    bool grew = false;
    std::set<std::string> done;
    for (const auto& [name, at] : first) {
        if ((!all.declares(name) && !all.typedefs.contains(name)) ||!done.insert(std::to_string(at.file) + " " + name).second) continue;
        for (const std::string& h : headers_) {
            if (!declares(h, name)) continue;
            std::vector<std::string>& have = extra[at.file];
            if (std::find(have.begin(), have.end(), h) == have.end()) {
                have.push_back(h);
                added.push_back({at, name, h});
                grew = true;
            }
            break;
        }
    }
    return grew;
}

}  // namespace hn
