#pragma once
#include <map>
#include <string>
#include <vector>

#include "../parser/ast.hpp"
#include "headers.hpp"

namespace hn {

// Loads the main .hn and everything it pulls in with `using "x.hn"` into one Program, dependencies first.
// `files` gets the paths by Loc::file, filled as we go so it's valid even on a CompileError.
// `preprocess` reads the headers. `extra`: headers we add ourselves (see driver/autoinclude.hpp).
using ExtraIncludes = std::map<int, std::vector<std::string>>;
Program load(const std::string& root, const std::string& source, std::vector<std::string>& files,
             const Preprocessor& preprocess = {}, const ExtraIncludes& extra = {}, bool emitCpp = false,  // emitCpp: C++ output even for plain C
             const std::vector<std::string>& flags = {});  // the user's compiler flags, for the C++ headers

}  // namespace hn
