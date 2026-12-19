#pragma once
#include <vector>

#include "../parser/ast.hpp"

namespace hn {

// Resolves names, infers variable types (`x = 5` -> `int x`), lowers print/write,
// and reports errors/warnings. Annotates the AST in place. Returns diagnostics sorted by position.
std::vector<Diag> check(Program& prog);

}  // namespace hn
