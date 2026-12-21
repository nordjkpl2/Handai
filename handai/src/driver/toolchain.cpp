#include "toolchain.hpp"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <random>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/wait.h>
#endif

#include "../common/diag.hpp"
#include "../common/files.hpp"
#include "compile.hpp"
#include <iostream>

namespace fs = std::filesystem;

namespace hn {

namespace {

// Is `name` an executable in a PATH folder? Asked once per name.
bool onPath(const std::string& name) {
    const char* path = std::getenv("PATH");
    if (!path) return false;
#ifdef _WIN32
    const char sep = ';';
    const std::string file = name + ".exe";
#else
    const char sep = ':';
    const std::string& file = name;
#endif
    std::string all = path;
    for (size_t a = 0, b; a <= all.size(); a = b + 1) {
        b = all.find(sep, a);
        if (b == std::string::npos) b = all.size();
        std::error_code ec;
        if (b > a && fs::is_regular_file(fs::path(all.substr(a, b - a)) / file, ec)) return true;
    }
    return false;
}

// clang is missing: say once, in yellow, which compiler hn took instead.
std::string fallback(const char* name) {
    static bool said = false;
    if (!said) {
        said = true;
        if (colored()) std::cerr << "\x1b[1;33mhn changed to gcc\x1b[0;33m (clang not found)\x1b[0m\n";
        else std::cerr << "hn changed to gcc (clang not found)\n";
    }
    return name;
}

// $CC / $CXX if set; else clang (preferred), gcc when only gcc is installed.
std::string compiler() {
    if (const char* cc = std::getenv("CC"); cc && *cc) return cc;
    static const std::string found = onPath("clang") || !onPath("gcc") ? "clang" : fallback("gcc");
    return found;
}

std::string cppCompiler() {
    if (const char* cxx = std::getenv("CXX"); cxx && *cxx) return cxx;
    static const std::string found = onPath("clang++") || !onPath("g++") ? "clang++" : fallback("g++");
    return found;
}

std::string quoteArg(const std::string& a) {
#ifdef _WIN32
    // The comma is quoted for whoever pastes .parameters into PowerShell.
    if (!a.empty() && a.find_first_of(" \t\"&|<>^(),") == std::string::npos) return a;
    // Backslashes count only before a quote (CommandLineToArgvW): there they are doubled, and so at the end.
    std::string q = "\"";
    size_t slashes = 0;
    for (char ch : a) {
        if (ch == '\\') { slashes++; q += ch; continue; }
        if (ch == '"') q.append(slashes + 1, '\\');
        slashes = 0;
        q += ch;
    }
    return q.append(slashes, '\\') + "\"";
#else
    if (!a.empty() && a.find_first_of(" \t\n\"'\\$`&|;<>()*?[]{}#~!") == std::string::npos) return a;
    std::string q = "'";
    for (char ch : a) {
        if (ch == '\'') q += "'\\''";
        else q += ch;
    }
    return q + "'";
#endif
}

// Runs `cmd` with no output. On Windows straight through CreateProcess: cmd.exe costs ~45 ms a call.
// A .bat/.cmd compiler needs cmd.exe, so it keeps the shell. `cmd` starts with compiler() (CC, unquoted, may hold
// spaces): a caller that runs cppCompiler() must pass the program to test.
int runQuiet(const std::string& cmd) {
#ifdef _WIN32
    const std::string cc = compiler();
    const std::string ext = cc.size() > 4 ? cc.substr(cc.size() - 4) : "";
    if (_stricmp(ext.c_str(), ".bat") != 0 && _stricmp(ext.c_str(), ".cmd") != 0) {
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        HANDLE nul = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        STARTUPINFOA si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = si.hStdError = nul;
        PROCESS_INFORMATION pi{};
        std::string line = cmd;  // CreateProcessA may write into it
        if (CreateProcessA(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, INFINITE);
            DWORD rc = 1;
            GetExitCodeProcess(pi.hProcess, &rc);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            CloseHandle(nul);
            return (int)rc;
        }
        CloseHandle(nul);
    }
    return shell(cmd + " >NUL 2>NUL");
#else
    return shell(cmd + " >/dev/null 2>/dev/null");
#endif
}

}  // namespace

std::string cCompiler() { return compiler(); }

int shell(const std::string& cmd) {
#ifdef _WIN32
    return std::system(("\"" + cmd + "\"").c_str());  // cmd.exe strips the outer quotes
#else
    int rc = std::system(cmd.c_str());
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : 1;
#endif
}

bool isCppFile(const std::string& path) {
    const std::string ext = fs::path(path).extension().string();
    return ext == ".cpp" || ext == ".cc" || ext == ".cxx";
}

// Dead code goes at link time (section per function + gc-sections).
// --strip-debug, not -s: keep symbol names so crashes still show where.
// -flto only with several .c files; our .hn output is one file, LTO would just slow the build.
// -fno-math-errno: sqrt & co become one instruction and loops vectorize. -fmath-errno undoes it.
// -Wl is quoted because PowerShell splits on the comma. User flags override ours.
std::string compileCommand(const std::vector<std::string>& cfiles, const std::string& exe, const std::string& source,
                           const CcOptions& extra) {
    std::string include;
    if (!source.empty()) {
        std::string dir = fs::path(source).parent_path().generic_string();
        if (dir.empty()) dir = ".";
        include = " -iquote " + quoteArg(dir);
        if (extra.embed) include += " " + quoteArg("--embed-dir=" + dir);  // `#embed` does not look in -iquote folders
    }
    bool cxx = extra.cpp;
    for (const std::string& f : cfiles) cxx |= isCppFile(f);
    bool optimise = true, strip = true, quiet = true;
    std::string flags;
    std::string cFlags, cxxFlags;  // a -std= goes to its own language
    for (const std::string& f : extra.flags) {
        if (f.starts_with("-O")) optimise = false;
        if (f.starts_with("-g") && f != "-g0") strip = false;
        if (f.starts_with("-W") && !f.starts_with("-Wl,")) quiet = false;
        const bool std = f.starts_with("-std="), ofCpp = std && f.contains("++");
        if (!std || !ofCpp) cFlags += " " + quoteArg(f);
        if (!std || ofCpp) cxxFlags += " " + quoteArg(f);
        flags += " " + quoteArg(f);
    }
    if (extra.c23 && !standardChosen(extra.flags)) flags = " -std=gnu2x" + flags;
    if (!cxxFlags.contains("-std=")) cxxFlags = " -std=c++26" + cxxFlags;  // standard C++ for any compiler; hn emits no GNU-only C++
    std::string userLibs;
    for (const std::string& l : extra.libs) userLibs += " " + quoteArg(l);
    std::string files, first;  // `first`: what must be compiled before the one command
    for (const std::string& f : cfiles) {
        if (cxx && fs::path(f).extension() == ".c") {  // C stays C: compiled apart, then linked
            const std::string object = exe + "." + fs::path(f).stem().string() + ".o";
            first += compiler() + include + " -O2 -w -ffunction-sections -fdata-sections" + cFlags + " -c " + quoteArg(f) +
                     " -o " + quoteArg(object) + " && ";
            files += " " + quoteArg(object);
        } else {
            files += " " + quoteArg(f);
        }
    }
    if (cxx) flags = cxxFlags;
#ifdef _WIN32
    const char* libs = "";
#else
    const char* libs = " -lm";  // <math.h>; the linker drops it when unused
#endif
    const char* lto = cfiles.size() > 1 ? " -flto" : "";
    const std::string cc = cxx ? cppCompiler() : compiler();
    // Unreachable code in a program of .hn only is a warning, not an error: it is valid C. Not with .c files in the
    // command: those are compiled as written. `-w` would silence it, hence -Wno-everything; gcc ignores it, keeps -w.
    const bool reach = !source.empty() && cfiles.size() == 1 && cc.contains("clang");
    std::string warnings = quiet ? (reach ? " -Wno-everything" : " -w") : "";
    // Not the loop that leaves on its first turn (`for (..) return x;`): ordinary C for "the first one".
    // Both go before the user's flags, which can turn them off or back on.
    if (reach) warnings += " -Wunreachable-code -Wno-unreachable-code-loop-increment";
    return first + cc + include + (optimise ? " -O2" : "") + warnings + lto +
           " -fno-math-errno -ffunction-sections -fdata-sections \"-Wl,--gc-sections" + (strip ? ",--strip-debug" : "") + "\"" + flags +
           " -o " + quoteArg(exe) + files + userLibs + libs;
}

std::string preprocess(const std::string& probe, const std::vector<std::string>& dirs, const std::vector<std::string>& flags,
                       bool must) {
    std::error_code ec;
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path stem = fs::temp_directory_path(ec) /
                          ("hn_probe_" + std::to_string(now) + "_" + std::to_string(std::random_device{}()));
    fs::path in = stem, out = stem;
    in += ".c";
    out += ".i";
    std::ofstream(in, std::ios::binary) << probe;
    std::string cmd = compiler() + " -E -dD -w";
    for (const std::string& d : dirs) cmd += " -iquote " + quoteArg(d.empty() ? std::string(".") : d);
    for (const std::string& f : flags) cmd += " " + quoteArg(f);
    cmd += " " + quoteArg(in.string()) + " -o " + quoteArg(out.string());
    const bool failed = runQuiet(cmd) != 0;
    if (failed && must) shell(cmd);  // again, so the user sees what the C compiler said
    std::string text;
    readFile(out, text);
    fs::remove(in, ec);
    fs::remove(out, ec);
    if (failed && must) throw CompileError{{}, "the C preprocessor could not read the headers (" + compiler() + " -E, above)"};
    return text;
}

bool isPlainC(const std::string& file, const std::vector<std::string>& flags) {
    std::string cmd = compiler() + " -w -fsyntax-only";
    for (const std::string& f : flags) cmd += " " + quoteArg(f);
    return runQuiet(cmd + " -x c " + quoteArg(file)) == 0;
}

bool standardChosen(const std::vector<std::string>& flags) {
    for (const std::string& f : flags)
        if (f.starts_with("-std=")) return true;
    return compiler().contains("-std=");
}

std::string runCommand(const std::string& exe, const std::vector<std::string>& args) {
    std::string cmd = quoteArg(exe);
    for (const std::string& a : args) cmd += " " + quoteArg(a);
    return cmd;
}

fs::path exePath(fs::path p) {
#ifdef _WIN32
    if (p.extension() != ".exe") p += ".exe";
    p.make_preferred();
#endif
    return p;
}

std::string joinCommand(const std::vector<std::string>& args) {
    if (args.size() == 1) return args[0];
    std::string cmd;
    for (const std::string& a : args) cmd += (cmd.empty() ? "" : " ") + quoteArg(a);
    return cmd;
}

std::string buildDir() {
    std::error_code ec;
    return fs::exists("build", ec) && !fs::is_directory("build", ec) ? "build-hn" : "build";
}

// Our flags for a CMake project, injected via CMAKE_PROJECT_INCLUDE so CMakeLists.txt stays untouched.
// They're directory-level, so the project's own target options come later and win on conflict.
// Same set as compileCommand. Skipped on MSVC/clang-cl.
// No -O (Release already has -O3) and no -flto (the project's IPO setup is its call).
const char* kCmakeLayer = R"(# written by hn: its optimisations under the project's own (the project's options come later and win)
if(NOT MSVC AND (CMAKE_C_COMPILER_ID MATCHES "Clang|GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU"))
  add_compile_options(
    "$<$<COMPILE_LANGUAGE:C,CXX>:-fno-math-errno>"
    "$<$<COMPILE_LANGUAGE:C,CXX>:-ffunction-sections>"
    "$<$<COMPILE_LANGUAGE:C,CXX>:-fdata-sections>")
  add_link_options(
    "$<$<LINK_LANGUAGE:C,CXX>:-Wl,--gc-sections>"
    "$<$<AND:$<LINK_LANGUAGE:C,CXX>,$<NOT:$<CONFIG:Debug,RelWithDebInfo>>>:-Wl,--strip-debug>")
endif()
)";

// Writes the layer into <build>/hn/ (git-ignored) and returns its path for CMake.
std::string writeCmakeLayer(const std::string& dir) {
    std::error_code ec;
    const fs::path folder = fs::path(dir) / "hn";
    fs::create_directories(folder, ec);
    std::string old;
    if (!readFile(folder / "hn.cmake", old) || old != kCmakeLayer) std::ofstream(folder / "hn.cmake", std::ios::binary) << kCmakeLayer;
    if (!fs::exists(folder / ".gitignore")) std::ofstream(folder / ".gitignore") << "*\n";
    return fs::absolute(folder / "hn.cmake", ec).generic_string();
}

// Configures the first time (Release, or CMake would build unoptimised), and again when the build folder was made
// without hn's layer; otherwise just builds. A reconfigure keeps what the cache already holds (generator, build type).
std::string cmakeCommand() {
    std::string dir = buildDir();
    if (dir != "build" && !fs::exists(dir + "/.gitignore")) {  // our own folder: keep it out of git
        std::error_code ec;
        fs::create_directories(dir, ec);
        std::ofstream(dir + "/.gitignore") << "*\n";
    }
    const std::string build = "cmake --build " + quoteArg(dir);
    const std::string layer = writeCmakeLayer(dir);
    const std::string cache = dir + "/CMakeCache.txt";
    std::string text;
    const bool configured = readFile(cache, text);
    if (configured && text.contains("CMAKE_PROJECT_INCLUDE:") && text.contains(layer)) return build;
    std::string configure = "cmake -S . -B " + quoteArg(dir) + " " + quoteArg("-DCMAKE_PROJECT_INCLUDE=" + layer);
    if (!configured) {
        configure += " -DCMAKE_BUILD_TYPE=Release";
#ifdef _WIN32
        if (!std::getenv("CMAKE_GENERATOR")) configure += " -G Ninja";
#endif
    }
    return configure + " && " + build;
}

}  // namespace hn
