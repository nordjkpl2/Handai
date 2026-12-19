#include "package.hpp"

#include <algorithm>
#include <cstdlib>
#include <sstream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "../common/directive.hpp"
#include "../common/files.hpp"
#include "lib_files.hpp"

namespace fs = std::filesystem;

namespace hn {

namespace {

const std::string builtInDir = "<hn>/";  // as C compilers name `<built-in>`: no folder on disk is called this

const LibFile* builtIn(const std::string& path) {
    if (!isBuiltIn(path)) return nullptr;
    for (size_t i = 0; i < libFileCount; i++)
        if (path.compare(builtInDir.size(), std::string::npos, libFiles[i].name) == 0) return &libFiles[i];
    return nullptr;
}

fs::path compilerDir() {
    std::error_code ec;
#ifdef _WIN32
    wchar_t buf[32768];
    const DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
    return n ? fs::path(std::wstring(buf, n)).parent_path() : fs::path();
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t n = sizeof buf;
    return _NSGetExecutablePath(buf, &n) == 0 ? fs::weakly_canonical(buf, ec).parent_path() : fs::path();
#else
    return fs::read_symlink("/proc/self/exe", ec).parent_path();
#endif
}

std::vector<fs::path> libDirs() {
    std::vector<fs::path> dirs;
    if (const char* env = std::getenv("HN_LIB"); env && *env) dirs.push_back(env);
    const fs::path here = compilerDir();
    dirs.push_back(here / "lib");
    dirs.push_back(here.parent_path() / "lib");
    return dirs;
}

// split on spaces; "quoted" and `key="a b"` are one word, quotes dropped
std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> out;
    std::string w;
    bool quoted = false, any = false;
    for (size_t i = 0; i < line.size(); i++) {
        const char c = line[i];
        if (c == '"' && (!i || line[i - 1] != '\\')) {
            quoted = !quoted;
            any = true;
        } else if (!quoted && (c == ' ' || c == '\t')) {
            if (any) out.push_back(w);
            w.clear();
            any = false;
        } else {
            w += c;
            any = true;
        }
    }
    if (any) out.push_back(w);
    return out;
}

}  // namespace

bool isBuiltIn(const std::string& path) { return path.compare(0, builtInDir.size(), builtInDir) == 0; }

bool isSource(const fs::path& path) {
    std::error_code ec;
    return builtIn(path.generic_string()) || fs::is_regular_file(path, ec);
}

bool readSource(const fs::path& path, std::string& text) {
    if (const LibFile* f = builtIn(path.generic_string())) {
        text.assign(reinterpret_cast<const char*>(f->text), f->size);
        return true;
    }
    return readFile(path, text);
}

fs::path findInLib(const std::string& relative) {
    for (const fs::path& dir : libDirs()) {
        const fs::path p = (dir / relative).lexically_normal();
        if (isSource(p)) return p;
    }
    const fs::path inside = fs::path(builtInDir + relative).lexically_normal();
    return isSource(inside) ? inside : fs::path();
}

std::string libPlaces() {
    std::string out;
    for (const fs::path& dir : libDirs()) out += dir.lexically_normal().generic_string() + ", ";
    return out + "or the lib built into hn";
}

// Lib comments stay in lib/: the C written to `hn out` carries only code. Lines left blank by a comment go too.
static std::string stripComments(const std::string& s) {
    std::string out, line;
    bool hadComment = false;
    for (size_t i = 0; i < s.size(); i++) {
        const char c = s[i];
        if (c == '"' || c == '\'') {  // literal: copied as is
            line += c;
            for (i++; i < s.size() && s[i] != c && s[i] != '\n'; i++) {
                line += s[i];
                if (s[i] == '\\' && i + 1 < s.size()) line += s[++i];
            }
            if (i < s.size()) line += s[i];
            if (i < s.size() && s[i] == '\n') { out += line; line.clear(); hadComment = false; }
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i + 1 < s.size() && s[i + 1] != '\n') i++;
            hadComment = true;
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            const size_t end = s.find("*/", i + 2);
            i = end == std::string::npos ? s.size() : end + 1;
            line += ' ';
            hadComment = true;
            continue;
        }
        if (c != '\n') { line += c; continue; }
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (!line.empty() || !hadComment) out += line + '\n';
        line.clear();
        hadComment = false;
    }
    return out + line;
}

std::string supportText(const fs::path& file, Loc at) {
    std::string text;
    if (file.empty() || !readSource(file, text))
        throw CompileError{at, "a support file of the Handainan lib is missing (looked in " + libPlaces() + ")"};
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return stripComments(text);
}

std::string featureSupport(const std::string& key, Loc at) {
    const fs::path manifest = findInLib("core/features.hn");
    std::string text;
    if (manifest.empty() || !readSource(manifest, text))
        throw CompileError{at, "lib/core/features.hn is missing (looked in " + libPlaces() + ")"};
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        const std::vector<std::string> w = words(squeeze(line));
        if (w.size() < 4 || w[0] != "#pragma" || w[1] != "hn" || w[2] != "feature" || w[3] != key) continue;
        for (size_t i = 4; i < w.size(); i++)
            if (w[i].rfind("support=", 0) == 0) return supportText(manifest.parent_path() / w[i].substr(8), at);
    }
    throw CompileError{at, "lib/core/features.hn declares no feature '" + key + "'"};
}

std::vector<Builtin> readBuiltins(const fs::path& file, const std::string& source, const std::string& package) {
    std::vector<Builtin> out;
    std::istringstream in(source);
    std::string line;
    for (int n = 1; std::getline(in, line); n++) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (squeeze(line).rfind("#pragma hn ", 0) != 0) continue;
        const std::vector<std::string> w = words(squeeze(line));
        const Loc at{n, 1};
        auto bad = [&] { return CompileError{at, file.generic_string() + ": bad `#pragma hn` line: " + line}; };
        if (w.size() < 4 || (w[2] != "format" && w[2] != "refuse" && w[2] != "waits" && w[2] != "sort")) throw bad();
        if (w[2] == "waits") {  // more about a name declared above
            const auto of = std::find_if(out.begin(), out.end(), [&](const Builtin& b) { return b.name == w[3]; });
            if (of == out.end() || of->sync.empty()) throw bad();
            for (size_t i = 4; i < w.size(); i++) {
                const size_t eq = w[i].find('=');
                const std::string key = w[i].substr(0, eq);
                if (eq == std::string::npos || (key != "calls" && key != "args")) throw bad();
                std::istringstream names(w[i].substr(eq + 1));
                for (std::string name; names >> name;) (key == "calls" ? of->waitCalls : of->waitArgs).insert(name);
            }
            continue;
        }
        Builtin b;
        b.package = package;
        b.name = w[3];
        for (size_t i = 4; i < w.size(); i++) {
            const size_t eq = w[i].find('=');
            const std::string key = w[i].substr(0, eq), value = eq == std::string::npos ? "" : w[i].substr(eq + 1);
            if (w[i] == "bare") b.bare = true;
            else if (w[i] == "keeps-c") b.keepsC = true;
            else if (w[i] == "by") b.comparator = true;
            else if (key == "define") b.sorter = value;
            else if (key == "support") {
                b.support = supportText(file.parent_path() / value, at);
                b.supportFile = (fs::path("lib") / value).make_preferred().string();
            }
            else if (key == "text") b.text = value;
            else if (key == "values") b.values = value;
            else if (key == "start") b.start = value;
            else if (key == "sync") b.sync = value;
            else if (w[2] == "refuse") b.refuse = w[i];
            else throw bad();
        }
        if (w[2] == "sort" ? b.sorter.empty() || b.support.empty()
            : w[2] == "refuse" ? b.refuse.empty() : b.text.empty() || b.values.empty())
            throw bad();
        out.push_back(std::move(b));
    }
    return out;
}

}  // namespace hn
