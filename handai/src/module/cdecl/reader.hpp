#pragma once
// The reader of C declarations over the tokens of a preprocessed header: fills `d` with functions, variables,
// typedefs and structs. A declaration it cannot follow is skipped.
#include <vector>

#include "../headers.hpp"
#include "tokens.hpp"

namespace hn {

void readCode(std::vector<Tok> tokens, CDecls& d);

}  // namespace hn
