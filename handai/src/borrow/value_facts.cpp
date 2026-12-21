// What the walk needs to know about values, expressions and C library functions.
#include "borrow_impl.hpp"

#include <algorithm>

namespace hn {

void unite(Origins& a, const Origins& b) { a.insert(b.begin(), b.end()); }

namespace {

std::set<int> heldIds(const Flow& f) {
    std::set<int> ids;
    for (auto& [place, h] : f.p) ids.insert(h.objs.begin(), h.objs.end());
    return ids;
}

}  // namespace

// Two paths meet. What is true on only one of them becomes "maybe".
void joinMemory(Flow& r, const Flow& b) {
    const std::set<int> inA = heldIds(r), inB = heldIds(b);
    for (auto& [id, y] : b.o) {
        auto it = r.o.find(id);
        if (it == r.o.end()) { r.o[id] = y; continue; }
        Obj& x = it->second;
        // paths where it's unreferenced or NULL say nothing about its state
        if (!inB.contains(id) || y.absent) { x.lastLine = std::max(x.lastLine, y.lastLine); continue; }
        if (!inA.contains(id) || x.absent) { const int line = x.lastLine; x = y; x.lastLine = std::max(line, y.lastLine); continue; }
        if (x.life != y.life) x.life = Life::Maybe;
        if (x.guard != y.guard || x.ifTrue != y.ifTrue || x.ifFalse != y.ifFalse) {  // linked to different tests
            x.guard.clear();
            x.ifTrue = x.ifFalse = nullptr;
        }
        if (!x.freedAt.line) { x.freedAt = y.freedAt; x.freedBy = y.freedBy; }
        x.escaped |= y.escaped;
        x.told |= y.told;
        x.lastLine = std::max(x.lastLine, y.lastLine);
    }
    for (auto& [place, y] : b.p) {
        auto it = r.p.find(place);
        if (it == r.p.end()) {
            Held& x = r.p[place] = y;
            x.unknown = true;
            x.null = false;
            x.releases.clear();
            if (x.given == Given::No) x.given = Given::Maybe;
            continue;
        }
        Held& x = it->second;
        x.objs.insert(y.objs.begin(), y.objs.end());
        x.unknown |= y.unknown;
        x.interior |= y.interior;
        x.null &= y.null;
        if (x.given != y.given) x.given = Given::Maybe;
        if (x.notHeap != y.notHeap) x.notHeap.clear();
        if (x.maybeNew.empty()) x.maybeNew = y.maybeNew;
        if (x.releases != y.releases) x.releases.clear();
    }
    for (auto& [place, x] : r.p)
        if (!b.p.contains(place)) {
            x.unknown = true;
            x.null = false;
            x.releases.clear();
            if (x.given == Given::No) x.given = Given::Maybe;
        }
    for (auto& d : b.dangles) r.dangles.insert(d);
}

void keepGiven(Flow& into, const Flow& from) {
    if (!into.live || !from.live) return;
    for (auto& [p, h] : into.p) {
        auto it = from.p.find(p);
        if (it == from.p.end() || it->second.given == Given::Yes) h.given = Given::Yes;
    }
}

Flow join(const Flow& a, const Flow& b) {
    if (!a.live) return b;
    if (!b.live) return a;
    Flow r = a;
    joinMemory(r, b);
    std::erase_if(r.ints, [&](const auto& n) { auto o = b.ints.find(n.first); return o == b.ints.end() || o->second != n.second; });
    std::erase_if(r.flags, [&](const auto& f) {
        auto o = b.flags.find(f.first);
        return o == b.flags.end() || o->second.key != f.second.key || o->second.ifTrue != f.second.ifTrue ||
               o->second.ifFalse != f.second.ifFalse;
    });
    for (auto& [var, y] : b.v) {
        auto it = r.v.find(var);
        if (it == r.v.end()) { r.v[var] = y; continue; }
        VState& x = it->second;
        if (y.moved && !x.moved) { x.moved = true; x.movedAt = y.movedAt; }
        x.dropped |= y.dropped;
        unite(x.borrows, y.borrows);
        if (x.poison.empty()) { x.poison = y.poison; x.poisonIsError = y.poisonIsError; }
    }
    return r;
}

bool carries(const Type& t) {  // can a value of this type point somewhere?
    switch (t.k) {
        case TK::Ptr: case TK::Str: case TK::Slice: case TK::Owned: case TK::Other: case TK::Unknown: return true;
        case TK::Array: return carries(*t.elem);
        default: return false;
    }
}

const Expr& stripCasts(const Expr& e) {
    const Expr* p = &e;
    while (p->k == EK::Cast) p = p->kids[0].get();
    return *p;
}

// Called by name, not a variable or one of our functions.
std::string cName(const Expr& call) {
    const Expr& c = *call.kids[0];
    return (call.target && call.target->body && !call.target->fromHeader) || c.k != EK::Ident || c.var ? "" : c.text;
}

bool isNullValue(const Expr& e) {
    const Expr& x = stripCasts(e);
    return (x.k == EK::Ident && !x.var && (x.text == "NULL" || x.text == "nullptr")) || (x.k == EK::Int && x.text == "0");
}

bool isOffset(const Expr& e) {
    if (e.k != EK::Member && e.k != EK::Index && !(e.k == EK::Unary && e.text == "*")) return false;
    const bool through = e.k == EK::Unary || (e.k == EK::Member ? e.text == "->" : e.kids[0]->type.k != TK::Array);
    return through ? isNullValue(*e.kids[0]) : isOffset(*e.kids[0]);
}

std::string releaserOf(const std::string& n) {
    static const std::map<std::string, std::string> names = {
        {"malloc", "free"},   {"calloc", "free"},        {"realloc", "free"}, {"strdup", "free"},
        {"strndup", "free"},  {"_strdup", "free"},       {"aligned_alloc", "free"},
        {"fopen", "fclose"},  {"tmpfile", "fclose"},     {"fdopen", "fclose"}, {"popen", "pclose"}, {"_popen", "_pclose"}};
    auto it = names.find(n);
    return it == names.end() ? "" : it->second;
}

bool isAlloc(const Expr& e) {
    const Expr& x = stripCasts(e);
    return x.k == EK::Call && !releaserOf(cName(x)).empty();
}

// C library functions that use a pointer during the call and do not keep it.
bool keepsNothing(const std::string& n) {
    static const std::set<std::string> names = {
        "printf", "fprintf", "sprintf", "snprintf", "vprintf", "puts", "fputs", "putchar", "fputc", "putc", "perror",
        "scanf", "fscanf", "sscanf", "fgets", "gets_s", "fread", "fwrite", "fflush", "fclose", "fseek", "ftell",
        "memcpy", "memmove", "memset", "memcmp", "memchr", "strlen", "strnlen", "strcpy", "strncpy", "strcat",
        "strncat", "strcmp", "strncmp", "fgetc", "getc", "ungetc", "rewind", "feof", "ferror", "clearerr", "pclose", "_pclose", "gets", "strchr", "strrchr", "strstr", "strtok", "strspn", "strcspn", "strpbrk",
        "atoi", "atol", "atoll", "atof", "strtol", "strtoul", "strtoll", "strtoull", "strtod", "strtof",
        "qsort", "bsearch", "fopen", "remove", "rename", "getenv", "system", "assert", "read", "write",
        "isalpha", "isdigit", "isspace", "toupper", "tolower", "sizeof", "offsetof", "va_arg", "va_start", "va_end"};
    return names.contains(n);
}

bool isLambda(const Expr& e) { return e.k == EK::Raw && !e.text.empty() && e.text[0] == '['; }

// C++ methods that only read the object (`v.size()`); any other method call is taken as a change.
bool readsOnly(const std::string& m) {
    static const std::set<std::string> names = {
        "size", "length", "empty", "capacity", "max_size", "begin", "end", "cbegin", "cend", "rbegin", "rend",
        "find", "count", "contains", "at", "front", "back", "data", "c_str", "substr", "compare", "starts_with",
        "ends_with", "lower_bound", "upper_bound", "equal_range", "load", "get", "value", "has_value", "test",
        "joinable", "get_id", "native_handle"};
    return names.contains(m);
}

// `n++`, `--n`, `n = `, `n += `, `s.x = `, `a[i] = `, `v.push_back(x)`, `&n` passed on, in C++ source text.
// shortcut: text, not a parse; `n` given to a `T&` parameter (`f(n)`) is not seen; use headers when they are read.
bool writesName(const std::string& s, const std::string& n) {
    auto word = [](char c) { return std::isalnum((unsigned char)c) || c == '_'; };
    const size_t from = s.starts_with("[") ? s.find(']') : 0;  // past a lambda's captures: `[&n]` is not `&n`
    for (size_t i = s.find(n, from == std::string::npos ? 0 : from); i != std::string::npos; i = s.find(n, i + 1)) {
        const size_t end = i + n.size();
        if ((i && (word(s[i - 1]) || s[i - 1] == '.' || s[i - 1] == '>' || s[i - 1] == ':')) || (end < s.size() && word(s[end])))
            continue;
        size_t b = i;
        while (b && s[b - 1] == ' ') b--;
        if (b >= 2 && (s.compare(b - 2, 2, "++") == 0 || s.compare(b - 2, 2, "--") == 0)) return true;
        if (b >= 1 && s[b - 1] == '&' && (b < 2 || s[b - 2] != '&')) {  // `&n`, not `a & n` or `a && n`
            size_t p = b - 1;
            while (p && s[p - 1] == ' ') p--;
            if (!p || !(word(s[p - 1]) || s[p - 1] == ')' || s[p - 1] == ']')) return true;
        }
        size_t j = end;
        std::string method;  // the member just passed, if any
        for (;;) {  // past `.x`, `->x`, `[..]`, `.f(..)` that only reads
            while (j < s.size() && s[j] == ' ') j++;
            if (j < s.size() && s[j] == '(' && !method.empty()) {
                if (!readsOnly(method)) return true;
                for (int d = 0; j < s.size(); j++)
                    if (s[j] == '(') d++;
                    else if (s[j] == ')' && --d == 0) break;
                j++;
                method.clear();
                continue;
            }
            method.clear();
            if (j < s.size() && s[j] == '.') j++;
            else if (s.compare(j, 2, "->") == 0) j += 2;
            else if (j < s.size() && s[j] == '[') {
                for (int d = 0; j < s.size(); j++)
                    if (s[j] == '[') d++;
                    else if (s[j] == ']' && --d == 0) break;
                j++;
                continue;
            } else break;
            while (j < s.size() && s[j] == ' ') j++;
            const size_t m = j;
            while (j < s.size() && word(s[j])) j++;
            method = s.substr(m, j - m);
        }
        const std::string r = s.substr(j, 3);
        if (r.starts_with("++") || r.starts_with("--") || r.starts_with("<<=") || r.starts_with(">>=")) return true;
        if (r.size() >= 2 && r[0] == '=' && r[1] != '=') return true;
        if (r.size() >= 2 && r[1] == '=' && std::string("+-*/%&|^").find(r[0]) != std::string::npos) return true;
    }
    return false;
}

bool isReference(const Type& t) { return t.k == TK::Other && !t.c.empty() && t.c.back() == '&'; }

// `std::vector<int*>`, `std::vector<std::function<void()>>`, `std::map<int, std::string_view>`: what they are given
// they keep as it is. `std::vector<std::string>` copies the characters.
bool keepsPointers(const Type& t) {
    const size_t a = t.k == TK::Other ? t.c.find('<') : std::string::npos;
    if (a == std::string::npos) return false;
    const std::string args = t.c.substr(a);
    for (const char* w : {"*", "function<", "string_view", "span<", "reference_wrapper<"})
        if (args.contains(w)) return true;
    return false;
}

// Their result is memory of the library's own, never what they were given.
bool givesItsOwn(const std::string& n) {
    return n == "localtime" || n == "gmtime" || n == "localtime64" || n == "_localtime64" || n == "_gmtime64" ||
           n == "getenv" || n == "strerror" || n == "setlocale" ||
           // Windows handles and views: a path or handle goes in, an OS object comes out
           n == "CreateFileA" || n == "CreateFileW" || n == "CreateFileMappingA" || n == "CreateFileMappingW" ||
           n == "MapViewOfFile";
}

bool neverReturns(const std::string& n) {
    return n == "exit" || n == "abort" || n == "_Exit" || n == "_exit" || n == "quick_exit" || n == "longjmp" ||
           n == "_assert" || n == "_wassert" || n == "__assert_fail" || n == "__assert_rtn";
}

bool mentions(const Expr& e, const std::set<const VarInfo*>& vars) {
    if (e.k == EK::Ident && e.var && vars.contains(e.var)) return true;
    for (auto& k : e.kids)
        if (k && mentions(*k, vars)) return true;
    return false;
}

bool mentions(const Stmt& s, const std::set<const VarInfo*>& vars) {
    if ((s.e && mentions(*s.e, vars)) || (s.step && mentions(*s.step, vars))) return true;
    if (s.k == SK::Decl && s.var && vars.contains(s.var)) return true;
    for (const VarInfo* v : s.copied)
        if (vars.contains(v)) return true;
    for (auto& c : s.stmts)
        if (mentions(*c, vars)) return true;
    return (s.init && mentions(*s.init, vars)) || (s.body && mentions(*s.body, vars)) || (s.els && mentions(*s.els, vars));
}

static bool keptByCpp(const Expr& e, const std::set<const VarInfo*>& vars) {
    if (e.k == EK::Raw) return mentions(e, vars);
    for (auto& k : e.kids)
        if (k && keptByCpp(*k, vars)) return true;
    return false;
}

// lambda/ctor/copied C++ naming it may hold it past this statement
bool keptByCpp(const Stmt& s, const std::set<const VarInfo*>& vars) {
    for (const VarInfo* v : s.copied)
        if (vars.contains(v)) return true;
    if ((s.e && keptByCpp(*s.e, vars)) || (s.step && keptByCpp(*s.step, vars))) return true;
    for (auto& c : s.stmts)
        if (keptByCpp(*c, vars)) return true;
    return (s.init && keptByCpp(*s.init, vars)) || (s.body && keptByCpp(*s.body, vars)) ||
           (s.els && keptByCpp(*s.els, vars));
}

void addUnique(std::vector<VarInfo*>& v, const VarInfo* x) {
    VarInfo* m = const_cast<VarInfo*>(x);
    if (std::find(v.begin(), v.end(), m) == v.end()) v.push_back(m);
}

}  // namespace hn
