#pragma once
#include <vector>

#include "../parser/ast.hpp"

namespace hn {

// Calls whose arguments depend on the order they run in (unspecified in C). Warnings, compile time only.
std::vector<Diag> orderChecks(const Program& prog);

}  // namespace hn
