// One namespace for all the files of a program: macros and globals that two files define differently are refused here
// (functions and types are checked by sema; the C compiler would merge these two silently).
#include "load_impl.hpp"

#include "../common/directive.hpp"

namespace hn {

void Names::add(const Program& p, int file, const std::vector<std::string>& files) {
    int ifs = 0;
    for (const Directive& d : p.directives) {
        const std::string word = directiveWord(d.text), name = macroName(d.text);
        if (word == "if" || word == "ifdef" || word == "ifndef") ifs++;
        else if (word == "endif") ifs--;
        if (ifs || word != "define") continue;
        const auto it = macros.emplace(name, std::make_pair(d.text, file)).first;
        if (it->second.second != file && it->second.first != d.text)
            throw CompileError{d.loc, "macro '" + name + "' is defined differently in " + files[(size_t)it->second.second]};
    }
    for (const StmtP& g : p.globals) {
        if (g->k != SK::Decl || g->isExtern || g->isStatic || !g->guard.empty()) continue;
        const auto it = globals.emplace(g->name, file).first;
        if (it->second != file)
            throw CompileError{g->loc, "'" + g->name + "' is already defined in " + files[(size_t)it->second] +
                                           ": the files of a program share one namespace"};
    }
}

}  // namespace hn
