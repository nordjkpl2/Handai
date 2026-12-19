#pragma once
// Not a C++ parser. We just glue qualified/template names into one word so `std::vector<int> v`
// parses like `FILE* f`. Anything else goes to the C++ compiler untouched.
#include <set>
#include <string>
#include <vector>

#include "../lexer/lexer.hpp"

namespace hn {

bool looksCpp(const std::vector<Token>& tokens);  // something that only C++ has

// The names the file gives to classes and templates.
void cppNames(const std::vector<Token>& tokens, std::set<std::string>& types, std::set<std::string>& templates);

// `a::b<T>::c` -> one name.
void joinCppNames(std::vector<Token>& tokens, const std::set<std::string>& types, const std::set<std::string>& templates);

bool cppHeader(const std::string& include);  // `#include <vector>`, "x.hpp"

}  // namespace hn
