#pragma once
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "../common/diag.hpp"

namespace hn {

enum class T { Ident, Int, Float, Str, Char, Punct, Directive, Using, Eof };

struct Token {
    T k = T::Eof;
    std::string text;
    Loc loc;
    size_t at = 0, end = 0;  // where it stands in the source, for what is copied as written
    // True if this token starts a new line AND newlines are significant here
    // (outside any `(` or `[`). The parser uses it for the optional `;` rule.
    bool nl = false;
    std::vector<std::string> names;  // T::Using: `using <a>"b.hn"`: packages, and project files with their quotes
};

// The names of a package that take unquoted text (`print(hello {x})`).
using BareNames = std::function<std::vector<std::string>(const std::string& package)>;

// Names that take unquoted text without a `using` (automatic packages). What cannot be read as text stays C, so
// these never make an error.
struct SoftNames {
    std::set<std::string> names;
    std::set<std::string> own;  // out: those the file defines itself, as a function, variable or macro
};

// Throws CompileError on a lexical error. Without `bare` and `soft`, no text is unquoted.
std::vector<Token> lex(const std::string& src, const BareNames& bare = {}, SoftNames* soft = nullptr);

}  // namespace hn
