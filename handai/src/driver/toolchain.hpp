#pragma once
// Talking to the shell, the C compiler and CMake.
#include <filesystem>
#include <string>
#include <vector>

namespace hn {

std::string cCompiler();  // clang, gcc or $CC
int shell(const std::string& cmd);  // the exit code

// What a build adds to the usual C compiler command.
struct CcOptions {
    std::vector<std::string> flags;  // before the files
    std::vector<std::string> libs;   // after the files
    bool c23 = false;                // the C written by hn needs it (ignored if a -std= was already given)
    bool embed = false;              // it has `#embed`
    bool cpp = false;                // the code written by hn is C++
};

bool isCppFile(const std::string& path);  // .cpp .cc .cxx

// `source` is the .hn input, if any: the C written from it lives elsewhere but includes headers from that folder.
std::string compileCommand(const std::vector<std::string>& cfiles, const std::string& exe, const std::string& source,
                           const CcOptions& extra);

// What `cc -E -dD` says about the C text `probe`, with the user's flags and "x.h" looked for in `dirs`. Whatever
// came out is returned, also when a header was not found: this only teaches hn names, the real compile reports.
std::string preprocess(const std::string& probe, const std::vector<std::string>& dirs, const std::vector<std::string>& flags,
                       bool must = false);  // must: a failure is a CompileError, else an empty text

bool isPlainC(const std::string& file, const std::vector<std::string>& flags);  // the C compiler takes it as C, whatever its extension

bool standardChosen(const std::vector<std::string>& flags);  // a -std= among them or in $CC

std::filesystem::path exePath(std::filesystem::path p);  // adds .exe on Windows

// A program and its arguments as one command line.
std::string runCommand(const std::string& exe, const std::vector<std::string>& args);

// A single argument is a whole command line; several are joined back, quoting what the shell would split.
std::string joinCommand(const std::vector<std::string>& args);

// Folder for generated files and the CMake build: "build", or "build-hn" when the project has a plain file named
// "build" (cmake and mkdir cannot create a folder over a file, and the file is the user's).
std::string buildDir();

std::string cmakeCommand();

}  // namespace hn
