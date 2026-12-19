#pragma once
#include <string>
#include <vector>

#include "../parser/ast.hpp"

namespace hn {

// Emits C for a checked program. `sourceName` is only used in the header comment. `linePaths` (indexed by Loc::file)
// asks for `#line` directives.
std::string emitC(const Program& prog, const std::string& sourceName, bool unchecked,
                  const std::vector<std::string>& linePaths = {});

// The C header of the `export "C"` functions: the includes and the types their signatures need, the prototypes in
// `extern "C"` for C++ readers. `guard` names the include guard.
std::string emitHeader(const Program& prog, const std::string& guard);

}  // namespace hn
