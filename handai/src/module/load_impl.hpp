#pragma once
// The parts of loading a program that live apart from load.cpp (the flow): where files are, one-namespace checks,
// the order of types, the C23 test. Each is a free function or small struct in its own .cpp of this folder.
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../lexer/lexer.hpp"
#include "../parser/parser.hpp"

namespace hn {

struct Source {
    std::vector<Token> tokens;
    std::filesystem::path dir;
    std::string package;  // the library it belongs to; empty = the user's file
    std::string text;     // user files only: reread if an automatic name is the program's own
    std::set<std::string> own;  // automatic names the file defines itself
};

// cpp_headers.cpp: names from the C++ headers the user's files include, by libclang; one warning when it cannot
void cppHeaderNames(const std::vector<Source>& sources, const std::vector<std::string>& flags, std::set<std::string>& types, std::set<std::string>& templates,
                    std::vector<Diag>& warnings);

// paths.cpp
std::filesystem::path resolve(const std::filesystem::path& dir, const std::string& quoted, Loc at);  // the file of a `using "x.hn"`
std::string packageName(const std::string& written);                                                  // "std.hn" -> "std"
void rebaseQuoted(std::string& text, const std::filesystem::path& from, const std::filesystem::path& root);

// same_names.cpp: with one namespace, two files must not mean different things by one name.
struct Names {
    std::map<std::string, std::pair<std::string, int>> macros;  // name -> its line, the file
    std::map<std::string, int> globals;                         // name -> the file

    void add(const Program& p, int file, const std::vector<std::string>& files);
};

// c23.cpp: does the program use C23 where the C compiler's default standard refuses it?
bool usesC23(const std::vector<Source>& sources);

// type_order.cpp: types in an order C accepts, after files that use each other were joined.
std::vector<StmtP> orderTypes(std::vector<StmtP>& types);

}  // namespace hn
