#pragma once
// `hn out` / `hn direct`: build/hn/ holds <stem>.c (only for a .hn input), .parameters (the compile command) and a
// .gitignore that hides the whole folder.
#include <filesystem>
#include <string>

namespace hn {

std::filesystem::path outCFile(const std::string& in, bool cpp);
int writeOutDir(const std::string& in, bool cpp, const std::string& c, const std::string& command);  // 0 = written

}  // namespace hn
