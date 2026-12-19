#pragma once
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace hn {

// The whole file, byte for byte. False if it cannot be opened.
inline bool readFile(const std::filesystem::path& path, std::string& text) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    text = ss.str();
    return true;
}

}  // namespace hn
