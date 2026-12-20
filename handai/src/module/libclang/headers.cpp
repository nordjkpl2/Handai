#include "headers.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "loader.hpp"

namespace fs = std::filesystem;

namespace hn {

namespace {

fs::path cacheDir() {
    const char* base = nullptr;
#ifdef _WIN32
    base = std::getenv("LOCALAPPDATA");
#else
    base = std::getenv("XDG_CACHE_HOME");
    if (!base || !*base) {
        if (const char* home = std::getenv("HOME")) return fs::path(home) / ".cache/hn/cpp";
    }
#endif
    return base && *base ? fs::path(base) / "hn/cpp" : fs::temp_directory_path() / "hn-cpp";
}

// FNV-1a 64: a file name, not a security boundary.
std::string hashOf(const std::string& s) {
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    std::ostringstream o;
    o << std::hex << h;
    return o.str();
}

long long mtime(const std::string& file) {
    std::error_code ec;
    auto t = fs::last_write_time(file, ec);
    return ec ? -1 : static_cast<long long>(t.time_since_epoch().count());
}

std::string text(const LibClang& c, CXString s) {
    std::string out = c.clang_getCString(s) ? c.clang_getCString(s) : "";
    c.clang_disposeString(s);
    return out;
}

struct Walk {
    const LibClang& c;
    CppDecls& out;
    std::string prefix;
};

CXChildVisitResult visit(CXCursor cur, CXCursor, CXClientData data) {
    Walk& w = *static_cast<Walk*>(data);
    const LibClang& c = w.c;
    CXCursorKind kind = c.clang_getCursorKind(cur);
    std::string name = text(c, c.clang_getCursorSpelling(cur));
    if (kind == CXCursor_LinkageSpec) return CXChildVisit_Recurse;  // extern "C" { }
    if (kind == CXCursor_Namespace) {
        if (name.empty()) return CXChildVisit_Recurse;  // anonymous: its names belong to the parent
        Walk inner{c, w.out, w.prefix};
        if (!c.clang_Cursor_isInlineNamespace(cur)) {
            inner.prefix += name + "::";
            w.out.namespaces.insert(w.prefix + name);
        }
        c.clang_visitChildren(cur, visit, &inner);
        return CXChildVisit_Continue;
    }
    if (name.empty()) return CXChildVisit_Continue;
    std::string full = w.prefix + name;
    switch (kind) {
        case CXCursor_ClassTemplate:
        case CXCursor_TypeAliasTemplateDecl: w.out.templates.insert(full); [[fallthrough]];
        case CXCursor_StructDecl:
        case CXCursor_ClassDecl:
        case CXCursor_UnionDecl:
        case CXCursor_EnumDecl:
        case CXCursor_TypedefDecl:
        case CXCursor_TypeAliasDecl: w.out.types.insert(full); break;
        case CXCursor_FunctionTemplate: w.out.templates.insert(full); [[fallthrough]];
        case CXCursor_FunctionDecl: w.out.functions.insert(full); break;
        default: break;
    }
    return CXChildVisit_Continue;  // members wait for sema's need (front A: methods, this const, references)
}

struct Inclusions {
    const LibClang& c;
    std::vector<std::string> files;
};

void included(CXFile file, CXSourceLocation*, unsigned, CXClientData data) {
    Inclusions& in = *static_cast<Inclusions*>(data);
    in.files.push_back(text(in.c, in.c.clang_getFileName(file)));
}

// Cache file: header lines `<mtime> <path>` of every file read, a `--` line, then `<kind> <name>` lines.
bool load(const fs::path& file, CppDecls& out) {
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line) && line != "--") {
        size_t sp = line.find(' ');
        long long t = 0;
        // a damaged cache file is a miss, never a stop
        auto [end, err] = std::from_chars(line.data(), line.data() + std::min(sp, line.size()), t);
        if (sp == std::string::npos || err != std::errc() || t != mtime(line.substr(sp + 1))) return false;
    }
    if (line != "--") return false;
    while (std::getline(in, line)) {
        if (line.size() < 3) continue;
        std::string name = line.substr(2);
        switch (line[0]) {
            case 't': out.types.insert(name); break;
            case 'T': out.templates.insert(name); break;
            case 'f': out.functions.insert(name); break;
            case 'n': out.namespaces.insert(name); break;
            default: return false;
        }
    }
    return true;
}

void save(const fs::path& file, const std::vector<std::string>& read, const CppDecls& d) {
    std::ofstream o(file.string() + ".tmp");
    for (const std::string& f : read) o << mtime(f) << ' ' << f << '\n';
    o << "--\n";
    for (const std::string& n : d.types) o << "t " << n << '\n';
    for (const std::string& n : d.templates) o << "T " << n << '\n';
    for (const std::string& n : d.functions) o << "f " << n << '\n';
    for (const std::string& n : d.namespaces) o << "n " << n << '\n';
    o.close();
    std::error_code ec;
    fs::rename(file.string() + ".tmp", file, ec);  // whole or absent: two builds at once never read half a file
}

}  // namespace

bool readCppHeaders(const std::vector<std::string>& includes, const std::vector<std::string>& dirs,
                    const std::vector<std::string>& flags, CppDecls& out, std::string& error) {
    const LibClang* c = libclang();
    if (!c) return false;
    std::string probe;
    for (const std::string& inc : includes) probe += "#include " + inc + "\n";
    std::vector<std::string> args{c->driver, "-x", "c++"};
    bool std = false;
    for (const std::string& f : flags) std = std || f.starts_with("-std=");
    if (!std) args.emplace_back("-std=c++20");
    for (const std::string& d : dirs) args.push_back("-I" + (d.empty() ? std::string(".") : d));
    args.insert(args.end(), flags.begin(), flags.end());

    std::string key = c->version + '\n' + probe;
    for (const std::string& a : args) key += '\n' + a;
    std::error_code ec;
    fs::path dir = cacheDir();
    fs::create_directories(dir, ec);
    fs::path cached = dir / (hashOf(key) + ".names");
    if (load(cached, out)) return true;
    out = {};

    fs::path src = dir / (hashOf(key) + ".cpp");
    std::ofstream(src) << probe;
    args.push_back(src.string());
    std::vector<const char*> argv;
    argv.reserve(args.size());
    for (const std::string& a : args) argv.push_back(a.c_str());
    CXIndex index = c->clang_createIndex(0, 0);
    CXTranslationUnit tu = nullptr;
    // Declarations only: system headers need no bodies; template bodies come when the borrow check asks for them.
    unsigned options = CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_Incomplete;
    CXErrorCode code = c->clang_parseTranslationUnit2FullArgv(index, nullptr, argv.data(), static_cast<int>(argv.size()),
                                                              nullptr, 0, options, &tu);
    bool ok = code == CXError_Success;
    if (!ok) error = "libclang could not read the C++ headers (error " + std::to_string(code) + ")";
    for (unsigned i = 0; ok && i < c->clang_getNumDiagnostics(tu); ++i) {
        CXDiagnostic d = c->clang_getDiagnostic(tu, i);
        if (c->clang_getDiagnosticSeverity(d) >= CXDiagnostic_Error) {
            ok = false;
            error = text(*c, c->clang_formatDiagnostic(d, 0));
        }
        c->clang_disposeDiagnostic(d);
    }
    if (ok) {
        Walk w{*c, out, ""};
        c->clang_visitChildren(c->clang_getTranslationUnitCursor(tu), visit, &w);
        Inclusions in{*c, {}};
        c->clang_getInclusions(tu, included, &in);
        save(cached, in.files, out);
    }
    if (tu) c->clang_disposeTranslationUnit(tu);
    c->clang_disposeIndex(index);
    return ok;
}

}  // namespace hn
