#include "ast.hpp"

#include <map>
#include <set>
#include <tuple>

namespace hn {

namespace {
struct TypeEntry {
    TK k;
    std::string spelling;  // C spelling: "struct Node" for a tag, else the name
    bool tag;              // declared with struct/union/enum: the keyword is optional in Handainan
    std::shared_ptr<const Type> full;  // typedefs of function pointers / arrays keep their whole type
};

// Std typedef names we know without reading headers, plus the program's own types.
// Header ones are marked `tag`: only a type where a declarator can follow, so C code can still use them as var names.
const std::map<std::string, TypeEntry>& baseTypes() {
    static const std::map<std::string, TypeEntry> m = [] {
        std::map<std::string, TypeEntry> r;
        const std::pair<const char*, TK> base[] = {
            {"size_t", TK::ULLong},     {"uintptr_t", TK::ULLong},  {"ssize_t", TK::LLong},   {"ptrdiff_t", TK::LLong},
            {"intptr_t", TK::LLong},    {"uint64_t", TK::ULLong},   {"uint32_t", TK::UInt},   {"uint16_t", TK::UShort},
            {"uint8_t", TK::UChar},     {"int64_t", TK::LLong},     {"int32_t", TK::Int},     {"int16_t", TK::Short},
            {"int8_t", TK::SChar},      {"intmax_t", TK::LLong},    {"uintmax_t", TK::ULLong}, {"time_t", TK::LLong},
            {"clock_t", TK::Long},      {"off_t", TK::Other},       {"wchar_t", TK::Other},     {"bool", TK::Bool},
            {"sig_atomic_t", TK::Int},  {"pid_t", TK::Int},         {"errno_t", TK::Int},     {"FILE", TK::Other},
            {"va_list", TK::Other},     {"jmp_buf", TK::Other},     {"fpos_t", TK::Other},    {"div_t", TK::Other},
            {"ldiv_t", TK::Other},      {"lldiv_t", TK::Other},     {"mbstate_t", TK::Other}, {"max_align_t", TK::Other},
            {"DIR", TK::Other},         {"pthread_t", TK::Other},   {"pthread_mutex_t", TK::Other},
            {"pthread_cond_t", TK::Other}, {"atomic_int", TK::Other},
            // compiler-predefined type macros (gcc/clang): no header needed
            {"__SIZE_TYPE__", TK::ULLong}, {"__PTRDIFF_TYPE__", TK::LLong}, {"__INTPTR_TYPE__", TK::LLong},
            {"__UINTPTR_TYPE__", TK::ULLong}, {"__INTMAX_TYPE__", TK::LLong}, {"__UINTMAX_TYPE__", TK::ULLong},
            {"__WCHAR_TYPE__", TK::Other}, {"__WINT_TYPE__", TK::Other}, {"__CHAR16_TYPE__", TK::UShort},
            {"__CHAR32_TYPE__", TK::UInt}, {"__INT8_TYPE__", TK::SChar}, {"__UINT8_TYPE__", TK::UChar},
            {"__INT16_TYPE__", TK::Short}, {"__UINT16_TYPE__", TK::UShort}, {"__INT32_TYPE__", TK::Int},
            {"__UINT32_TYPE__", TK::UInt}, {"__INT64_TYPE__", TK::LLong}, {"__UINT64_TYPE__", TK::ULLong},
        };
        for (auto& b : base) r[b.first] = {b.second, b.first, b.first[0] != '_', nullptr};  // `__SIZE_TYPE__` is reserved: always a type, also unnamed `f(__SIZE_TYPE__)`
        r["bool"].spelling = "_Bool";  // the same type, and it needs no <stdbool.h>
        // short names, written as C types the generated C always has (no <stdint.h>); a C program may still use them as names
        const std::tuple<const char*, TK, const char*> shorts[] = {
            {"i8", TK::SChar, "signed char"},   {"u8", TK::UChar, "unsigned char"},  {"i16", TK::Short, "short"},
            {"u16", TK::UShort, "unsigned short"}, {"i32", TK::Int, "int"},          {"u32", TK::UInt, "unsigned"},
            {"i64", TK::LLong, "long long"},    {"u64", TK::ULLong, "unsigned long long"}, {"f32", TK::Float, "float"},
            {"f64", TK::Double, "double"},      {"usize", TK::ULLong, "size_t"},     {"isize", TK::LLong, "ptrdiff_t"},
        };
        for (auto& [n, k, sp] : shorts) r[n] = {k, sp, true, nullptr};
        return r;
    }();
    return m;
}
std::map<std::string, TypeEntry>& registry() {
    static std::map<std::string, TypeEntry> m = baseTypes();
    return m;
}
std::set<std::string> baseArithNames() { return {"__int128", "_Complex", "__complex__", "_Imaginary", "__float128", "_Float16", "__fp16"}; }
std::set<std::string>& arithNames() {
    static std::set<std::string> s = baseArithNames();
    return s;
}
std::set<std::string>& qualMacros() {
    static std::set<std::string> s;
    return s;
}
std::map<std::string, std::pair<std::string, bool>>& variants() {  // variant -> (enum tag, has data)
    static std::map<std::string, std::pair<std::string, bool>> m;
    return m;
}
}  // namespace

void resetTypeNames() {
    registry() = baseTypes();
    arithNames() = baseArithNames();
    qualMacros().clear();
    variants().clear();
}
void declareVariant(const std::string& name, const std::string& tag, bool payload) { variants()[name] = {tag, payload}; }
const std::string& variantEnum(const std::string& name) {
    static const std::string none;
    auto it = variants().find(name);
    return it == variants().end() ? none : it->second.first;
}
bool variantHasPayload(const std::string& name) {
    auto it = variants().find(name);
    return it != variants().end() && it->second.second;
}
void declareQualMacro(const std::string& name) { qualMacros().insert(name); }
bool isQualMacro(const std::string& name) { return qualMacros().contains(name); }
void declareArithType(const std::string& name) { arithNames().insert(name); }
bool arithOpaque(const Type& t) {
    if (t.k != TK::Other) return false;
    if (arithNames().contains(t.c)) return true;  // a vector macro type: `vector(8,unsigned int)`
    std::string word;
    for (size_t i = 0; i <= t.c.size(); i++) {
        if (i < t.c.size() && t.c[i] != ' ') { word += t.c[i]; continue; }
        if (arithNames().contains(word) || word.starts_with("_BitInt(")) return true;
        word.clear();
    }
    return false;
}

bool isKnownTypedef(const std::string& name) { return registry().contains(name); }
bool isStdTypedef(const std::string& name) {  // a standard header's (size_t, FILE), not a short name like u8
    auto it = baseTypes().find(name);
    return it != baseTypes().end() && it->second.spelling == name;
}
bool isTagName(const std::string& name) {
    auto it = registry().find(name);
    return it != registry().end() && it->second.tag;
}
void declareType(const std::string& name, TK k, const std::string& spelling, bool tag, const Type* full) {
    registry()[name] = {k, spelling, tag, full ? std::make_shared<const Type>(*full) : nullptr};
}

void declareHeaderType(const std::string& name, TK k) { declareType(name, k, name, true); }

Type typeOfKind(TK k) {
    switch (k) {
        case TK::Void: return {k, "void"};
        case TK::Bool: return {k, "_Bool"};
        case TK::Char: return {k, "char"};
        case TK::SChar: return {k, "signed char"};
        case TK::UChar: return {k, "unsigned char"};
        case TK::Short: return {k, "short"};
        case TK::UShort: return {k, "unsigned short"};
        case TK::Int: return {k, "int"};
        case TK::UInt: return {k, "unsigned int"};
        case TK::Long: return {k, "long"};
        case TK::ULong: return {k, "unsigned long"};
        case TK::LLong: return {k, "long long"};
        case TK::ULLong: return {k, "unsigned long long"};
        case TK::Float: return {k, "float"};
        case TK::Double: return {k, "double"};
        case TK::LDouble: return {k, "long double"};
        case TK::Str: return {k, "const char*"};
        default: return {k, ""};
    }
}

Type classify(const std::vector<std::string>& words, int ptr) {
    Type t;
    int nlong = 0;
    bool uns = false, sig = false, sh = false, other = false, isEnum = false;
    std::string base, prev;
    TK typedefKind = TK::Unknown;
    std::shared_ptr<const Type> fullType;
    static const std::set<std::string> quals = {"const",     "volatile",  "restrict",   "_Atomic",   "register",
                                                "inline",    "__inline",  "__inline__", "__restrict", "_Noreturn",
                                                "_Thread_local", "__thread", "thread_local"};
    for (auto& w : words) {
        const size_t paren = w.find('(');
        // _Alignas(..), __attribute__((..)): kept as written. Not `std::function<int()>`, which is the type
        if (paren != std::string::npos && w.find('<') > paren) {
            t.c += (t.c.empty() ? "" : " ") + w;
            if (w.starts_with("_BitInt(")) other = true;  // an integer only C knows the rules of
            continue;
        }
        bool afterKeyword = prev == "struct" || prev == "union" || prev == "enum";
        std::string spelled = w;
        if (!afterKeyword && !quals.contains(w) && !isQualMacro(w)) {
            auto it = registry().find(w);
            if (it != registry().end()) spelled = it->second.spelling;
        }
        t.c += (t.c.empty() ? "" : " ") + spelled;
        prev = w;

        if (quals.contains(w) || isQualMacro(w)) continue;
        if (afterKeyword) { other = true; continue; }
        if (w == "long") nlong++;
        else if (w == "unsigned") uns = true;
        else if (w == "signed") sig = true;
        else if (w == "short") sh = true;
        else if (w == "enum") isEnum = true;
        else if (w == "struct" || w == "union") other = true;
        else if (w == "char" || w == "int" || w == "float" || w == "double" || w == "void" || w == "_Bool") base = w;
        else if (isKnownTypedef(w)) { typedefKind = registry().at(w).k; fullType = registry().at(w).full; }
        else other = true;  // unknown typedefs
    }
    t.c += std::string(ptr, '*');

    if (ptr > 0) {
        bool plainChar = base == "char" && !uns && !sig && nlong == 0 && !other && typedefKind == TK::Unknown;
        t.k = (plainChar && ptr == 1) ? TK::Str : TK::Ptr;
        return t;
    }
    if (fullType) {  // typedef of a function pointer or array: same type, spelled by its name
        Type r = *fullType;
        r.c = t.c;
        r.spelled = true;
        return r;
    }
    if (typedefKind != TK::Unknown) { t.k = typedefKind; return t; }
    if (isEnum) { t.k = TK::Int; return t; }  // enums are ints, as in C
    if (other) { t.k = TK::Other; return t; }
    if (base.empty() && !uns && !sig && !sh && nlong == 0) return t;  // only qualifiers: Unknown (inferred const)

    if (base == "void") t.k = TK::Void;
    else if (base == "_Bool") t.k = TK::Bool;
    else if (base == "char") t.k = uns ? TK::UChar : sig ? TK::SChar : TK::Char;
    else if (base == "float") t.k = TK::Float;
    else if (base == "double") t.k = nlong ? TK::LDouble : TK::Double;
    else if (sh) t.k = uns ? TK::UShort : TK::Short;
    else if (nlong == 0) t.k = uns ? TK::UInt : TK::Int;
    else if (nlong == 1) t.k = uns ? TK::ULong : TK::Long;
    else t.k = uns ? TK::ULLong : TK::LLong;
    return t;
}

Type typeFromC(const std::string& s) {
    int ptr = 0;
    std::string body = s;
    while (!body.empty() && body.back() == '*') { ptr++; body.pop_back(); }
    std::vector<std::string> words;
    std::string cur;
    for (char ch : body) {
        if (ch == ' ') { if (!cur.empty()) words.push_back(cur), cur.clear(); }
        else cur += ch;
    }
    if (!cur.empty()) words.push_back(cur);
    return classify(words, ptr);
}

}  // namespace hn
