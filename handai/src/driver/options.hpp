#pragma once
#include <string>
#include <vector>

namespace hn {

// The command line, as described at the top of main.cpp.
struct Options {
    std::string in, out;              // `in`: the .hn input, if any
    std::vector<std::string> cfiles;  // .c inputs
    bool build = false, run = false, outDir = false, direct = false, unchecked = false, strict = false, emitCpp = false, help = false, time = false;
    bool asm_ = false;  // --emit=asm: the C compiler's assembly of the .hn, nothing linked
    bool bits_ = false;  // --emit=binary: the built exe as text, 0s and 1s
    std::vector<std::string> command;  // 'direct': the user's own command
    std::vector<std::string> flags;    // for the C compiler, before the files: -I, -D, -std=, -O3, -g, ...
    std::vector<std::string> libs;     // for the linker, after the files: -L, -l
    std::vector<std::string> defines;  // the names given with -D, so hn knows them too
    std::vector<std::string> args;     // 'run': after `--`, for the program
};

int parseOptions(int argc, char** argv, Options& o);  // 0, or the exit code after saying what is wrong
void loadProjectFlags(Options& o);                    // compile_flags.txt of the current folder, before the command line's

}  // namespace hn
