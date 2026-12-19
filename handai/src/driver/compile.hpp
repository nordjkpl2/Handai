#pragma once
#include <string>
#include <vector>

namespace hn {

// What the C written from a program asks of the C compiler.
struct CNeeds {
    bool c23 = false;    // it uses C23
    bool embed = false;  // it has `#embed`
    bool cpp = false;    // it is C++
};

// One .hn program -> one C file in `c`. Prints messages, false on failure.
// lines: emit #line so errors point at the .hn. flags: read headers like the real build. strict: warnings are errors.
bool compileHn(const std::string& in, const std::string& source, bool unchecked, bool lines,
               const std::vector<std::string>& defines, const std::vector<std::string>& flags, bool linksC, bool strict, bool emitCpp,
               std::string& c, CNeeds& needs, std::string* header = nullptr);  // header: also the .h of the exports

// Memory warnings for a .c file, which is compiled as written either way. False: `strict`, and there were some.
bool checkC(const std::string& path, const std::string& text, const std::vector<std::string>& flags, bool strict);

// stderr is a terminal that takes colors (not NO_COLOR).
bool colored();

}  // namespace hn
