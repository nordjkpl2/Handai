// Where the files of a program are: the file a `using "x.hn"` means, package names, and local headers seen from the root.
#include "load_impl.hpp"

#include <filesystem>

#include "package.hpp"

namespace fs = std::filesystem;

namespace hn {

// `"name"` written in a `using` of a file in `dir`: the file it means, looked for as C does with `#include "..."`.
fs::path resolve(const fs::path& dir, const std::string& quoted, Loc at) {
    const std::string name = quoted.substr(1, quoted.size() - 2);
    fs::path file = name;
    const std::string ext = file.extension().string();
    if (ext.empty()) file += ".hn";  // as with `<std>`: no extension means Handainan
    else if (ext == ".h" || ext == ".hpp" || ext == ".hh")
        throw CompileError{at, "'" + name + "' is a C/C++ header: use #include \"" + name + "\""};
    else if (ext == ".c")
        throw CompileError{at, "'" + name + "' is C: add it to the build (hn build main.hn " + name + ")"};
    else if (ext != ".hn") throw CompileError{at, "'using' takes .hn files, not '" + name + "'"};
    const fs::path path = (dir / file).lexically_normal();
    if (name.empty() || !isSource(path))
        throw CompileError{at, "cannot find '" + name + "' (looked for " + path.generic_string() + ")"};
    return path;
}

// "std.hn" and "std" are the same package.
std::string packageName(const std::string& written) {
    if (written.size() > 3 && written.compare(written.size() - 3, 3, ".hn") == 0) return written.substr(0, written.size() - 3);
    return written;
}

// `#include "x.h"` / `#embed "x"` in a file of another folder: the C written from the program is compiled with the
// root's folder in its search path, so the name is rewritten to be found from there.
void rebaseQuoted(std::string& text, const fs::path& from, const fs::path& root) {
    const size_t a = text.find('"'), b = a == std::string::npos ? a : text.find('"', a + 1);
    if (b == std::string::npos) return;
    const fs::path header = from / text.substr(a + 1, b - a - 1);
    std::error_code ec;
    if (!fs::is_regular_file(header, ec)) return;
    fs::path rel = fs::relative(header, root.empty() ? fs::path(".") : root, ec);
    if (ec || rel.empty()) rel = fs::absolute(header, ec);  // a lib on another drive
    if (!rel.empty()) text.replace(a + 1, b - a - 1, rel.generic_string());
}

}  // namespace hn
