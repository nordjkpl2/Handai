#pragma once
// `using <name>` = lib/name.hn. lib/ is baked into hn, but a lib/ on disk wins: HN_LIB, then next to hn
// or one folder up (so editing lib/ here needs no rebuild).
#include <filesystem>
#include <string>
#include <vector>

#include "../parser/ast.hpp"

namespace hn {

std::filesystem::path findInLib(const std::string& relative);  // empty if no lib has it
std::string libPlaces();                                        // for the message when it is not found

// is_regular_file/readFile that also see embedded `<hn>` paths
bool isSource(const std::filesystem::path& path);
bool readSource(const std::filesystem::path& path, std::string& text);
bool isBuiltIn(const std::string& path);

// C support code that is copied into a program. Throws CompileError if it is missing.
std::string supportText(const std::filesystem::path& file, Loc at);

// C support of a language feature (slice, owned, any, par, cpp): the file that lib/core/features.hn declares for `key`.
std::string featureSupport(const std::string& key, Loc at);

// The `#pragma hn` declarations of a package file (the format is described in lib/std.hn).
std::vector<Builtin> readBuiltins(const std::filesystem::path& file, const std::string& source, const std::string& package);

}  // namespace hn
