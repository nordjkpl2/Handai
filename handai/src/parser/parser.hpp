#pragma once
#include <set>
#include <string>
#include <vector>

#include "ast.hpp"
#include "../lexer/lexer.hpp"

namespace hn {

// parse state shared across a build's files (type names too, see resetTypeNames)
struct ParseSession {
    std::set<std::string> headers;  // local headers already read
    std::set<std::string> macros;   // names given by #define
    int anon = 0;                   // numbers the anonymous structs
    int guards = 0;                 // numbers the #if markers
    bool module = false;            // the file is brought in by `using`: it is never a script
    const CHeaders* headerTypes = nullptr;  // asked only where a header typedef changes how something is read
    bool cpp = false;                       // C++ program: see module/cpp_templates.hpp
    bool copyUnread = false;                // C: what hn cannot read goes to the C compiler as written (C++ always)
    const std::string* text = nullptr;      // the file's source, to copy what is not read
};

// Throws CompileError on the first syntax error. `dir`: where `#include "x.h"` files are looked for.
// A file on its own:
Program parse(const std::vector<Token>& tokens, const std::string& dir = "");
// One file of several, after the files it uses:
Program parse(const std::vector<Token>& tokens, const std::string& dir, ParseSession& session);
// pre-register a file's tags so files can use each other
void declareTags(const std::vector<Token>& tokens);

}  // namespace hn
