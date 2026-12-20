#include "loader.hpp"

#include <cstdlib>
#include <filesystem>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace fs = std::filesystem;

namespace hn {

namespace {

std::string why;

// The folder of `name` (a path, or a program looked up in PATH), symlinks resolved: /usr/bin/clang -> llvm-18/bin.
fs::path programDir(const std::string& name) {
    std::error_code ec;
    if (name.find_first_of("/\\") != std::string::npos) return fs::canonical(name, ec).parent_path();
    const char* path = std::getenv("PATH");
    if (!path) return {};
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
        fs::path p = fs::path(all.substr(a, b - a)) / file;
        if (b > a && fs::is_regular_file(p, ec)) return fs::canonical(p, ec).parent_path();
    }
    return {};
}

// Where libclang may be, most specific first.
std::vector<std::string> candidates() {
    std::vector<std::string> out;
    if (const char* own = std::getenv("HN_LIBCLANG"); own && *own) out.emplace_back(own);
    std::vector<fs::path> dirs;
    if (const char* cc = std::getenv("CC"); cc && *cc) dirs.push_back(programDir(cc));
    dirs.push_back(programDir("clang"));
    std::error_code ec;
    for (const fs::path& d : dirs) {
        if (d.empty()) continue;
#ifdef _WIN32
        out.push_back((d / "libclang.dll").string());
#else
        // Linux packs it as libclang.so, libclang.so.1 or libclang-18.so.18 beside ../lib or ../lib64.
        for (const char* lib : {"lib", "lib64"})
            for (const auto& e : fs::directory_iterator(d.parent_path() / lib, ec))
                if (e.path().filename().string().starts_with("libclang") &&
                    e.path().filename().string().find(".so") != std::string::npos &&
                    e.path().filename().string().find("cpp") == std::string::npos)
                    out.push_back(e.path().string());
#endif
    }
#ifndef _WIN32
    out.emplace_back("libclang.so");  // the system loader's own search
    out.emplace_back("libclang.so.1");
#endif
    return out;
}

void* open(const std::string& file) {
#ifdef _WIN32
    return LoadLibraryW(fs::path(file).wstring().c_str());
#else
    return dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}

void* symbol(void* lib, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(lib), name));
#else
    return dlsym(lib, name);
#endif
}

// All functions or none: a libclang older than what hn calls is treated as missing.
bool bind(void* lib, LibClang& c) {
    bool all = true;
#define HN_LIBCLANG_BIND(f)                                                              \
    c.f = reinterpret_cast<decltype(c.f)>(symbol(lib, #f));                             \
    if (!c.f && all) all = false, why = "libclang has no " #f " (older than hn needs)";
    HN_LIBCLANG_FUNCTIONS(HN_LIBCLANG_BIND)
#undef HN_LIBCLANG_BIND
    return all;
}

const LibClang* load() {
    static LibClang c;
    for (const std::string& file : candidates()) {
        void* lib = open(file);
        if (!lib) continue;
        if (!bind(lib, c)) return nullptr;  // the library stays loaded: harmless, once per build
        CXString v = c.clang_getClangVersion();
        c.version = c.clang_getCString(v);
        c.clang_disposeString(v);
        const char* cc = std::getenv("CC");
        fs::path dir = programDir(cc && std::string(cc).find("clang") != std::string::npos ? cc : "clang++");  // not gcc's folder
#ifdef _WIN32
        c.driver = (dir / "clang++.exe").string();
#else
        c.driver = (dir / "clang++").string();
#endif
        return &c;
    }
    why = "libclang not found beside clang (set HN_LIBCLANG to its file)";
    return nullptr;
}

}  // namespace

const LibClang* libclang() {
    static const LibClang* c = load();
    return c;
}

const std::string& libclangWhy() {
    libclang();
    return why;
}

}  // namespace hn
