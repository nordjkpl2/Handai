#include "hn_include.hpp"

#include <filesystem>
#include <sstream>

namespace fs = std::filesystem;

namespace hn {

namespace {

// The quoted name of an `#include "x.hn"` line, else "".
std::string hnName(const std::string& line) {
    size_t i = line.find_first_not_of(" \t");
    if (i == std::string::npos || line[i] != '#') return "";
    i = line.find_first_not_of(" \t", i + 1);
    if (i == std::string::npos || line.compare(i, 7, "include") != 0) return "";
    const size_t q = line.find_first_not_of(" \t", i + 7);
    if (q == std::string::npos || line[q] != '"') return "";
    const size_t e = line.find('"', q + 1);
    if (e == std::string::npos) return "";
    const std::string name = line.substr(q + 1, e - q - 1);
    return fs::path(name).extension() == ".hn" ? name : "";
}

}  // namespace

std::string hnIncludeOf(const std::string& cfile, const std::string& text) {
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        const std::string name = hnName(line);
        if (!name.empty()) return (fs::path(cfile).parent_path() / name).lexically_normal().generic_string();
    }
    return "";
}

std::string withHeader(const std::string& cfile, const std::string& text, const std::string& header) {
    const std::string path = fs::absolute(cfile).generic_string();
    std::ostringstream out;
    out << "#line 1 \"" << path << "\"\n";
    std::istringstream in(text);
    int n = 0;
    for (std::string line; std::getline(in, line);) {
        n++;
        if (hnName(line).empty()) { out << line << "\n"; continue; }
        out << "#include \"" << header << "\"\n#line " << n + 1 << " \"" << path << "\"\n";
    }
    return out.str();
}

}  // namespace hn
