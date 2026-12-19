#pragma once
// The type of each object-like macro of a header (`#define EOF (-1)`, `#define stdin (&__iob[0])`), from what the
// declarations already read tell about the names it uses.
#include <map>
#include <string>

#include "../headers.hpp"

namespace hn {

// `bodies`: name -> text after the name. Fills d.macros; a type left empty is one the reader cannot tell.
void typeMacros(CDecls& d, std::map<std::string, std::string> bodies);

}  // namespace hn
