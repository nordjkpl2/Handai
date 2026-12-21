#pragma once
// parser internals, split across this folder's .cpp files
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../common/directive.hpp"
#include "parser.hpp"

namespace hn {

inline const std::set<std::string> kTypeWords = {"void",     "char",   "short",    "int",   "long",
                                          "float",    "double", "signed",   "unsigned", "_Bool",
                                          "struct",   "union",  "enum",     "__int128", "_Complex", "__complex__", "_Imaginary",
                                          "__float128", "_Float16", "__fp16"};
inline const std::set<std::string> kTypeofWords = {"typeof", "__typeof__", "__typeof", "typeof_unqual", "__typeof_unqual__"};
// qualifiers/storage words allowed among type words; kept in output
inline const std::set<std::string> kQualWords = {"const",     "volatile",   "restrict",   "_Atomic",   "register",
                                          "inline",    "__inline",   "__inline__", "__restrict", "_Noreturn",
                                          "_Thread_local", "__thread",  "__restrict__", "__volatile__", "__const",
                                          "__forceinline", "__cdecl",    "__stdcall"};
// `word(...)` specifiers, also kept as written.
inline const std::set<std::string> kAttrWords = {"_Alignas", "alignas", "__attribute__", "__attribute", "__declspec"};
inline const std::set<std::string> kKeywords = {"return", "if",   "else",   "while",  "for",    "break",
                                         "continue", "sizeof", "do", "switch", "goto",   "static",
                                         "typedef", "case", "default", "extern", "_Static_assert",
                                         "_Generic", "_Alignof", "__alignof__", "__alignof", "__real__", "__imag__"};

// Is the `{` at `open` the body of an enum with data? Some enumerator, at the start of an item, is followed by `(`:
// `enum Pay { Cash, Card(int last4) }`. (`A = f(1)` has the call after an `=`, so it is not one.)
inline bool enumHasData(const std::vector<Token>& t, size_t open) {
    int depth = 0;
    for (size_t i = open; i + 2 < t.size(); i++) {
        if (t[i].k == T::Punct) {
            const std::string& w = t[i].text;
            if (w == "{" || w == "(" || w == "[") depth++;
            else if (w == "}" || w == ")" || w == "]") { if (--depth <= 0) return false; }
        }
        if (depth == 1 && t[i].k == T::Ident && (t[i].nl || (t[i - 1].k == T::Punct && (t[i - 1].text == "{" || t[i - 1].text == ","))) &&
            t[i + 1].k == T::Punct && t[i + 1].text == "(")
            return true;
    }
    return false;
}

class Parser {
public:
    explicit Parser(const std::vector<Token>& t) : t_(t) {}
    Program program();

    std::string dir_;               // folder of the file, for local headers
    std::set<std::string> macros_;  // names given by #define
    std::map<std::string, std::string> defs_;  // name -> its live #define line, to expand X-macros for the checks
    std::set<std::string>* seenHeaders_ = nullptr;
    int* anonCounter_ = nullptr;
    int guardBase_ = 0;
    bool module_ = false;
    const CHeaders* headerTypes_ = nullptr;
    bool cpp_ = false;
    bool copyUnread_ = false;
    const std::string* text_ = nullptr;
    std::vector<Diag> warnings_;

private:
    const std::vector<Token>& t_;
    size_t p_ = 0;

    // ---- token helpers ----
    const Token& cur() const { return t_[p_]; }
    const Token& at(size_t k) const { return t_[std::min(p_ + k, t_.size() - 1)]; }
    bool isP(const char* s) const { return cur().k == T::Punct && cur().text == s; }
    bool isId(const char* s) const { return cur().k == T::Ident && cur().text == s; }
    bool acceptP(const char* s) { if (isP(s)) { p_++; return true; } return false; }
    // Does an operator at line start continue the previous expression? Only if C would read it that way.
    // `( [` always continue (use `;` to break). `++ --` continue only with no operand after.
    // `+ - * &` continue unless that would be invalid C (`a` / `*p = 1` is a new statement).
    bool goesOn() const {
        if (!cur().nl) return true;
        static const std::set<std::string> continues = {"&&", "||", "|", "^", "/", "%", "<<", ">>", "==", "!=", "<", ">",
                                                        "<=", ">=", "?", "=", "+=", "-=", "*=", "/=", "%=", "&=", "|=",
                                                        "^=", "<<=", ">>=", ".", "->", ",", "+", "-", "*", "&",
                                                        "(", "[", "++", "--"};
        if (!continues.contains(cur().text)) return false;
        const std::string& o = cur().text;
        if (o == "++" || o == "--") {
            const Token& n = at(1);
            // `a++ * p` is valid C, so `* & + -` go on; an operand, `(`, `!`, `~`, `++`, `--` cannot follow `a++`
            return n.nl || (n.k == T::Punct && n.text != "(" && n.text != "++" && n.text != "--" && n.text != "!" &&
                            n.text != "~");
        }
        if (o != "+" && o != "-" && o != "*" && o != "&") return true;
        int depth = 0;
        for (size_t k = 1; k < t_.size() - p_; k++) {  // the rest of this line, outside brackets
            const Token& x = at(k);
            if (x.k == T::Eof || x.k == T::Directive || (x.nl && depth == 0)) break;
            if (x.k != T::Punct) continue;
            const std::string& s = x.text;
            if (s == "(" || s == "[" || s == "{") depth++;
            else if (s == ")" || s == "]" || s == "}") { if (--depth < 0) break; }
            else if (depth == 0) {
                if (s == ";" || s == "," || s == "?" || s == ":") break;  // a lone `=` after these can be valid C
                if (s == "=" || (s.size() >= 2 && s.back() == '=' && s != "==" && s != "!=" && s != "<=" && s != ">=")) return false;
            }
        }
        return true;
    }
    [[noreturn]] void fail(const std::string& m) const { throw CompileError{cur().loc, m}; }
    void expectP(const char* s);
    std::string expectIdent(const char* what);
    void endStmt();
    bool atStmtEnd() const;
    std::set<std::string> changingMacros() const;
    bool maybeUnused_ = false;
    std::string skipAttrs();
    size_t pastGroup(size_t k) const;
    static bool allCaps(const std::string& n);
    bool macroBlockAhead() const;
    bool macroHeadedFunction() const;
    std::vector<std::string> mentioned(size_t from, size_t to) const;
    StmtP rawFunction(Program& prog);
    StmtP macroBlock();

    // ---- struct methods: `struct P { int x; int get() { return x } }` ----
    struct Method { std::string tag; bool isUnion; size_t at; };
    std::vector<Method> methods_;
    int blockDepth_ = 0;
    std::vector<std::string> hidden_;  // typedef names that a variable of an open block hides (`int T = 3`), innermost last
    bool hidden(const std::string& n) const { return std::find(hidden_.begin(), hidden_.end(), n) != hidden_.end(); }
    bool deferMethod(const Stmt& s, size_t start);
    void parseMethods(Program& prog);
    void guardNew(Program& prog, const std::vector<size_t>& cond, std::set<size_t>& marked, size_t types, size_t funcs, size_t top);
    std::string marker(size_t at) const { return "hn_if_" + std::to_string((size_t)guardBase_ + at); }
    void noteMacro(const std::string& text);
    void noteDef(const std::string& text);
    std::string expand(const std::string& text, std::set<std::string>& active, int depth) const;
    std::vector<std::string> expandedNames(const std::string& line) const;
    void includeLocal(const std::string& text, Program& prog);
    bool definesMain() const;
    bool bareFunction() const;
    bool macroLine() const;
    std::string rawGroup();
    std::string trailingAttrs();
    StmtP rawMacro();
    bool atAsm() const;
    StmtP asmStmt();
    StmtP directiveStmt();
    StmtP staticAssert();
    std::string attribute();
    bool atAttribute() const;

    // ---- types ----
    bool inOwned_ = false;
    bool inParams_ = false;  // reading a parameter's type: `f(int8_t, ...)` names no parameter
    std::map<std::string, Type> ownedTypes_;  // "owned<...>" word -> its type
    std::vector<StmtP> pending_;  // struct/enum definitions met inside a type; the caller places them before the declaration
    std::string lastDefTag_;  // tag of the last struct/enum body parsed (tells `struct P { }` from `struct P;`)
    bool typeStartAt(size_t k) const;
    bool ownedAt(size_t k) const;
    bool unknownTypeAhead() const;
    static void headerType(const std::string& name);
    std::vector<std::string> typeWords();

    bool sawAuto_ = false, sawConstexpr_ = false;
    std::map<std::string, Type> typeofs_;  // "typeof#N" word -> its type
    std::string typeofWord();
    bool macroTypeAt(size_t k) const;
    std::string macroTypeWord();
    std::string ownedWord();
    Type baseType(const std::vector<std::string>& words, int ptr);
    std::string tagged(const std::string& kw, const std::string& attrs);
    void structBody(Stmt& s);
    void enumBody(Stmt& s);
    void dataEnum(const std::string& tag, Loc loc);  // `enum Pay { Cash, Card(int) }` -> structs and constructors
    std::vector<Func> synth_;                         // constructors of the enums with data, added to the program's functions
    std::map<std::string, DataEnum> dataEnums_;

    bool refAllowed_ = false, sawRef_ = false;  // the next declarator may be a reference: `T &r`, `int[] &r`
    std::string dimQuals_;  // qualifiers written inside the brackets of the last declarator
    std::vector<ExprP> dimList();
    static Type wrapDims(Type t, std::vector<ExprP>& dims);
    Type arrays(Type t);
    Type sliceSuffix(Type t);
    int sharedSlices_ = 0;  // `int[] x, y`: slice levels every declarator of the declaration gets
    std::string ptrQual_;  // qualifiers after the last `*` read
    int pointers();
    void paramList(std::vector<Param>& ps, bool& variadic);
    Type declarator(const std::vector<std::string>& words, int ptr, std::string& name, Loc& nameLoc, bool nameOpt);
    Type fnPtrType(const Type& ret, const std::vector<Param>& ps, bool variadic) const;
    Type parseType();

    // ---- expressions ----
    ExprP mk(EK k, Loc loc, std::string text = "");
    ExprP parseExpr();
    ExprP parseAssign();
    ExprP parseTernary();
    ExprP parseBinary(int minPrec);
    ExprP parseUnary();
    bool unknownPointerAt(size_t k) const;
    bool unknownCast() const;
    bool headerTypedef(size_t k) const;
    bool headerCast() const;
    ExprP parsePostfix();
    bool typeArg(bool callTakesTypes) const;
    ExprP typeArgExpr();
    ExprP parseGeneric();
    ExprP parseInitList();
    ExprP initDirective(bool commaBefore);
    ExprP designated();
    void glueString(std::string& text);
    ExprP parsePrimary();

    // ---- statements ----
    StmtP mkS(SK k, Loc loc);
    StmtP parseBlock();
    StmtP asBlock(StmtP s);
    StmtP parseBody();  // body of if/while/for/do: a label and the statement after it stay together
    bool startsDecl() const;
    StmtP parseStmt();
    StmtP parseStmtC();
    StmtP parseStmtC0();

    // ---- C++ (parser/cpp_syntax.cpp) ----
    std::string sourceOf(size_t from, size_t to) const;
    std::vector<std::string> namesIn(size_t from, size_t to) const;
    void skipBalanced();
    bool cppItemAhead(bool& isFunction) const;
    bool constructorAhead() const;
    size_t bodyAt() const;
    StmtP cppRaw(bool item);
    StmtP cRaw(bool item, const CompileError& why);
    void placeRawItem(size_t from, StmtP raw, Program& prog);
    StmtP cppTry();
    ExprP cppPrimary();
    ExprP cppArgs(ExprP e);
    bool atDefer() const;
    std::string loopLabel_;  // `name:` just read before a loop or switch
    std::string takeLabel();
    bool inParens(const char* punct) const;  // `punct` before the `)` that closes the one just read
    StmtP condInit(StmtP& s);                // `(init; value)` of if / switch
    StmtP withInit(StmtP init, StmtP s);
    bool condDecl_ = false;                  // the declaration being read ends at `)`
    bool oldStyleAhead() const;
    void oldStyleFunction(Func& f);
    static void adjustParam(Type& t, const std::string& dimQuals);
    StmtP exprStmts(Loc loc);
    bool rangeAhead() const;
    StmtP rangeFor(StmtP s, bool par);
    StmtP parseFor();

    // C's `struct A\nf () {`: a function header on the next line still belongs to the type before it
    bool declaratorFollows() const {
        if (cur().nl && !isP("}")) {
            size_t k = 0;
            while (at(k).text == "*") k++;
            const size_t g = at(k).k == T::Ident ? pastGroup(k + 1) : 0;
            if (g && at(g).text == "{") return true;
            // `struct S { .. }\n gs = { 4 };`: as a statement of its own `gs;`, `gs,` or `gs = {` means nothing
            if (at(k).k == T::Ident && !kKeywords.contains(at(k).text) &&
                (at(k + 1).text == ";" || at(k + 1).text == "," || (at(k + 1).text == "=" && at(k + 2).text == "{")))
                return true;
        }
        return !(isP(";") || cur().nl || isP("}") || cur().k == T::Eof);
    }
    StmtP parseDecl(bool inFor, std::vector<std::string>* wordsIn, bool isStatic = false, bool isExtern = false);
    StmtP parseTypedef();

    // ---- top level ----
    void topDecl(Program& prog, bool externC, bool exportC);
    bool pendingWasDef(const std::vector<std::string>& words) const;
    void addGlobals(StmtP d);

    // ---- code outside functions ----
    // file-level vars/stmts in order, until we know if it's a script
    struct Top {
        StmtP s;
        enum Kind { Decl, Assign, Stmt } kind;  // typed declaration, `x = ...`, anything else
    };
    std::vector<Top> top_;
    std::shared_ptr<const MacroState> finalMacros_;
    bool startsTopStmt() const;
    void topAssign();
    static bool needsRuntime(const Expr& e, const std::set<std::string>& locals, const std::set<std::string>& values);
    void placeTopLevel(Program& prog);

    void params(Func& f) { paramList(f.params, f.variadic); }
};

}  // namespace hn
