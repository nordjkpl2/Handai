#pragma once
// Pay for use: of the files that come from a library, only what the program reaches goes on to the checks and the C.
#include <vector>

#include "../parser/ast.hpp"

namespace hn {

// `parts`: one Program per file. A part whose `package` is empty belongs to the user and is kept whole.
// Throws CompileError if a library needs a name that the user's own code redefines.
void pruneLibraries(std::vector<Program>& parts, const std::vector<std::string>& package);

}  // namespace hn
