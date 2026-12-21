#pragma once
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../common/diag.hpp"

namespace hn {

// ---- Types -----------------------------------------------------------------
// Order matters: the numeric kinds are ranked (Bool .. LDouble) for C's usual conversions.
enum class TK {
    Unknown, Void, Bool, Char, SChar, UChar, Short, UShort, Int, UInt, Long, ULong, LLong, ULLong,
    Float, Double, LDouble, Str /* char* / literal */, Ptr, Array, Slice, FuncPtr,
    Owned /* owned<T>: a T* in C, moved and freed by the borrow stage */, Other
};

struct Expr;
struct FuncSig;

struct Type {
    TK k = TK::Unknown;
    std::string c;  // C spelling used when emitting (arrays: the element spelling plus "[]")
    std::shared_ptr<const Type> elem;  // Array/Slice: element; Owned: T; Ptr: only for typedef'd pointers and pointers to arrays
    std::shared_ptr<Expr> len;         // Array: length expression (null for `[]`)
    std::shared_ptr<const FuncSig> fn; // FuncPtr: signature
    std::string quals;                 // qualifiers of the outermost `*` ("const", "restrict"), kept in the output
    bool spelled = false;              // c is a complete C spelling (a typedef name); else Array/FuncPtr/Slice need a declarator
    std::shared_ptr<Expr> of;          // `typeof(expr)`: the expression; sema fills in the kind
    bool unqual = false;               // `typeof_unqual(expr)`: written without the qualifiers
    bool fromHeader = false;           // learned from a header: the C compiler judges what it converts to
    Type() = default;
    Type(TK k_, std::string c_) : k(k_), c(std::move(c_)) {}
    bool num() const { return k >= TK::Bool && k <= TK::LDouble; }
    bool integral() const { return k >= TK::Bool && k <= TK::ULLong; }
    bool fp() const { return k >= TK::Float && k <= TK::LDouble; }
    bool ptrlike() const { return k == TK::Str || k == TK::Ptr; }
    bool known() const { return k != TK::Unknown; }
    bool isUnsigned() const {
        return k == TK::Bool || k == TK::UChar || k == TK::UShort || k == TK::UInt || k == TK::ULong ||
               k == TK::ULLong;
    }
};

struct FuncSig {
    Type ret;
    std::vector<Type> params;
    bool variadic = false;
};

// Type-name registry: C typedefs from std headers, user typedefs, struct/union/enum tags (usable without the keyword).
void resetTypeNames();  // a new file: forget what the previous one declared
bool isKnownTypedef(const std::string& name);
bool isStdTypedef(const std::string& name);
bool isTagName(const std::string& name);  // declared with struct/union/enum (no typedef)
void declareType(const std::string& name, TK k, const std::string& spelling, bool tag, const Type* full = nullptr);
void declareHeaderType(const std::string& name, TK k);        // a typedef from a C header: a type only before a declarator
Type classify(const std::vector<std::string>& words, int ptr);  // C type words -> Type
Type typeFromC(const std::string& spelling);                    // "int*" -> Type
Type typeOfKind(TK k);                                          // canonical type for a kind
void declareArithType(const std::string& name);  // a vector typedef: arithmetic on it is the C compiler's business
bool arithOpaque(const Type& t);                 // a type only C understands: __int128, vectors, header typedefs
void declareQualMacro(const std::string& name);  // `#define API static`: a macro that is not part of the type
bool isQualMacro(const std::string& name);
// data-enum variants (`enum Pay { Cash, Card(int last4) }`): owning enum, has-data flag
void declareVariant(const std::string& name, const std::string& tag, bool payload);
const std::string& variantEnum(const std::string& name);  // the enum's tag, or empty
bool variantHasPayload(const std::string& name);

// ---- Expressions -------------------------------------------------------------
enum class EK { Int, Float, Str, Char, Ident, Unary, Postfix, Binary, Assign, Ternary, Call, Cast, SizeofT, SizeofE,
               Index, Member, InitList, Designated, Compound, SliceOp,
               TypeArg /* a type as a call argument: va_arg, offsetof */, Generic, OwnedNew,
               Arena /* `text`: "make" (kids: size), "new" (kids: arena, value), "free" (kids: arena) */,
               Directive /* a `#` line inside an initializer list: #embed, #ifdef */,
               StmtExpr /* GNU `({ ... })`: `body` */, LabelAddr /* GNU `&&label` */,
               Lambda /* `(a, b) => expr`: names in `text` and `member`, the expression in kids[0] */,
               Raw /* C++ written as it is: `text`, then kids in `member` = "(" or "{" (a constructor, `new T`).
                      A lambda is all `text`; its kids are the locals it names */ };

struct Expr;
struct FuncSig;
struct Stmt;
struct Func;
struct Builtin;

// How a parameter receives its argument. Value is C's by-value copy; a slice or owned<T> is borrowed, or taken when
// the function body keeps it (inferred). `mut` and `take` say the same explicitly.
enum class PMode { Value, Mut, Take };

// a declared variable; made by sema, tracked by borrow
struct VarInfo {
    std::string name;
    Type type;
    Loc loc;
    bool isGlobal = false, isStatic = false, isParam = false, isConst = false;
    PMode mode = PMode::Value;
    int param = -1;  // index among the parameters
    bool ref = false;          // `for (x : xs)`: a pointer to the element, used as the element
    bool isConstexpr = false;
    std::string deleter;  // owned<T> made by `owned(ptr, f)`: f frees it, not free()
    // `mut Point p`: passed as a pointer; slices and owned<T> already are references
    bool byRef() const { return ref || (mode == PMode::Mut && type.k != TK::Slice && type.k != TK::Owned); }
};
using ExprP = std::unique_ptr<Expr>;
using StmtP = std::unique_ptr<Stmt>;

struct Expr {
    EK k;
    Loc loc;
    std::string text;    // literal text, identifier, operator
    std::string member;  // Member: field name; Designated: field name (empty = `[index] =`, index is kids[1])
                         // SliceOp `a[lo:hi]`: kids = base, then lo and/or hi; `member` says which ("l", "h", "lh", "")
    std::vector<ExprP> kids;
    Type type;   // filled by sema
    Type ctype;  // Cast / SizeofT / TypeArg target type
    std::vector<Type> types;  // Generic: one per value (Unknown = default)
    std::shared_ptr<Stmt> body;  // StmtExpr
    VarInfo* var = nullptr;     // Ident (and the left side of a declaring `=`): the variable, filled by sema
    const Func* target = nullptr;  // Call: the function called directly
    bool byRef = false;  // Ident of a `mut` parameter passed by pointer: emitted as (*name)
    bool addr = false;   // argument for such a parameter: emitted as &(arg)
    bool arrow = false;  // `.` on an owned<T>: emitted as `->`
    bool dropOld = false;  // `a = ...` on a live owned<T>: free the old value after computing the new one
    bool moved = false;    // Ident of an owned<T>: ownership leaves the variable here (borrow stage)
    // OwnedNew: `text` is the function that frees an adopted pointer (`owned(ptr, f)`), empty for a heap copy.
    // Assign that declares a new variable (`x = 5` with new name): filled by sema
    bool declares = false;
    // Array used where a slice is expected: emitted as {ptr, len} (filled by sema)
    bool toSlice = false;
    // A call to a name that a package declares with `#pragma hn format` (print, write): filled by sema
    const Builtin* builtin = nullptr;
    std::string fmt;                 // printf format, already escaped
    std::vector<std::string> casts;  // per-argument cast prefix
    std::vector<std::string> names;  // Raw: the names written inside
};

// ---- Statements -------------------------------------------------------------
enum class SK { Block, Group, Decl, Expr, Return, If, While, DoWhile, For, Break, Continue, Switch, Case, Default,
               Struct, Enum, Typedef, Goto /* computed: `e` */, Label, Directive /* text in `name` */, StaticAssert,
               MacroBlock /* `MACRO(..) { }`: header text in `name`, identifiers it mentions in `args` */,
               RangeFor /* `for (x : xs)`: sema rewrites it into a plain loop */,
               Defer /* `defer stmt`: `body`, run on every way out of its block */ };

// #define/#undef state at this point, for macros that change mid-file
using MacroState = std::map<std::string, std::string>;

struct Stmt {
    SK k;
    Loc loc;
    std::vector<StmtP> stmts;  // Block / Group
    Type type;                 // Decl
    std::string name;          // Decl; Break/Continue: the loop named, empty = the innermost
    std::string label;         // loop or switch written as `label: for (...)`
    bool brkUsed = false, cntUsed = false;  // some `break label` / `continue label` names this loop (sema)
    bool parallel = false;     // For written `parfor`: the iterations run on several threads (sema checks they are disjoint)
    bool isConst = false;      // Decl
    bool isStatic = false;     // Decl
    bool isExtern = false;     // Decl
    std::string lead;          // `[[...]]` written before the statement, emitted as written
    std::string attrs;         // Struct/Enum/Decl/Typedef: __attribute__/__declspec text, kept as written
    bool isConstexpr = false;  // Decl
    bool maybeUnused = false;  // Decl: `[[maybe_unused]]`
    bool byRef = false;        // Decl of a reference (`T &r = x`, range-for); RangeFor: `x` is the element itself
    std::vector<std::string> args;             // MacroBlock
    std::shared_ptr<const MacroState> macros;  // file level: the changing macros as they stood here
    ExprP bits;                // Decl in a struct: bit-field width
    StmtP anon;                // Decl in a struct without a name: the anonymous struct/union
    VarInfo* var = nullptr;    // Decl
    bool asWritten = false;      // Directive: code hn could not read, copied for the C/C++ compiler
    std::vector<const VarInfo*> copied;  // Directive: the variables named by C++ copied as written
    std::string guard, endif;  // file level, inside #if: the directive lines that wrap this item
    int seg = 0;               // file level: the part of the file it is in (Program::segs)
    // Values freed by the borrow stage: before a jump, after the statement, at the end of each `if` branch,
    // and at the end of a block.
    std::vector<VarInfo*> dropBefore, dropAfter, dropThen, dropElse, dropEnd;
    size_t defersOut = 0;      // Goto: how many of the innermost `defer`s it leaves (C runs them before jumping)
    bool isUnion = false;      // Struct (fields are Decl stmts; `name` is the tag)
    bool isFwd = false;        // Struct: `struct X;` without a body
                               // Enum: enumerators are Decl stmts (init = value). Typedef: `name` aliases `type`.
                               // Case: `e` is the label value. Switch: `e` is the subject, `body` a Block.
    ExprP e;                   // Decl init / Expr / Return value / If,While,For condition / RangeFor range
    ExprP step;                // For; Case: the end of `case a ... b`; RangeFor: the end of `a..b`
    bool upTo = false;         // RangeFor `a..=b`: the end is included
    StmtP init, body, els;     // For init / bodies / else
};

// ---- Program ------------------------------------------------------------------
struct Param {
    Type type;
    std::string name;
    PMode mode = PMode::Value;
    VarInfo* var = nullptr;
    std::shared_ptr<Expr> def;  // default argument: a constant, written at the calls that leave it out
};

struct Func {
    Type ret;
    std::string name;
    std::vector<Param> params;
    bool variadic = false, externC = false, exportC = false, isStatic = false;
    bool unprototyped = false;  // `int f();` in C: the arguments are not declared
    bool inferRet = false;      // `fn f() {`: sema sets ret from the first `return value` (none: void)
    bool staticMethod = false;  // `static` inside a struct: no `this`, called as `P.name()`
    bool fromHeader = false;   // read from a local `#include "x.h"`: known to the checks, not emitted
    std::string guard, endif;  // as in Stmt
    std::string attrs;         // `__attribute__` after the parameter list: prototype only
    std::string owner, method;  // a struct method: "struct P" and its name; `this` is the first parameter
    std::string package;        // from a library: only files with `using <package>` may call it
    std::shared_ptr<const MacroState> macros;  // as in Stmt
    int seg = 0;                               // as in Stmt
    std::vector<VarInfo*> dropStart;  // `take` parameters that are never used
    std::vector<VarInfo*> owns;       // `take` parameters: this function releases them
    StmtP body;  // null = declaration only
    Loc loc;
};

struct Directive { std::string text; Loc loc; int seg = 0; };  // seg: see Program::segs

// Enum with data: `enum Pay { Cash, Card(unsigned short last4) }`. The parser lowers it to a tagged union plus
// one constructor per variant; this is what sema needs to handle `switch` on it.
struct Variant {
    std::string name;
    std::vector<Param> fields;
};
struct DataEnum {
    std::string tag;
    std::vector<Variant> variants;
};

// A name that a package declares instead of defining (lib/std.hn describes the line). The compiler turns its
// calls into C; what that C is comes from here.
struct Builtin {
    std::string name, package;
    std::string text, values;  // C functions: for a constant, and for a format with values
    std::string start, sync;   // called first thing in main / before a C call that waits
    std::set<std::string> waitCalls, waitArgs;  // which C calls wait: by function, or by an argument they are given
    std::string support;       // C copied into the program when the name is used
    std::string supportFile;   // where it is, as `lib/std/print.h`: the packages table names it
    std::string refuse;        // not empty: a call is an error with this message
    bool bare = false;         // works as unquoted text
    bool keepsC = false;       // C has this name too: only a literal first argument means ours
    std::string sorter;        // `#pragma hn sort`: the macro of `support` that writes the sort of one type
    bool comparator = false;   // it takes the order as a second argument: `(a, b) => a < b`
};

// What the headers of the program declare, read from the C compiler's preprocessor (module/cdecl.cpp). Names and
// types only: nothing here is written to the output, and it is only asked where hn would otherwise not know.
struct CDecls {
    std::map<std::string, std::shared_ptr<const FuncSig>> funcs;
    std::map<std::string, Type> vars;       // variables and enumerators
    std::set<std::string> constants;        // the enumerators among them
    std::map<std::string, Type> typedefs;   // `c` is the typedef name
    std::map<std::string, Type> macros;     // object-like: the type when it can be told; function-like: Unknown
    std::set<std::string> funcMacros;
    std::map<std::string, std::shared_ptr<const Stmt>> structs;  // "struct tm", "union u"
    std::map<std::string, std::string> aliases;                  // typedef name -> its key in `structs`

    bool declares(const std::string& name) const {  // as a function, variable, enumerator or macro
        return funcs.contains(name) || vars.contains(name) || macros.contains(name);
    }
    const Stmt* structFor(const std::string& key) const {
        auto a = aliases.find(key);
        auto it = structs.find(a == aliases.end() ? key : a->second);
        return it == structs.end() ? nullptr : it->second.get();
    }
};

// The headers of one program, read the first time something is asked of them.
class CHeaders {
public:
    CHeaders() = default;
    explicit CHeaders(std::function<CDecls()> read) : read_(std::move(read)) {}
    const CDecls& get() const {
        if (!decls_) decls_ = std::make_shared<CDecls>(read_ ? read_() : CDecls());
        return *decls_;
    }
    bool declares(const std::string& name) const { return get().declares(name); }

private:
    std::function<CDecls()> read_;  // empty: there is nothing to read
    mutable std::shared_ptr<CDecls> decls_;
};

struct Program {
    std::vector<Directive> directives;  // #include/#define lines, passed through to the C output
    // an `#include` after the first item starts a new part: the C keeps it where it was, after the items before it
    int segs = 1;
    CHeaders cheaders;                  // what they declare
    std::vector<Builtin> builtins;               // of the packages in use or automatic; filled by load, then not touched
    std::vector<std::set<std::string>> imports;  // by Loc::file: the packages that file may use
    std::vector<Diag> warnings;                  // from the parser (a line that goes on the one before)
    std::set<std::string> autoPackages;          // a missing `using` of these is a warning, not an error
    std::set<const Builtin*> usedBuiltins;       // filled by sema
    Loc scriptAt;                // line 0 unless the file has code outside functions
    std::vector<StmtP> types;    // struct/union/enum/typedef definitions, emitted before everything else
    std::vector<StmtP> globals;
    std::vector<StmtP> headerItems;  // types and globals of local headers: known, not emitted
    std::set<std::string> headerMacros;
    std::vector<StmtP> rawFuncs;  // definitions whose head is a macro: passed through as written
    std::map<std::string, DataEnum> dataEnums;  // by tag
    // set by sema: file-level structs with owned<T> fields, by tag, with those fields. A local one owns them.
    std::map<std::string, std::vector<std::string>> owningStructs;
    const std::vector<std::string>* owning(const Type& t) const {
        if (t.k != TK::Other || owningStructs.empty()) return nullptr;
        const size_t sp = t.c.rfind(' ');
        auto it = owningStructs.find(t.c.substr(sp == std::string::npos ? 0 : sp + 1));
        return it == owningStructs.end() ? nullptr : &it->second;
    }
    bool owns(const Type& t) const { return t.k == TK::Owned || owning(t); }  // moves on copy, freed at its end
    std::vector<Func> funcs;
    std::vector<std::unique_ptr<VarInfo>> vars;
    bool usesOwned = false;  // set by sema: emits the allocation helpers
    bool usesAny = false;    // set by sema: a `{}` whose type only the C compiler knows
    bool usesArena = false;  // set by sema: an `arena`: emits lib/core/arena.h
    bool usesPar = false;   // set by sema: a `parfor`: emits the thread pool (lib/core/par.h)
    bool cpp = false;        // the program has C++: the output is C++
    bool linksC = false;     // .c files are in the build: C++ must call and be called the C way
    std::set<std::string> plainIncludes;  // C++ programs: `#include "x.h"` lines of C headers
    bool needsC23 = false;   // uses a name or form that C compilers only accept as C23
    bool usesEmbed = false;  // has `#embed`: the C compiler must be told where the sources are
    std::vector<std::pair<std::string, Loc>> missing;  // out of sema: C functions/names used with no declaration in view
    std::set<std::string> scriptVars;  // top-level variables that became locals of the implicit main
    bool plainC = false;     // a .c file, read only for warnings: unknown names are the C compiler's business
};

}  // namespace hn
