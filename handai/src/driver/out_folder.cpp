#include "out_folder.hpp"

#include <fstream>
#include <iostream>

#include "../common/files.hpp"
#include "toolchain.hpp"

namespace fs = std::filesystem;

namespace hn {

namespace {

// skip identical writes so ninja doesn't rebuild
bool writeIfChanged(const fs::path& path, const std::string& text) {
    std::string old;
    if (readFile(path, old) && old == text) return true;
    std::ofstream f(path, std::ios::binary);
    f << text << std::flush;
    return bool(f);
}

}  // namespace

fs::path outCFile(const std::string& in, bool cpp) {
    fs::path cfile = fs::path(buildDir()) / "hn" / fs::path(in).stem();
    cfile += cpp ? ".cpp" : ".c";
    return cfile;
}

int writeOutDir(const std::string& in, bool cpp, const std::string& c, const std::string& command) {
    fs::path cfile = outCFile(in, cpp), dir = cfile.parent_path();
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (!in.empty()) fs::remove(outCFile(in, !cpp), ec);  // the C (or C++) of an earlier build: a CMakeLists.txt globbing build/hn/ would take both
    std::string tool = command.substr(0, command.find(' '));
    if (!writeIfChanged(dir / ".gitignore", "*\n") || (!in.empty() && !writeIfChanged(cfile, c)) ||
        !writeIfChanged(dir / ".parameters", "// compilation code using " + tool + "\n" + command + "\n")) {
        std::cerr << "hn: cannot write to " << dir.generic_string() << "\n";
        return 1;
    }
    std::cerr << "wrote " << (in.empty() ? "" : cfile.generic_string() + " and ") << (dir / ".parameters").generic_string() << "\n";
    return 0;
}

}  // namespace hn
