#pragma once
// emit stage internals, split across this folder's .cpp files
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "../common/directive.hpp"
#include "emit_c.hpp"

namespace hn {

class Emitter {
public:
    Emitter(const Program& p, bool unchecked, std::vector<std::string> linePaths)
        : P_(p), unchecked_(unchecked), linePaths_(std::move(linePaths)) {}
    std::string run(const std::string& src);
    std::string header(const std::string& guard);  // the .h of the `export "C"` functions (export_header.cpp)

private:
    const Program& P_;
    bool unchecked_;
    bool usesSlice_ = false;
    bool atStart_ = false;  // the next block is main's body: call what the used packages need first
    std::set<std::string> defined_;
    // file-scope `const n = 3`: its value goes into file-scope array sizes, which gcc needs constant (clang folds)
    std::map<std::string, std::string> constInts_;
    bool atFileScope_ = false;
    std::ostringstream o_;
    int ind_ = 0;
    std::vector<std::string> linePaths_;  // not empty: `#line` directives, so the C compiler reports .hn positions
    const Func* fn_ = nullptr;
    std::shared_ptr<const MacroState> macros_;
    bool jumps_ = false;    // C++ function with a goto: an initialized scalar is written `T x; x = v;` (C++ refuses a jump over an initialization)
    bool hoisted_ = false;  // the next `for` has its init written before it
    const std::vector<VarInfo*>* start_ = nullptr;  // values freed on entry of the next block (a function body)
    const std::vector<VarInfo*>* owns_ = nullptr;   // C++: `take` parameters to guard on entry of that block
    int guards_ = 0;                                // C++: scope guards written so far, for their names
    std::map<std::string, std::string> own_;        // element type -> its `hn_own_N` function
    std::string helpers_;
    std::set<std::string> bodyIncludes_;  // `#include <x.h>` written in a function: emitted at the top
    std::map<std::string, std::string> sorts_;  // element type and order -> the function that sorts it
    std::string sortCode_;                      // those functions: after the globals, before the bodies
    std::string parCode_;                       // the function of each `parfor` body and the struct it receives (parfor.cpp)
    int pars_ = 0;
    void parFor(const Stmt& s);
    std::set<std::string> localTypes_;  // tags and typedef names declared inside functions
    std::vector<const Stmt*> defers_;   // `defer` in force here, outermost first
    struct Breakable { const Stmt* s; size_t defers; };
    std::vector<Breakable> loops_;      // loops and switches around, with the defers in force outside each

    void pad() { for (int i = 0; i < ind_; i++) o_ << "    "; }
    void macros(const std::shared_ptr<const MacroState>& want);
    void line(Loc l);
    void directives(int seg);
    void drops(const std::vector<VarInfo*>& vs);
    std::string release(const VarInfo& v, const std::string& value) const;
    // C++: a throw leaves a block without passing its exits, so releases and `defer` are scope guards there.
    void guard(const std::string& body);
    void guardOwner(const VarInfo& v);
    const VarInfo* declaredOwner(const Stmt& s) const;
    void deferred(size_t from);              // writes the deferred statements from the innermost down to `from`
    void jumpDefers(const Stmt& jump);
    void loopBody(const Stmt& loop);
    void breakLabel(const Stmt& loop);
    std::string ownNew(const Type& elem, const std::string& value, const std::string& arena = "");
    std::string declarator(const Type& t, const std::string& name);
    std::string proto(const Func& f, bool forHeader = false);  // forHeader: plain C, `HN_NOEXCEPT` for C++ readers
    std::string decl(const Stmt& d);
    std::string converted(const Type& to, const Expr& e);  // C++ does not convert `void*` by itself
    std::string argsOf(const Expr& e);                     // Raw: `(a, b)` or `{a, b}`
    std::set<std::string> overloaded_;
    bool library_ = false;  // has `export "C"`: only those are seen by the linker
    void block(const Stmt& b, const std::vector<VarInfo*>* extra = nullptr, const std::string& tail = "");
    std::string expr(const Expr& e, bool top = false);
    std::string exprInner(const Expr& e, bool top);
    std::string slicePtrWrite(const Expr& e);  // `s.ptr = p`, `s.ptr += n`, `s.ptr++`: "" when e is not one
    std::string fmtArgs(const Expr& e);
    std::string formatCall(const Expr& e);
    std::string sortCall(const Expr& e);
    static std::string plain(const std::string& fmt);
    std::string waits(const Expr& e);
    std::string exprStmt(const Expr& e);
    void members(const Stmt& s);
    void typeDef(const Stmt& s);
    void stmt(const Stmt& s);
    void item(const Stmt& s);
    void statement(const Stmt& s);
    void ifChain(const Stmt& s);
};

bool hasJump(const Stmt& s);  // a goto or labeled break/continue in s (stmt.cpp)

}  // namespace hn
