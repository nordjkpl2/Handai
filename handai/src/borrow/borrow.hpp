#pragma once
#include <vector>

#include "../parser/ast.hpp"

namespace hn {

// Memory checks, after sema. Compile time only.
//  - owned<T>: no use after move, no dangling borrow; marks where each value gets freed (after last use)
//  - slices: can't outlive what they point into
//  - plain malloc/free: warnings (leak, use after free, double free); errors with `strict` (--strict)
std::vector<Diag> borrowCheck(Program& prog, bool strict = false);

}  // namespace hn
