// All files of a program become one Program -> one C file. Cross-file calls inline without LTO
// and the checks see everything. `using <pkg>` works the same, only the used parts stay (prune.cpp).
#include "load.hpp"

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>

#include "../common/directive.hpp"
#include "../common/files.hpp"
#include "../lexer/lexer.hpp"
#include "../parser/parser.hpp"
#include "cpp_templates.hpp"
#include "load_impl.hpp"
#include "package.hpp"
#include "prune.hpp"

namespace fs = std::filesystem;

namespace hn {

namespace {

class Loader {
public:
    explicit Loader(std::vector<std::string>& files) : files_(files) {}

    std::vector<Source> sources;  // by Loc::file
    std::vector<size_t> order;    // every file after the ones it uses (a cycle is cut where it closes)
    std::vector<Builtin> builtins;
    std::vector<std::set<std::string>> imports;  // by Loc::file
    std::set<std::string> autoPackages;          // of lib/core/auto.hn

    ExtraIncludes extra;  // headers hn adds to a file, by Loc::file

    // added #includes go at the top so the whole file sees them
    void addTop(std::vector<Token>& tokens, size_t id) const {
        const auto added = extra.find((int)id);
        if (added == extra.end()) return;
        std::vector<Token> top;
        for (const std::string& header : added->second) {
            Token t;
            t.k = T::Directive;
            t.text = "#include " + header;
            t.loc = {1, 1, (int)id};
            t.nl = true;
            top.push_back(std::move(t));
        }
        tokens.insert(tokens.begin(), top.begin(), top.end());
    }

    void visit(const fs::path& path, const std::string& text, const std::string& package) {
        const size_t id = files_.size();
        files_.push_back(path.generic_string());
        sources.push_back({{}, path.parent_path(), package, {}, {}});
        imports.emplace_back();
        if (!package.empty()) imports[id].insert(package);  // a library's own files see each other
        if (id == 0) readAuto();
        SoftNames soft{package.empty() ? autoBare_ : std::set<std::string>{}, {}};
        std::vector<Token> tokens = tokenize(text, id, soft);
        if (package.empty()) {
            sources[id].text = text;
            sources[id].own = soft.own;
            addTop(tokens, id);
        }
        if (!package.empty())  // `#pragma hn` lines are declarations to us, not to the C compiler
            tokens.erase(std::remove_if(tokens.begin(), tokens.end(),
                                        [](const Token& t) {
                                            return t.k == T::Directive && squeeze(t.text).starts_with("#pragma hn ");
                                        }),
                         tokens.end());
        for (const Token& t : tokens) {
            if (t.k != T::Using) continue;
            for (const std::string& name : t.names) {
                fs::path used;
                std::string of = package;
                if (name[0] == '"') {
                    used = resolve(path.parent_path(), name, t.loc);
                } else {
                    of = packageName(name);
                    if (of.contains('.'))
                        throw CompileError{t.loc, "'" + name + "' is a C/C++ header: use #include <" + name + ">"};
                    used = findInLib(of + ".hn");
                    if (used.empty())
                        throw CompileError{t.loc, "package '" + of + "' not found (no " + of + ".hn in " + libPlaces() + ")"};
                    imports[id].insert(of);
                }
                if (loaded(used)) continue;
                std::string source;
                if (!readSource(used, source)) throw CompileError{t.loc, "cannot open " + used.generic_string()};
                if (name[0] != '"' && !autoPackages.contains(of))  // the automatic ones are in already
                    for (const Builtin& b : declared(of)) builtins.push_back(b);
                visit(used, source, of);
            }
        }
        sources[id].tokens = std::move(tokens);
        order.push_back(id);
    }

    // Unquoted text of an automatic package was read before the whole program was known: where the program (any
    // file, or a local header) has that name itself, the files are read again and it stays a C call.
    void keepOwnNames(const CHeaders& headers) {
        std::set<std::string> claimed, seen, written;
        for (const Source& s : sources) {
            if (!s.package.empty()) continue;
            claimed.insert(s.own.begin(), s.own.end());
            headerNames(s.tokens, s.dir, claimed, seen);
            for (size_t i = 0; i + 1 < s.tokens.size(); i++)
                if (autoBare_.contains(s.tokens[i].text) && s.tokens[i + 1].text == "(") written.insert(s.tokens[i].text);
        }
        for (const std::string& n : written)  // `write` of <unistd.h> stays C
            if (!claimed.contains(n) && headers.declares(n)) claimed.insert(n);
        if (claimed.empty()) return;
        SoftNames soft{autoBare_, {}};
        for (const std::string& n : claimed) soft.names.erase(n);
        for (size_t id = 0; id < sources.size(); id++)
            if (sources[id].package.empty()) {
                sources[id].tokens = tokenize(sources[id].text, id, soft);
                addTop(sources[id].tokens, id);
            }
    }

    // unquoted text needs its package imported; explain the syntax error
    std::string missingImport(Loc at) const {
        const size_t id = (size_t)at.file;
        for (const Token& t : sources[id].tokens)
            if (t.k == T::Ident && t.loc.line == at.line)
                for (const Builtin& b : builtins)
                    if (b.bare && b.name == t.text && !imports[id].contains(b.package))
                        return " ('" + b.name + "' is from <" + b.package + ">: add `using <" + b.package + ">` to this file)";
        return "";
    }

private:
    std::vector<std::string>& files_;
    std::map<std::string, std::vector<Builtin>> declared_;  // per package, read once
    std::set<std::string> autoBare_;                        // their names that take unquoted text

    void readAuto() {
        const fs::path list = findInLib("core/auto.hn");
        std::string source;
        if (list.empty() || !readSource(list, source)) return;
        for (const Token& t : lex(source)) {
            for (const std::string& name : t.names) {
                const std::string package = packageName(name);
                if (!autoPackages.insert(package).second) continue;
                for (const Builtin& b : declared(package)) {
                    builtins.push_back(b);
                    if (b.bare) autoBare_.insert(b.name);
                }
            }
        }
    }

    std::vector<Token> tokenize(const std::string& text, size_t id, SoftNames& soft) {
        std::vector<Token> tokens;
        try {
            tokens = lex(
                text,
                [this](const std::string& written) {
                    std::vector<std::string> names;
                    for (const Builtin& b : declared(packageName(written)))
                        if (b.bare) names.push_back(b.name);
                    return names;
                },
                &soft);
        } catch (CompileError& e) {
            e.loc.file = (int)id;
            throw;
        }
        for (Token& t : tokens) t.loc.file = (int)id;
        return tokens;
    }

    // automatic names brought in by `#include "x.h"`, recursively
    void headerNames(const std::vector<Token>& tokens, const fs::path& dir, std::set<std::string>& found,
                     std::set<std::string>& seen) const {
        for (const Token& t : tokens) {
            if (t.k != T::Directive || directiveWord(t.text) != "include") continue;
            const size_t a = t.text.find('"'), b = a == std::string::npos ? a : t.text.find('"', a + 1);
            if (b == std::string::npos) continue;
            const fs::path header = (dir / t.text.substr(a + 1, b - a - 1)).lexically_normal();
            std::string source;
            if (!seen.insert(header.generic_string()).second || !readFile(header, source)) continue;
            try {
                const std::vector<Token> inside = lex(source);
                for (const Token& h : inside) {
                    if (h.k == T::Ident && autoBare_.contains(h.text)) found.insert(h.text);
                    if (h.k == T::Directive && directiveWord(h.text) == "define" && autoBare_.contains(macroName(h.text)))
                        found.insert(macroName(h.text));
                }
                headerNames(inside, header.parent_path(), found, seen);
            } catch (const CompileError&) {  // a header we cannot read may declare anything
                found.insert(autoBare_.begin(), autoBare_.end());
            }
        }
    }

    const std::vector<Builtin>& declared(const std::string& package) {
        auto it = declared_.find(package);
        if (it != declared_.end()) return it->second;
        std::vector<Builtin> found;
        const fs::path file = findInLib(package + ".hn");
        std::string source;
        if (!file.empty() && readSource(file, source)) found = readBuiltins(file, source, package);
        return declared_[package] = std::move(found);
    }

    bool loaded(const fs::path& path) const {
        std::error_code ec;
        return std::any_of(files_.begin(), files_.end(),
                           [&](const std::string& f) { return f == path.generic_string() || fs::equivalent(f, path, ec); });
    }
};

template <class V>
void append(V& to, V& from) {
    for (auto& x : from) to.push_back(std::move(x));
}

// The headers of the program's files, packages included (their headers reach the C too), as a C file of only
// their preprocessor lines.
CHeaders headersOf(const std::vector<Source>& sources, const Preprocessor& preprocess) {
    std::string probe;
    std::vector<std::string> dirs;
    bool includes = false;
    for (const Source& s : sources) {
        const std::string dir = s.dir.string();
        if (std::find(dirs.begin(), dirs.end(), dir) == dirs.end()) dirs.push_back(dir);
        for (const Token& t : s.tokens) {
            if (t.k != T::Directive) continue;
            const std::string word = directiveWord(t.text);
            if (word != "include" && word != "define" && word != "undef" && word != "if" && word != "ifdef" &&
                word != "ifndef" && word != "elif" && word != "elifdef" && word != "elifndef" && word != "else" && word != "endif")
                continue;
            if (word == "include" && cppHeader(t.text)) continue;  // the C preprocessor cannot read it
            includes |= word == "include";
            probe += t.text + "\n";
        }
    }
    if (!includes || !preprocess) return {};
    return CHeaders([preprocess, probe, dirs] { return readDeclarations(preprocess(probe, dirs)); });
}

}  // namespace

Program load(const std::string& root, const std::string& source, std::vector<std::string>& files,
             const Preprocessor& preprocess, const ExtraIncludes& extra, bool emitCpp,
             const std::vector<std::string>& flags) {
    Loader loader(files);
    loader.extra = extra;
    loader.visit(root, source, "");
    const CHeaders headers = headersOf(loader.sources, preprocess);
    loader.keepOwnNames(headers);

    resetTypeNames();
    const auto mine = std::count_if(loader.sources.begin(), loader.sources.end(),
                                    [](const Source& s) { return s.package.empty(); });
    for (const Source& s : loader.sources)
        if (mine > 1 || !s.package.empty()) declareTags(s.tokens);

    // `#embed "x"` in a file of another folder is found from the root's folder, as local headers are
    bool embeds = false;
    const fs::path rootDir = loader.sources[0].dir;
    for (Source& s : loader.sources) {
        std::error_code ec;
        const bool away = !fs::equivalent(s.dir.empty() ? "." : s.dir, rootDir.empty() ? "." : rootDir, ec);
        for (Token& t : s.tokens) {
            if (t.k != T::Directive || directiveWord(t.text) != "embed") continue;
            embeds = true;
            if (away) rebaseQuoted(t.text, s.dir, rootDir);
        }
    }

    // C++ anywhere in the program makes the whole output C++
    const bool cpp = std::any_of(loader.sources.begin(), loader.sources.end(),
                                 [](const Source& s) { return s.package.empty() && looksCpp(s.tokens); });
    std::vector<Diag> cppWarnings;
    if (cpp) {
        std::set<std::string> types, templates;
        for (const Source& s : loader.sources) cppNames(s.tokens, types, templates);
        cppHeaderNames(loader.sources, flags, types, templates, cppWarnings);
        for (Source& s : loader.sources)
            if (s.package.empty()) joinCppNames(s.tokens, types, templates);
    }

    ParseSession session;
    session.headerTypes = &headers;
    std::vector<Program> parts;  // one per file, in `order`
    std::vector<std::string> packages;
    for (size_t id : loader.order) {
        const Source& s = loader.sources[id];
        session.module = id != 0;
        session.cpp = cpp && s.package.empty();
        session.copyUnread = s.package.empty();
        session.text = s.text.empty() ? nullptr : &s.text;
        Program p;
        try {
            p = parse(s.tokens, s.dir.string(), session);
        } catch (CompileError& e) {
            e.msg += loader.missingImport(e.loc);
            throw;
        }
        if (id != 0) {
            if (p.scriptAt.line)
                throw CompileError{p.scriptAt, "code outside functions only runs in the file you build: put it in a function"};
            std::error_code ec;
            if (!fs::equivalent(s.dir.empty() ? "." : s.dir, rootDir.empty() ? "." : rootDir, ec))
                for (Directive& d : p.directives)
                    if (directiveWord(d.text) == "include") rebaseQuoted(d.text, s.dir, rootDir);
        }
        for (Func& f : p.funcs)
            if (!f.fromHeader) f.package = s.package;
        parts.push_back(std::move(p));
        packages.push_back(s.package);
    }
    pruneLibraries(parts, packages);

    Names names;
    Program all;
    for (size_t i = 0; i < parts.size(); i++) {
        const size_t id = loader.order[i];
        Program& p = parts[i];
        if (id == 0) {
            all.scriptAt = p.scriptAt;
            all.scriptVars = std::move(p.scriptVars);
        }
        names.add(p, (int)id, files);
        append(all.directives, p.directives);
        all.segs = std::max(all.segs, p.segs);  // shortcut: parts share segment numbers; fine while only one file has a mid-file #include
        append(all.types, p.types);
        append(all.globals, p.globals);
        append(all.headerItems, p.headerItems);
        append(all.warnings, p.warnings);
        append(all.rawFuncs, p.rawFuncs);
        append(all.funcs, p.funcs);
        for (auto& [tag, de] : p.dataEnums) all.dataEnums[tag] = std::move(de);
        all.headerMacros.insert(p.headerMacros.begin(), p.headerMacros.end());
    }
    append(all.warnings, cppWarnings);
    if (mine > 1) all.types = orderTypes(all.types);
    all.cheaders = headers;  // a copy shares what was already read
    all.cpp = cpp || emitCpp;  // emitCpp changes only the output: the .hn is still read as hn
    for (const Directive& d : all.directives) {
        const size_t a = d.text.find('"'), b = a == std::string::npos ? a : d.text.find('"', a + 1);
        if (!all.cpp || b == std::string::npos || directiveWord(d.text) != "include" || cppHeader(d.text)) continue;
        std::string inside;
        if (readFile(rootDir / d.text.substr(a + 1, b - a - 1), inside) && !inside.contains("__cplusplus"))
            all.plainIncludes.insert(d.text);
    }
    all.builtins = std::move(loader.builtins);
    all.imports = std::move(loader.imports);
    all.autoPackages = std::move(loader.autoPackages);
    all.needsC23 = usesC23(loader.sources);
    all.usesEmbed = embeds;
    return all;
}

}  // namespace hn

