// hn: the Handainan compiler driver.
//   hn build [file.hn]      build an executable named after the file, with $CC (default clang)
//   hn run [file.hn]        build to a temp file and run
//   hn out [file.hn]        write the generated C and the compile command to build/hn/ (git-ignored)
//   hn direct [file.hn] [command...]
//                           like 'out', then run your command; with no command, run CMake (needs CMakeLists.txt).
//                           With no .hn in the folder, it only runs the command (or CMake).
//   hn file.hn              emit C to stdout
//   hn file.hn -o out.c     emit C to a file
//   hn ?  (or hn help)      list the commands
// No file given: main.hn, or the only .hn in the folder.
// C compiler flags pass through (-I -D -l -std= -O -g ...). `run` hands whatever's after `--` to the program.
// One .hn max plus any .c files. Other .hn come in via `using "x.hn"`, all into one C file.
// A .c/.cpp may `#include "x.hn"`: x.hn is then the .hn, and the C compiler sees its generated header there.
// .c files go to the compiler untouched; we only read them for memory warnings.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <sstream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../common/files.hpp"
#include "../common/diag.hpp"
#include "compile.hpp"
#include "hn_include.hpp"
#include "options.hpp"
#include "out_folder.hpp"
#include "toolchain.hpp"

namespace fs = std::filesystem;
using namespace hn;

using Clock = std::chrono::steady_clock;

// --time: one purple line on stderr, compile time only.
static void printTime(const char* what, Clock::time_point from) {
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - from).count();
    if (colored()) std::cerr << "\x1b[35m";
    std::cerr << "time: " << what << " " << std::fixed << std::setprecision(1) << ms << " ms";
    std::cerr << (colored() ? "\x1b[0m\n" : "\n");
}

static bool readInput(const std::string& path, std::string& text) {
    if (readFile(path, text)) return true;
    std::cerr << "hn: cannot open " << path << "\n";
    return false;
}

// Valid C always compiles: a .hn that is only C, and that hn refuses or cannot write back, is treated as a .c file
// (memory errors become warnings).
// `why`: what stopped hn. Costs one syntax check, only when there was an error.
static bool asPlainC(const Options& o, const std::string& source, const std::string& why, bool lines, std::string& c, CNeeds& needs) {
    if (o.emitCpp || needs.cpp || !isPlainC(o.in, o.flags)) return false;
    std::cerr << "hn: " << o.in << " is plain C, compiled as written. hn stopped at: " << why << "\n";
    needs = {};
    c = (lines ? "#line 1 \"" + fs::path(o.in).generic_string() + "\"\n" : "") + source;
    return checkC(o.in, source, o.flags, o.strict);
}

int main(int argc, char** argv) {
    Options o;
    if (int rc = parseOptions(argc, argv, o)) return rc;
    if (o.help) return 0;
    // `#include "x.hn"` in a .c/.cpp: that .hn is the hn input, and its generated header replaces the include
    std::vector<bool> includesHn(o.cfiles.size());
    bool hnIncluded = false;
    for (size_t i = 0; i < o.cfiles.size(); i++) {
        std::string t;
        if (!readInput(o.cfiles[i], t)) return 2;
        const std::string hnFile = hnIncludeOf(o.cfiles[i], t);
        if (hnFile.empty()) continue;
        std::error_code ec;
        if (!o.in.empty() && fs::weakly_canonical(o.in, ec) != fs::weakly_canonical(hnFile, ec)) {
            std::cerr << "hn: " << o.cfiles[i] << " includes " << hnFile << ", but the program's .hn is " << o.in
                      << " (one .hn per program; others come in with `using`)\n";
            return 2;
        }
        o.in = hnFile;
        includesHn[i] = hnIncluded = true;
    }
    if (hnIncluded && !o.build && !o.run && !o.outDir) {
        // 'direct': your own build compiles the original .c, where a quoted include always finds the real .hn
        std::cerr << "hn: `#include \"x.hn\"` in C/C++ works with 'hn build', 'hn run' and 'hn out'"
                  << (o.direct ? "; with 'direct' write `hn x.hn -o x.h` and include x.h" : "") << "\n";
        return 2;
    }
    // 'direct' in a folder with no .hn (a plain C project with a CMakeLists.txt): nothing to write, just run it.
    if (o.direct && o.in.empty() && o.cfiles.empty()) return shell(o.command.empty() ? cmakeCommand() : joinCommand(o.command));

    const fs::path base = o.in.empty() ? o.cfiles[0] : o.in;  // names the executable
    if (o.asm_) {  // the build's command with -S: same code the exe would get
        if (o.in.empty() || !o.cfiles.empty() || o.run) { std::cerr << "hn: --emit=asm takes one .hn file\n"; return 2; }
        if (!o.outDir) {  // 'out': -S comes after the kept command is written, and the .s goes to build/hn/
            o.build = true;
            if (o.out.empty()) o.out = base.stem().string() + ".s";
            o.flags.push_back("-S");
        }
    }
    std::string bitsOut;  // --emit=binary: the exe is built in temp, then written out as text
    if (o.bits_) {
        if (o.run) { std::cerr << "hn: --emit=binary builds, it does not run\n"; return 2; }
        if (o.outDir) bitsOut = (outCFile(o.in, false).parent_path() / (base.stem().string() + ".bits.txt")).string();
        else o.build = true;
        if (!o.outDir) bitsOut = o.out.empty() ? base.stem().string() + ".bits.txt" : o.out;
        o.out = base.stem().string();
    }
    if (o.build && o.out.empty()) o.out = base.stem().string();
    const bool header = !o.out.empty() && fs::path(o.out).extension() == ".h";  // -o x.h: the C header of the exports
    const bool onlyC = o.out.empty() || header || fs::path(o.out).extension() == ".c" || isCppFile(o.out);
    bool linksC = false;  // .c files: a C++ program must call them, and be called by them, the C way
    for (const std::string& f : o.cfiles) linksC |= !isCppFile(f);
    const bool emitOnly = !o.run && !o.outDir && !o.direct && onlyC;
    if (emitOnly && o.cfiles.size() + !o.in.empty() > 1) {
        std::cerr << "hn: emitting C takes one file; use 'hn build' or 'hn out' for several\n";
        return 2;
    }
    // Where hn does not write the compiler command, only -D means something (to hn's own checks).
    if ((emitOnly || o.direct) && o.flags.size() + o.libs.size() > o.defines.size()) {
        std::cerr << "hn: C compiler options go with build, run or out"
                  << (o.direct ? " ('direct' runs your command: put them there)" : "") << "\n";
        return 2;
    }

    loadProjectFlags(o);  // after the check above: not user flags, keeps `hn file.hn` valid

    const Clock::time_point start = Clock::now();
    std::string source;
    std::vector<std::string> cTexts(o.cfiles.size());
    if (!o.in.empty() && !readInput(o.in, source)) return 2;
    for (size_t i = 0; i < o.cfiles.size(); i++)
        if (!readInput(o.cfiles[i], cTexts[i])) return 2;

    const bool status = !emitOnly && colored();  // a status line that the next output writes over
    if (status) std::cerr << "building..." << std::flush;
    std::string c;  // the C written from the .hn
    std::string h;  // its header, for `-o x.h` or `#include "x.hn"`
    CNeeds needs;
    // before reading .c files: parser type names are per-file
    if (!o.in.empty()) {
        // When hn itself runs the C compiler, `#line` makes its errors point at the .hn source. The C that the
        // user keeps (`out`, `direct`, `-o file.c`) stays clean.
        const bool lines = o.run || (o.build && !onlyC);
        std::ostringstream said;  // held back: a file that turns out to be plain C has no errors
        std::streambuf* const screen = std::cerr.rdbuf(said.rdbuf());
        bool done = false;
        try {  // the headers are read lazily, so their failure can come from any stage
            done = compileHn(o.in, source, o.unchecked, lines, o.defines, o.flags, linksC, o.strict, o.emitCpp, c, needs, header || hnIncluded ? &h : nullptr);
        } catch (const CompileError& e) {
            std::cerr << o.in << ": " << e.msg << "\n";
        }
        std::cerr.rdbuf(screen);
        const std::string text = said.str();
        const size_t error = std::min(text.find("error"), text.size()), from = text.rfind('\n', error) + 1;
        if (done || header || hnIncluded ||
            !asPlainC(o, source, text.substr(from, text.find('\n', error) - from), lines, c, needs)) {
            std::cerr << text;
            if (!done) return 1;
        }
    }
    std::vector<std::string> csources = o.cfiles;  // what the C compiler gets: copies where the include was replaced
    if (hnIncluded) {
        const size_t id = std::hash<std::string>{}(fs::absolute(o.in).generic_string()) % 1000000000;
        // 'out': next to the written C, so the kept command still finds them
        const fs::path dir = o.outDir ? outCFile(o.in, needs.cpp).parent_path() : fs::temp_directory_path();
        if (o.outDir) fs::create_directories(dir);
        const std::string hfile = (dir / ("hn_" + fs::path(o.in).stem().string() + "_" + std::to_string(id) + ".h")).generic_string();
        std::ofstream(hfile, std::ios::binary) << h;
        for (size_t i = 0; i < o.cfiles.size(); i++) {
            if (!includesHn[i]) continue;
            cTexts[i] = withHeader(o.cfiles[i], cTexts[i], hfile);
            csources[i] = (dir / ("hn_" + std::to_string(id) + "_" + fs::path(o.cfiles[i]).filename().string())).generic_string();
            std::ofstream(csources[i], std::ios::binary) << cTexts[i];
            // the copy lives elsewhere: its own "x.h" includes still look in the original folder
            const std::string from = "-I" + fs::absolute(o.cfiles[i]).parent_path().generic_string();
            if (std::find(o.flags.begin(), o.flags.end(), from) == o.flags.end()) o.flags.push_back(from);
        }
    }
    bool clean = true;
    for (size_t i = 0; i < o.cfiles.size(); i++)
        if (!isCppFile(o.cfiles[i])) clean &= checkC(o.cfiles[i], cTexts[i], o.flags, o.strict);
    if (!clean) return 1;
    if (o.time) printTime("hn", start);

    // single compile command; .c files keep their own -std
    CcOptions cc{o.flags, o.libs, needs.c23 && o.cfiles.empty(), needs.embed, needs.cpp};
    if (needs.c23 && !o.cfiles.empty() && !emitOnly && !o.direct && !standardChosen(o.flags))
        std::cerr << "hn: " << o.in << " uses C23: add -std=gnu2x (it then applies to the .c files too)\n";

    if (status && (o.outDir || o.direct)) std::cerr << "\r\x1b[K" << std::flush;
    if (o.outDir) {
        std::vector<std::string> sources;
        if (!o.in.empty()) sources.push_back(outCFile(o.in, needs.cpp).generic_string());
        sources.insert(sources.end(), csources.begin(), csources.end());
        const int rc = writeOutDir(o.in, needs.cpp, c, compileCommand(sources, exePath(base.stem()).string(), o.in, cc));
        if (rc || (!o.asm_ && !o.bits_)) return rc;
        if (o.asm_) {  // the written C with -S: the asm of the code you keep
            o.out = (outCFile(o.in, needs.cpp).parent_path() / (base.stem().string() + ".s")).string();
            cc.flags.push_back("-S");
        }
    }
    if (o.direct) {
        std::string cmd = o.command.empty() ? cmakeCommand() : joinCommand(o.command);
        if (int rc = writeOutDir(o.in, needs.cpp, c, cmd)) return rc;
        return shell(cmd);
    }

    if (emitOnly) {
        const std::string& text = o.in.empty() ? cTexts[0] : header ? h : c;  // a .c file already is the C
#ifdef _WIN32
        if (o.in.empty()) _setmode(_fileno(stdout), _O_BINARY);  // a .c file comes out byte for byte
#endif
        if (o.out.empty()) std::cout << text;
        else std::ofstream(o.out, std::ios::binary) << text;
        return 0;
    }

    // parallel builds of different main.hn must not share temp files
    const size_t where = std::hash<std::string>{}(fs::absolute(base).generic_string());
    fs::path stem = fs::temp_directory_path() / ("hn_" + base.stem().string() + "_" + std::to_string(where % 1000000000));
    fs::path exe = o.asm_ ? fs::absolute(o.out) : exePath(onlyC || o.bits_ ? stem : fs::absolute(o.out));
    std::vector<std::string> sources;
    if (o.outDir) sources.push_back(outCFile(o.in, needs.cpp).string());  // compile the kept C itself
    else if (!o.in.empty()) {
        fs::path cfile = stem;
        cfile += needs.cpp ? ".cpp" : ".c";
        std::ofstream(cfile, std::ios::binary) << c;
        sources.push_back(cfile.string());
    }
    if (o.outDir && o.in.empty()) sources.clear();
    sources.insert(sources.end(), csources.begin(), csources.end());
    const Clock::time_point ccStart = Clock::now();
    int ccRc = shell(compileCommand(sources, exe.string(), o.in, cc));
    if (ccRc != 0 && !o.in.empty() && !o.outDir && !hnIncluded && asPlainC(o, source, "the C it wrote (errors above)", true, c, needs)) {
        std::ofstream(sources[0], std::ios::binary) << c;
        cc.c23 = false;
        ccRc = shell(compileCommand(sources, exe.string(), o.in, cc));
    }
    if (status) std::cerr << "\r\x1b[K" << std::flush;
    if (o.time) printTime("C compiler", ccStart);
    if (ccRc != 0) {
        std::cerr << "hn: C compiler failed" << (o.in.empty() ? "" : " (the C written from " + o.in + " is " + sources[0] + ")") << "\n";
        return 1;
    }
    if (o.run) return shell(runCommand(exe.string(), o.args));
    if (o.bits_) {
        std::string bin;
        if (!readFile(exe, bin)) { std::cerr << "hn: cannot read " << exe.string() << "\n"; return 1; }
        std::ofstream f(bitsOut, std::ios::binary);
        char off[16];
        for (size_t i = 0; i < bin.size(); i++) {
            if (i % 8 == 0) { std::snprintf(off, sizeof off, "%s%08zx:", i ? "\n" : "", i); f << off; }
            f << ' ';
            for (int b = 7; b >= 0; b--) f << char('0' + ((unsigned char)bin[i] >> b & 1));
        }
        f << "\n";
        if (!f) { std::cerr << "hn: cannot write " << bitsOut << "\n"; return 1; }
        std::cerr << "wrote " << bitsOut << " (" << bin.size() << " bytes)\n";
        return 0;
    }
    std::cerr << (o.asm_ ? "wrote " : "built ") << exe.filename().string() << "\n";
    return 0;
}
