#pragma once
#include <vector>

#include "../parser/ast.hpp"

namespace hn {

// Warns about checks the optimizer may throw away:
//  - `x + 100 < x` on signed int (overflow is UB)
//  - null test on p after p was already dereferenced
//  - `u < 0` / `u >= 0` on unsigned
//  - `x > 20` when we already left on `x > 10`
// Only for plain locals/params nothing else can touch.
std::vector<Diag> deadChecks(const Program& prog);

}  // namespace hn
