#include "compile.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <set>
#include <cstdlib>
#include <filesystem>
#include <cstdio>
#include <iostream>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "../borrow/borrow.hpp"
#include "../emit/emit_c.hpp"
#include "../lexer/lexer.hpp"
#include "../module/headers.hpp"
#include "../module/load.hpp"
#include "../module/package.hpp"
#include "../parser/parser.hpp"
#include "../sema/sema.hpp"
#include "autoinclude.hpp"
#include "toolchain.hpp"

namespace fs = std::filesystem;

namespace hn {

// colors only on a tty; tests and pipes get plain text
bool colored() {
    static const bool on = [] {
#ifdef _WIN32
        if (!_isatty(_fileno(stderr))) return false;
        HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
        DWORD mode = 0;
        return GetConsoleMode(h, &mode) && SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
        return isatty(fileno(stderr)) && !std::getenv("NO_COLOR");
#endif
    }();
    return on;
}

namespace {

void printDiag(const std::string& file, Loc l, bool error, const std::string& msg) {
    const char* kind = error ? "error" : "warning";
    if (colored()) std::cerr << "\r\x1b[K";  // over the "building..." status
    std::cerr << file << ":" << l.line << ":" << l.col << ": ";
    if (!colored()) std::cerr << kind << ": " << msg << "\n";
    else if (error) std::cerr << "\x1b[1;31m" << kind << ":\x1b[0m " << msg << "\n";
    // shortcut: spotted by the shared "hn added it" wording; give Diag a kind if more notes appear
    else if (size_t at = msg.find("hn added it"); at != std::string::npos)
        std::cerr << "\r\x1b[K\x1b[0;33m\xF0\x9F\x93\xA6 " << msg.substr(0, at + 11) << "\x1b[0m\n";
    else std::cerr << "\x1b[1;35m" << kind << ":\x1b[0;35m " << msg << "\x1b[0m\n";
}

size_t lineCount(const std::string& path) {
    std::string text;
    return readSource(path, text) ? (size_t)std::count(text.begin(), text.end(), '\n') : 0;
}

// Under the 📦 notes: the lib packages and the headers hn added, with their size. Only on a tty.
void packageTable(const std::vector<std::string>& files, const std::vector<std::set<std::string>>& imports,
                  const std::vector<AutoAdded>& added, const std::map<std::string, std::string>& preprocessed) {
    std::vector<std::string> rows;
    std::set<std::string> packages;
    for (size_t i = 1; i < files.size(); i++) {
        const fs::path p(files[i]);
        const std::string dir = p.parent_path().filename().string();
        if (dir == "lib" || dir == "<hn>") packages.insert(p.stem().string());
    }
    // the automatic ones (lib/core/auto.hn) are not loaded as files: a file's imports say they were used
    for (const auto& file : imports) packages.insert(file.begin(), file.end());
    for (const std::string& name : packages)
        rows.push_back("<" + name + "> | handai (lang) | " + std::to_string(lineCount(findInLib(name + ".hn").string())) + " lines");
    (void)added;  // the added headers are in the cc -E text too
    // every header included straight from a non-system file (the program, a lib's .h, the probe), from the
    // `# n "path" 1` lines cc -E wrote; the ones those pull in themselves are the compiler's business
    std::map<std::string, std::pair<std::string, std::string>> headers;  // name -> path, font
    // the program's own includes first: a header both it and a lib .h include is the compiler's
    for (const bool lib : {false, true})
    for (const auto& [key, text] : preprocessed) {
        if (lib != (key.rfind("lib:", 0) == 0)) continue;
        std::vector<bool> stack{false};  // is the current file a system header
        for (size_t at = 0; at < text.size();) {
            size_t end = text.find('\n', at);
            if (end == std::string::npos) end = text.size();
            const std::string ln = text.substr(at, end - at);
            at = end + 1;
            if (ln.size() < 3 || ln[0] != '#' || ln[1] != ' ' || !std::isdigit((unsigned char)ln[2])) continue;
            const size_t a = ln.find('"'), b = ln.rfind('"');
            if (a == std::string::npos || b <= a) continue;
            const std::string flags = ln.substr(b + 1);
            const bool system = flags.find(" 3") != std::string::npos;
            if (flags.find(" 2") != std::string::npos) {
                if (stack.size() > 1) stack.pop_back();
                continue;
            }
            if (flags.find(" 1") == std::string::npos) continue;
            const bool parentSystem = stack.back();
            stack.push_back(system);
            std::string path = ln.substr(a + 1, b - a - 1);
            for (size_t d; (d = path.find("\\\\")) != std::string::npos;) path.erase(d, 1);
            if (parentSystem || path.find("hn_probe_") != std::string::npos || path[0] == '<') continue;
            std::string name = fs::path(path).filename().string();
            if (const size_t inc = path.rfind("include/"); system && inc != std::string::npos) name = path.substr(inc + 8);
            headers.emplace(name, std::make_pair(path, lib ? "handai (lang) " + key.substr(4)
                                                  : system ? cCompiler() + " (compiler)" : std::string("c (local)")));
        }
    }
    for (const auto& [h, info] : headers)
        rows.push_back("<" + h + "> | " + info.second + " | " +
                       std::to_string(lineCount(info.first)) + " lines");
    if (rows.empty()) return;
    std::cerr << "\x1b[2m| building using packages |\n| package of code | font | total |\x1b[0m\n";
    for (const std::string& r : rows) std::cerr << "\xF0\x9F\x93\xA6 " << r << "\n";
}

// A path as it is written inside a C string.
std::string cPath(const std::string& file) {
    std::string path;
    for (char ch : isBuiltIn(file) ? file : fs::absolute(file).generic_string()) {
        if (ch == '"' || ch == '\\') path += '\\';
        path += ch;
    }
    return path;
}

// The preprocessed text of one .c file: macros expanded and `#if` decided. Only the lines that are not from system
// headers are kept; `lines[n - 1]` is where line n of the result stands in the file itself, 0 for a local header.
std::string ownLines(const std::string& preprocessed, std::vector<int>& lines) {
    std::string out, file, main;
    int line = 0;
    bool system = false;
    for (size_t at = 0; at < preprocessed.size();) {
        size_t end = preprocessed.find('\n', at);
        if (end == std::string::npos) end = preprocessed.size();
        const std::string text = preprocessed.substr(at, end - at);
        at = end + 1;
        if (text.size() > 2 && text[0] == '#' && text[1] == ' ' && std::isdigit((unsigned char)text[2])) {
            const size_t a = text.find('"'), b = text.rfind('"');
            if (a == std::string::npos || b <= a) continue;
            line = std::atoi(text.c_str() + 2);
            file = text.substr(a + 1, b - a - 1);
            system = text.find(" 3", b) != std::string::npos;
            // the probe is `#include "the file"`: the first file it enters is the one
            if (main.empty() && !system && file[0] != '<' && file.find("hn_probe_") == std::string::npos) main = file;
            continue;
        }
        const int here = line++;
        if (system || main.empty() || file[0] == '<' || file.find("hn_probe_") != std::string::npos) continue;
        if (!text.empty() && text[0] == '#') continue;  // `#define` (kept by -dD), `#pragma`
        out += text + "\n";
        lines.push_back(file == main ? here : 0);
    }
    return out;
}

// preprocessed-text noise the parser skips, and builtins it knows by C name
void plainSpelling(std::string& s) {
    auto word = [](char c) { return std::isalnum((unsigned char)c) || c == '_'; };
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '"' || s[i] == '\'') {  // literals stay as they are
            const char quote = s[i];
            out += s[i++];
            while (i < s.size() && s[i] != quote && s[i] != '\n') {
                if (s[i] == '\\' && i + 1 < s.size()) out += s[i++];
                out += s[i++];
            }
            if (i < s.size()) out += s[i++];
            continue;
        }
        if (!word(s[i])) { out += s[i++]; continue; }
        size_t j = i;
        while (j < s.size() && word(s[j])) j++;
        const std::string w = s.substr(i, j - i);
        i = j;
        if (w == "__extension__" || w == "__inline__" || w == "__inline" || w == "__forceinline" || w == "__restrict" ||
            w == "__restrict__" || w == "__cdecl" || w == "__stdcall")
            continue;
        if (w == "__attribute__" || w == "__declspec") {
            int depth = 0;
            while (i < s.size()) {
                const char c = s[i++];
                if (c == '(') depth++;
                else if (c == ')' && !--depth) break;
                else if (c == '\n') out += c;
            }
            continue;
        }
        out += w == "__builtin_va_arg" ? "va_arg" : w == "__builtin_offsetof" ? "offsetof" : w;
    }
    s = std::move(out);
}

// Reads a .c file and checks its memory. Throws, or returns false with `why`, where hn cannot read it.
bool memoryOf(Program prog, std::vector<Diag>& found, Diag& why) {
    prog.plainC = true;
    for (const Diag& d : check(prog))
        if (d.error) { why = d; return false; }
    for (const Diag& d : borrowCheck(prog))  // its errors are about owned<T> and slices, which C has not
        if (!d.error) found.push_back(d);
    return true;
}

}  // namespace

bool compileHn(const std::string& in, const std::string& source, bool unchecked, bool lines,
               const std::vector<std::string>& defines, const std::vector<std::string>& flags, bool linksC, bool strict, bool emitCpp,
               std::string& c, CNeeds& needs, std::string* header) {
    Program prog;
    std::vector<std::string> files;  // the .hn files of the program: `in`, then what it uses
    std::vector<Diag> found;
    ExtraIncludes extra;  // headers hn adds because the program uses what they declare
    std::vector<AutoAdded> added;
    AutoIncludes autoInclude(flags);
    std::map<std::string, std::string> seen;  // what `cc -E` said, by probe and folders
    // undeclared names may come from a std header: reload with it, a few tries max
    // (a name seen only once the first ones are known).
    for (int pass = 0;; pass++) {
        files.clear();
        try {
            prog = load(in, source, files, [&flags, &seen](const std::string& probe, const std::vector<std::string>& dirs) {
                std::string key = probe;  // the same headers on every pass: the C compiler reads them once
                for (const std::string& d : dirs) key += '\0' + d;
                auto it = seen.find(key);
                if (it == seen.end()) it = seen.emplace(key, preprocess(probe, dirs, flags)).first;
                return it->second;
            }, extra, emitCpp);
        } catch (const CompileError& e) {
            printDiag(files[(size_t)e.loc.file], e.loc, true, e.msg);
            return false;
        }
        prog.headerMacros.insert(defines.begin(), defines.end());  // known as macros of a header are
        needs = {prog.needsC23 && !prog.cpp, prog.usesEmbed, prog.cpp};
        prog.linksC = linksC || emitCpp;  // C++ output of a C program keeps the C ABI
        found = check(prog);
        found.insert(found.begin(), prog.warnings.begin(), prog.warnings.end());
        if (pass == 3 || !autoInclude.add(prog.missing, extra, added)) break;
    }
    for (const AutoAdded& a : added)
        printDiag(files[(size_t)a.at.file], a.at, false,
                  "'" + a.name + "' is from " + a.header + ": hn added it, you can write `#include " + a.header + "` in this file");

    if (emitCpp && prog.needsC23) {
        std::cerr << in << ": uses C23 (one-argument va_start, unreachable, ...), which C++ does not have: drop --emit=c++\n";
        return false;
    }
    bool failed = false;
    auto report = [&](const std::vector<Diag>& diags) {
        for (auto& d : diags) {
            printDiag(files[(size_t)d.loc.file], d.loc, d.error, d.msg);
            failed |= d.error;
        }
    };
    report(found);
    if (failed) return false;
    std::vector<Diag> memory = borrowCheck(prog);  // needs the types sema filled in
    if (strict)
        for (Diag& d : memory) d.error = true;
    report(memory);
    if (failed) return false;

    std::vector<std::string> linePaths;
    if (lines)
        for (const std::string& file : files) linePaths.push_back(cPath(file));
    try {
        c = emitC(prog, fs::path(in).filename().string(), unchecked, linePaths);
        if (header) {
            std::string guard = "HN_" + fs::path(in).stem().string() + "_H";
            for (char& ch : guard) ch = std::isalnum((unsigned char)ch) ? (char)std::toupper((unsigned char)ch) : '_';
            *header = emitHeader(prog, guard);
        }
    } catch (const CompileError& e) {  // a support file of the lib is missing
        printDiag(in, e.loc, true, e.msg);
        return false;
    }
    if (colored()) {  // under the 📦 notes; after emit, which knows the lib functions used and so their .h
        std::set<std::string> copied;  // a lib .h: keyed "lib:" + its name, so the table says it is the origin
        for (const Builtin& b : prog.builtins)
            if (prog.usedBuiltins.count(&b) && copied.insert(b.support).second)
                seen.emplace("lib:" + b.supportFile, preprocess(b.support, {}, flags));
        packageTable(files, prog.imports, added, seen);
    }
    return true;
}

// Where hn cannot read the file as written, it reads what the preprocessor makes of it; where it cannot read that
// either, it says so and leaves it to the C compiler.
bool checkC(const std::string& path, const std::string& text, const std::vector<std::string>& flags, bool strict) {
    const std::string dir = fs::path(path).parent_path().string();
    std::vector<Diag> found;
    Diag why{true, {}, ""};
    bool read = false;
    try {
        read = memoryOf(parse(lex(text), dir), found, why);
    } catch (const CompileError& e) {
        why = {true, e.loc, e.msg};
    } catch (const std::exception& e) {
        why = {true, {}, e.what()};
    }
    if (!read) {
        try {
            const std::string full = preprocess("#include \"" + fs::absolute(path).generic_string() + "\"\n", {dir}, flags);
            std::vector<int> lines;
            std::string own = ownLines(full, lines);
            plainSpelling(own);
            if (!own.empty()) {
                std::vector<Token> tokens = lex(own);
                for (Token& t : tokens)
                    t.loc.line = t.loc.line > 0 && (size_t)t.loc.line <= lines.size() ? lines[(size_t)t.loc.line - 1] : 0;
                const CHeaders headers([full] { return readDeclarations(full); });
                resetTypeNames();
                ParseSession session;
                session.headerTypes = &headers;
                Program prog = parse(tokens, dir, session);
                prog.cheaders = headers;
                Diag again{true, {}, ""};
                found.clear();
                read = memoryOf(std::move(prog), found, again);
            }
        } catch (const CompileError&) {  // the first reason is the one to tell
        } catch (const std::exception&) {
        }
    }
    if (!read) {
        printDiag(path, why.loc, false,
                  "memory not checked in this file, hn cannot read this part (it is compiled as written): " + why.msg);
        return true;
    }
    bool clean = true;
    for (const Diag& d : found) {
        if (!d.loc.line) continue;  // inside a header
        printDiag(path, d.loc, strict, d.msg);
        clean &= !strict;
    }
    return clean;
}

}  // namespace hn
