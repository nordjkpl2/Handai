#pragma once
// sema internals, split across this folder's .cpp files
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "sema.hpp"

namespace hn {

struct Var {
    std::string name;
    VarInfo* info;
    bool used = false;
    bool warnUnused = true;  // locals only, not parameters
    bool tentative = false;  // file scope: `extern int x` / `int x` may be declared again
    std::string guard{};     // the #if branch it was declared in
    int file = -1;           // a file-level `static`: only that file sees it
};

class Sema {
public:
    explicit Sema(Program& p) : P_(p) {}
    std::vector<Diag> run();

private:
    Program& P_;
    std::vector<Diag> diags_;
    std::vector<std::vector<Var>> scopes_;
    std::map<std::string, Func*> funcs_;
    std::map<std::pair<int, std::string>, Func*> statics_;  // `static` functions: by the file that sees them
    std::set<std::pair<int, std::string>> staticNames_;      // file-level `static` functions and variables
    std::map<std::string, std::set<int>> declaredIn_;        // file-level name -> the files that declare it
    std::set<std::string> private_;                          // the names that are `static` somewhere
    std::set<std::string> overloaded_;                       // C++: names with several signatures
    int curFile_ = 0;                                        // of the file-level item being checked
    std::vector<Stmt*> loops_;                               // the loops and switches around
    size_t loopFloor_ = 0;                                   // inside a defer, jumps stay above this
    int inDefer_ = 0, activeDefers_ = 0;
    std::vector<int> switchDefers_;                          // activeDefers_ where each switch began
    struct Held { std::string name; size_t depth; int line; };
    std::vector<Held> held_;                                 // names a defer will use when it runs
    std::map<std::string, const Stmt*> structs_;  // "struct Point" / typedef name -> its definition
    std::map<std::string, Type> macros_;          // #define names; the type is known only for a literal body
    std::vector<std::set<std::string>> cases_;    // one per enclosing switch: constant labels seen
    std::vector<bool> hasDefault_;
    std::set<std::string> labels_;  // labels of the current function
    std::string guard_;             // #if branch of the file-level item being checked
    std::set<const Stmt*> lenient_;  // structs with members we cannot know (macros, one per #if branch)
    std::vector<size_t> condMarks_;  // #if inside a function: names to forget at #else
    int inMacroCall_ = 0;
    int inMacroBlock_ = 0, inStmtExpr_ = 0;
    int rangeCount_ = 0;
    int dataSwitches_ = 0;
    bool dataSwitch(Stmt& s);  // enums.cpp: `switch` on an enum with data
    void variantCompare(Expr& e);  // enums.cpp: `p == Cash` compares the tag
    Func* curFn_ = nullptr;
    bool haveInclude_ = false, haveComplex_ = false;

    void err(Loc l, const std::string& m) { diags_.push_back({true, l, m}); }
    void warn(Loc l, const std::string& m) { diags_.push_back({false, l, m}); }

    // #if code may be another platform's, macros may declare names: leave it to C
    // C++ declares names in ways hn does not follow.
    bool lax() const { return !guard_.empty() || !condMarks_.empty() || inMacroBlock_ || P_.cpp; }
    void undeclared(Loc l, const std::string& n);
    // A name with no declaration in view: a standard header may have it (the driver asks, driver/autoinclude.cpp)
    void noteMissing(Loc l, const std::string& n) {
        if (P_.plainC || P_.cpp || lax()) return;
        if (curFn_ && !curFn_->package.empty()) return;  // a package's own #includes are not probed (load.cpp headersOf): the C compiler sees them
        if (const CDecls* h = headers())
            if (h->declares(n) || h->funcMacros.contains(n) || h->typedefs.contains(n)) return;  // an `#include` already gives it
        P_.missing.emplace_back(n, l);
    }
    // Standard typedef names (FILE, uint8_t) in a declared type: their header may be missing too.
    // shortcut: only types of declared names (variables, parameters); casts, sizeof and fields are left to C.
    void noteMissingTypes(Loc l, const std::string& spelling);
    void directive(const std::string& text);
    bool headerName(Loc l, const std::string& n, Type& t);

    // ---- what the headers declare ----
    const CDecls* headers() const { return haveInclude_ ? &P_.cheaders.get() : nullptr; }
    static Type taken(Type t) { t.fromHeader = true; return t; }
    Type known(const Type& t) const;                   // a header typedef that is a number or a pointer, as one
    bool headerValue(const std::string& n, Type& t) const;
    bool headerLvalue(const std::string& n, Type& t) const;
    const Stmt* headerStruct(const Type& t) const;
    bool inferable(Type& t);                           // may a variable be declared from a value of this type?
    std::string macroCallee_;                          // the unknown call whose arguments are being read
    const Expr* discarded_ = nullptr;                  // the call that is a whole statement: its value is not needed

    // ---- scopes ----
    void push() { scopes_.emplace_back(); }
    void pop();
    Var* find(const std::string& n);
    VarInfo* declare(const std::string& n, const Type& t, Loc l, bool warnUnused, bool tentative = false, int file = -1);

    // ---- names across files ----
    void collectFileNames();
    Func* findFunc(const std::string& n, Loc at);
    bool clashes(const std::string& n) const;  // declared by more than one file: a `static` one is renamed

    // ---- types ----
    // a type with operators of its own that only the C (or C++) compiler knows
    bool opaque(const Type& t) const { return arithOpaque(t) || (P_.cpp && t.k == TK::Other); }
    static Type arith(const Type& a, const Type& b);
    static Type promote(const Type& a) { return arith(a, typeOfKind(TK::Int)); }
    bool compatible(const Type& to, const Type& from);
    bool sameElem(const Type& a, const Type& b);
    bool sameSig(const FuncSig& a, const FuncSig& b);
    bool convert(Expr& e, const Type& to, const Type& from);
    static std::shared_ptr<FuncSig> sigOf(const Func& f);
    static std::string shown(const Type& t);

    // ---- functions / statements ----
    void func(Func& f);
    void defaults(Func& f);
    bool constantDefault(const Expr& e);
    bool selfMember(Expr& e);
    static ExprP makeIdent(const std::string& name, Loc l);
    static void toSelfMember(Expr& e);
    const Func* methodOf(const Stmt* def, const std::string& name);
    bool methodCall(Expr& e);        // true: `e` is no longer a call (`p.ptr()` of an owned<T>)
    bool staticCall(Expr& callee);
    void collectLabels(const Stmt& s);
    void collectLabels(const Expr& e);  // labels inside `({ })` belong to the function too
    void decl(Stmt& s, Func* fn);
    void stmt(Stmt& s, Func* fn);
    void rangeFor(Stmt& s, Func* fn);
    void intRange(Stmt& s, Func* fn);
    void parFor(Stmt& s);  // sema/parfor.cpp: the loop's shape, and that its iterations cannot race
    void deferred(Stmt& s, Func* fn);
    void jump(Stmt& s);
    void reference(Stmt& s);
    void fields(const Stmt& s, std::set<std::string>& seen, Func* fn);
    void inferFail(Loc l, const std::string& name);

    // ---- type helpers ----
    void visitType(Type& t);
    static Type decay(const Type& t);
    static Type sliceOf(const Type& elem);
    static Type ownedOf(const Type& elem);
    static Type ptrTo(const Type& t);
    static Type pointee(const Type& t);
    static std::string baseKey(const std::string& c);
    static std::string constKey(const Expr& e);
    const Stmt* structOf(const Type& t);
    static const Stmt* member(const Stmt& s, const std::string& name);
    void designated(Expr& d, const Type& target, const Stmt* st);
    void initValue(Expr& val, const Type* want);
    void initList(Expr& l, const Type& target);

    // ---- expressions ----
    Type expr(Expr& e, bool allowDecl = false);
    void checkConst(const Expr& lhs);
    Type exprImpl(Expr& e, bool allowDecl);
    Type ident(Expr& e);
    Type memberExpr(Expr& e);
    static Type intLiteral(const std::string& s);
    Type binary(Expr& e);
    Type assign(Expr& e, bool allowDecl);
    Type callWith(Expr& e, const FuncSig& sig, const std::string& what, const Func* f);
    void looseArgs(Expr& e);
    Type call(Expr& e);
    Type raw(Expr& e);
    Type ownedNew(Expr& e);
    Type adopt(Expr& e);             // owned(pointer, function that frees it)
    static std::string deleterOf(const Expr& e);
    Type formatCall(Expr& e, const Builtin& b);
    Type sortCall(Expr& e, const Builtin& b, const Type& seq);
    void comparator(Expr& lambda, const Type& elem);
    bool imported(const std::string& package, Loc at) const;
    bool checkImport(const std::string& package, const std::string& name, Loc at);
    const Builtin* builtinFor(const std::string& name, Loc at) const;
    std::string spec(const Type& t0, std::string& cast, const Expr& arg);
};

}  // namespace hn
