#pragma once
#include <string>

namespace hn {

// `file`: index into the list of .hn files of the build (0 = the one named on the command line).
struct Loc { int line = 0, col = 0, file = 0; };

// Thrown by lexer/parser on the first syntax error.
struct CompileError { Loc loc; std::string msg; };

// Collected by sema (errors and warnings).
struct Diag { bool error; Loc loc; std::string msg; };

}  // namespace hn
