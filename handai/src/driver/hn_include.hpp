#pragma once
// `#include "x.hn"` in a .c/.cpp: the .hn joins the build and the include gets its generated C header.
#include <string>

namespace hn {

// The .hn a C/C++ text includes (as written, resolved from the file's folder), or "".
std::string hnIncludeOf(const std::string& cfile, const std::string& text);

// `text` with that include pointing at `header`; `#line` keeps the C compiler's messages on `cfile`.
std::string withHeader(const std::string& cfile, const std::string& text, const std::string& header);

}  // namespace hn
