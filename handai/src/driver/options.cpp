#include "options.hpp"

#include <filesystem>
#include <iostream>
#include <sstream>

#include "../common/files.hpp"
#include "help.hpp"
#include "toolchain.hpp"

namespace fs = std::filesystem;

namespace hn {

namespace {

const char* const kUsage = "usage: hn build|run [options] [-o app] [file.hn] [file.c|file.cpp...]\n"
                           "       hn run [options] [file.hn] -- [arguments of the program...]\n"
                           "       hn out [options] [--emit=asm|binary] [file.hn] [file.c...]\n"
                           "       hn direct [--unchecked] [--strict] [--time] [--emit=c++] [file.hn] [file.c...] [command...]\n"
                           "       hn [--unchecked] [--strict] [--time] [--emit=c++|asm|binary] [-o out.c] file.hn\n"
                           "       hn file.hn -o file.h  C/C++ header of its export \"C\" functions\n"
                           "       hn ? | help\n";

const char* const kOptions = "options:\n"
                             "  --unchecked                  no slice bounds checks, no out-of-memory check\n"
                             "  --strict                     memory warnings are errors\n"
                             "  --time                       print how long hn and the C compiler took\n"
                             "  --emit=c++                   write C++ even for a plain C program (default --emit=c: C unless it has C++)\n"
                             "  --emit=asm                   write the assembly of file.hn (file.s, or -o), with the build's -O and flags\n"
                             "  --emit=binary                write the built exe as 0s and 1s (file.bits.txt, or -o): offset, then 8 bytes a line\n"
                             "  -I dir  -D name[=value]  -U name  -L dir  -l lib\n"
                             "  -std=...  -O0..-O3  -g  -m...  -f...  -W...  -pthread  -static\n"
                             "                               passed to the C compiler ($CC, default clang; C++: $CXX, clang++)\n";

bool hasHnFile() {
    for (auto& e : fs::directory_iterator("."))
        if (e.path().extension() == ".hn" && e.is_regular_file()) return true;
    return false;
}

std::string findSource() {
    if (fs::exists("main.hn")) return "main.hn";
    std::string found;
    int n = 0;
    for (auto& e : fs::directory_iterator("."))
        if (e.path().extension() == ".hn" && e.is_regular_file()) { found = e.path().filename().string(); n++; }
    if (n == 1) return found;
    std::cerr << (n ? "hn: several .hn files here, name one (or add main.hn)\n" : "hn: no .hn file in this folder\n");
    return "";
}

// In 'direct': is this one of hn's inputs, or does the user's command start here? A whole command line passed as
// one argument may also end in ".c", but it has spaces and is not a file.
bool isInput(const std::string& a) {
    const fs::path ext = fs::path(a).extension();
    return (ext == ".hn" || ext == ".c" || isCppFile(a)) && (a.find(' ') == std::string::npos || fs::exists(a));
}

bool addInput(Options& o, const std::string& a) {
    if (fs::path(a).extension() == ".c" || isCppFile(a)) {
        o.cfiles.push_back(a);
    } else if (o.in.empty()) {
        o.in = a;
    } else {
        std::cerr << "hn: name one .hn file (" << o.in << ", " << a << "): it brings in the others with `using \"file.hn\"`;"
                     " .c and .cpp files can be added freely\n";
        return false;
    }
    return true;
}

// C compiler option, passed through. Advances `i` past a separate value (`-I dir`)
bool compilerFlag(Options& o, int argc, char** argv, int& i) {
    std::string a = argv[i];
    if (a.size() < 2 || a[0] != '-') return false;
    if (a == "-pthread" || a == "-static" || a == "-s") {
        o.flags.push_back(a);
        return true;
    }
    const char kind = a[1];
    if (kind == 'I' || kind == 'D' || kind == 'U' || kind == 'L' || kind == 'l') {
        if (a.size() == 2) {
            if (i + 1 >= argc) return false;
            a += argv[++i];
        }
        if (kind == 'D') o.defines.push_back(a.substr(2, a.find_first_of("=(", 2) - 2));
        (kind == 'L' || kind == 'l' ? o.libs : o.flags).push_back(a);
        return true;
    }
    if (a.rfind("-std=", 0) != 0 && kind != 'O' && kind != 'g' && kind != 'm' && kind != 'f' && kind != 'W') return false;
    o.flags.push_back(a);
    return true;
}

}  // namespace

// compile_flags.txt is what the IDE (clangd) already reads, so the build sees the same headers.
// Only flags hn knows are used; the command line comes after and wins.
void loadProjectFlags(Options& o) {
    std::string text;
    if (!readFile("compile_flags.txt", text)) return;
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        const size_t b = line.find_first_not_of(" \t\r"), e = line.find_last_not_of(" \t\r");
        if (b != std::string::npos) lines.push_back(line.substr(b, e - b + 1));
    }
    std::vector<char*> argv;
    for (std::string& l : lines) argv.push_back(l.data());
    Options p;
    for (int i = 0; i < static_cast<int>(argv.size()); i++) compilerFlag(p, static_cast<int>(argv.size()), argv.data(), i);
    o.flags.insert(o.flags.begin(), p.flags.begin(), p.flags.end());
    o.libs.insert(o.libs.begin(), p.libs.begin(), p.libs.end());
    o.defines.insert(o.defines.begin(), p.defines.begin(), p.defines.end());
}

int parseOptions(int argc, char** argv, Options& o) {
    int first = 1;
    const std::string verb = argc > 1 ? argv[1] : "";
    if (verb == "?" || verb == "help") {
        printCommands();
        o.help = true;
        return 0;
    }
    if (verb == "--help" || verb == "-h") {
        std::cout << kUsage << kOptions;
        o.help = true;
        return 0;
    }
    o.build = verb == "build";
    o.run = verb == "run";
    o.outDir = verb == "out";
    o.direct = verb == "direct";
    if (o.build || o.run || o.outDir) first = 2;
    if (o.direct) {
        for (first = 2; first < argc; first++) {  // hn's own arguments; the rest is the command
            std::string a = argv[first];
            if (a == "--emit=cplusplus") a = "--emit=c++";
            else if (a == "--emit=assembly") a = "--emit=asm";
            if (a == "--unchecked") o.unchecked = true;
            else if (a == "--strict") o.strict = true;
            else if (a == "--time") o.time = true;
            else if (a == "--emit=c++" || a == "--emit=c") o.emitCpp = a == "--emit=c++";
            else if (compilerFlag(o, argc, argv, first)) continue;
            else if (!isInput(a)) break;
            else if (!addInput(o, a)) return 2;
        }
        o.command.assign(argv + first, argv + argc);
        first = argc;
        if (o.command.empty() && !fs::exists("CMakeLists.txt")) {
            std::cerr << "hn: 'direct' needs a command (or a CMakeLists.txt here), e.g.\n"
                         "    hn direct clang -O3 build/hn/main.c -o main.exe\n";
            return 2;
        }
    }
    for (int i = first; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--emit=cplusplus") a = "--emit=c++";
        else if (a == "--emit=assembly") a = "--emit=asm";
        if (a == "--unchecked") o.unchecked = true;
        else if (a == "--strict") o.strict = true;
        else if (a == "--time") o.time = true;
        else if (a == "--emit=c++" || a == "--emit=c") o.emitCpp = a == "--emit=c++";
        else if (a == "--emit=asm") o.asm_ = true;
        else if (a == "--emit=binary") o.bits_ = true;
        else if (a == "--" && o.run) { o.args.assign(argv + i + 1, argv + argc); break; }
        else if (a == "-o" && i + 1 < argc) o.out = argv[++i];
        else if (compilerFlag(o, argc, argv, i)) continue;
        else if (!a.empty() && a[0] == '-') { std::cerr << "hn: unknown option " << a << " (see hn --help)\n"; return 2; }
        else if (!addInput(o, a)) return 2;
    }
    if (o.outDir && !o.out.empty()) { std::cerr << "hn: 'out' always writes to build/hn/, drop -o\n"; return 2; }
    if (o.in.empty() && o.cfiles.empty()) {
        if (!o.build && !o.run && !o.outDir && !o.direct) {
            std::cerr << kUsage;
            return 2;
        }
        if (o.direct && !hasHnFile()) return 0;  // nothing to translate: 'direct' only runs the command (or CMake)
        o.in = findSource();
        if (o.in.empty()) return 2;
    }
    return 0;
}

}  // namespace hn
