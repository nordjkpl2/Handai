#pragma once
// What C++ headers declare, read by libclang. Compile time only: nothing of it reaches the exe.
#include <set>
#include <string>
#include <vector>

namespace hn {

// Qualified names, inline namespaces left out (`std::vector`, not `std::__1::vector`).
struct CppDecls {
    std::set<std::string> types;      // class, struct, union, enum, typedef, alias (templates too)
    std::set<std::string> templates;  // class, function and alias templates
    std::set<std::string> functions;  // free functions and function templates
    std::set<std::string> namespaces;
};

// `includes` as written (`<vector>`, `"x.hpp"`), "x" looked for in `dirs`, with the user's flags.
// Cached outside the project, keyed by libclang version, includes, dirs and flags, and dropped when any header it
// read changed. False when libclang is missing (libclangWhy()) or the headers do not parse (`error` says why).
bool readCppHeaders(const std::vector<std::string>& includes, const std::vector<std::string>& dirs,
                    const std::vector<std::string>& flags, CppDecls& out, std::string& error);

}  // namespace hn
