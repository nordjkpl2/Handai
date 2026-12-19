#pragma once
// Reading the headers of a program, so that hn knows the names and types they give.
#include <functional>
#include <string>
#include <vector>

#include "../parser/ast.hpp"

namespace hn {

// Runs the C compiler's preprocessor with `-dD` on a file with the text `probe`, looking for "x.h" in `dirs`.
// Given by the driver, which knows the compiler and its flags. Empty output: nothing is known.
using Preprocessor = std::function<std::string(const std::string& probe, const std::vector<std::string>& dirs)>;

// Reads preprocessed C. Tolerant: a declaration it cannot read is skipped.
CDecls readDeclarations(const std::string& preprocessed);

}  // namespace hn
