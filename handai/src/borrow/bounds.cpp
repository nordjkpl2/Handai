// Sizes known while compiling: indexes and C library calls that go past the end of an array or allocation.
#include "borrow_impl.hpp"

#include <cstdlib>

#include "../common/directive.hpp"

namespace hn {

namespace {

// The bytes of a string literal (adjacent ones included), without the final 0.
long long literalLength(const std::string& text) {
    long long n = 0;
    bool in = false;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '"') { in = !in; continue; }
        if (!in) {
            if (!std::isspace((unsigned char)text[i])) return -1;  // a macro is part of it
            continue;
        }
        if (text[i] == '\\' && i + 1 < text.size()) {
            const char c = text[++i];
            if (c == 'u' || c == 'U') return -1;
            if (c == 'x')
                while (i + 1 < text.size() && std::isxdigit((unsigned char)text[i + 1])) i++;
            else if (c >= '0' && c <= '7')
                for (int k = 0; k < 2 && i + 1 < text.size() && text[i + 1] >= '0' && text[i + 1] <= '7'; k++) i++;
        }
        n++;
    }
    return n;
}

// body reassigns `v` or can skip the rest of an iteration?
bool disturbs(const Expr& e, const VarInfo* v) {
    if (e.k == EK::Assign && e.kids[0]->k == EK::Ident && e.kids[0]->var == v) return true;
    if ((e.k == EK::Postfix || (e.k == EK::Unary && (e.text == "++" || e.text == "--" || e.text == "&"))) &&
        e.kids[0]->k == EK::Ident && e.kids[0]->var == v)
        return true;
    for (auto& k : e.kids)
        if (k && disturbs(*k, v)) return true;
    return false;
}

bool disturbs(const Stmt& s, const VarInfo* v) {
    if (s.k == SK::Break || s.k == SK::Continue || s.k == SK::Return || s.k == SK::Goto) return true;
    if ((s.e && disturbs(*s.e, v)) || (s.step && disturbs(*s.step, v))) return true;
    for (auto& c : s.stmts)
        if (disturbs(*c, v)) return true;
    return (s.init && disturbs(*s.init, v)) || (s.body && disturbs(*s.body, v)) || (s.els && disturbs(*s.els, v));
}

}  // namespace

long long Borrow::sizeOfType(const Type& t) {
    switch (t.k) {
        case TK::Bool: case TK::Char: case TK::SChar: case TK::UChar: return 1;
        case TK::Short: case TK::UShort: return 2;
        case TK::Int: case TK::UInt: case TK::Float: return 4;
        case TK::LLong: case TK::ULLong: case TK::Double: return 8;
        default: return 0;  // long, pointers, structs: depends on the target
    }
}

// Enumerators and `#define NAME 4`.
void Borrow::collectConsts() {
    for (const Directive& d : P_.directives) {
        if (directiveWord(d.text) != "define") continue;
        const std::string name = macroName(d.text);
        size_t at = d.text.find(name, d.text.find("define") + 6);
        if (name.empty() || at == std::string::npos) continue;
        at += name.size();
        if (at >= d.text.size() || d.text[at] == '(') continue;
        const char* body = d.text.c_str() + at;
        char* end = nullptr;
        const long long v = std::strtoll(body, &end, 0);
        if (end == body) continue;
        while (*end == 'u' || *end == 'U' || *end == 'l' || *end == 'L') end++;
        while (std::isspace((unsigned char)*end)) end++;
        if (!*end || (end[0] == '/' && (end[1] == '/' || end[1] == '*'))) consts_[name] = v;
    }
    for (auto* list : {&P_.headerItems, &P_.types})
        for (const StmtP& t : *list) {
            if (t->k != SK::Enum) continue;
            long long next = 0;
            bool known = true;
            for (const StmtP& d : t->stmts) {
                if (d->k != SK::Decl) { known = false; continue; }
                if (d->e) known = constant(*d->e, next);
                if (known) consts_[d->name] = next++;
            }
        }
}

bool Borrow::constant(const Expr& e, long long& out) const {
    long long a = 0, b = 0;
    switch (e.k) {
        case EK::Int: out = (long long)std::strtoull(e.text.c_str(), nullptr, 0); return true;
        case EK::Cast: return e.ctype.integral() && constant(*e.kids[0], out);
        case EK::Ident: {
            if (e.var) {
                auto v = constVars_.find(e.var);
                if (v != constVars_.end()) { out = v->second; return true; }
                if (!e.var->isConst) return false;
            }
            auto it = consts_.find(e.text);
            if (it == consts_.end()) return false;
            out = it->second;
            return true;
        }
        case EK::SizeofT: out = sizeOfType(e.ctype); return out > 0;
        case EK::SizeofE: {
            long long n = 0;
            const Type& t = e.kids[0]->type;
            if (e.text != "sizeof") return false;
            if (t.k == TK::Array && arrayLength(*e.kids[0], n)) out = n * sizeOfType(*t.elem);
            else out = sizeOfType(t);
            return out > 0;
        }
        case EK::Unary:
            if ((e.text != "-" && e.text != "~") || !constant(*e.kids[0], a)) return false;
            out = e.text == "-" ? -a : ~a;
            return true;
        case EK::Binary: {
            if (!constant(*e.kids[0], a) || !constant(*e.kids[1], b)) return false;
            const std::string& op = e.text;
            if (op == "+") out = a + b;
            else if (op == "-") out = a - b;
            else if (op == "*") out = a * b;
            else if (op == "/" && b) out = a / b;
            else if (op == "%" && b) out = a % b;
            else if (op == "<<" && b >= 0 && b < 63) out = a << b;
            else if (op == ">>" && b >= 0 && b < 63) out = a >> b;
            else return false;
            return true;
        }
        default: return false;
    }
}

bool Borrow::arrayLength(const Expr& base, long long& out) const {
    if (base.type.k != TK::Array) return false;
    if (base.type.len) return constant(*base.type.len, out);
    if (base.k != EK::Ident || !base.var) return false;
    auto it = lengths_.find(base.var);
    if (it == lengths_.end()) return false;
    out = it->second;
    return true;
}

// `malloc(n * sizeof(T))`, `calloc(n, sizeof(T))`: how many T.
void Borrow::countAlloc(const Expr& alloc, int id) {
    ObjInfo& info = info_[(size_t)id];
    info.count = -1;
    const std::string name = cName(alloc);
    long long n = 0;
    auto sized = [&](const Expr& size, const Expr* count) {
        if (size.k != EK::SizeofT) return false;
        if (count && !constant(*count, n)) return false;
        info.count = count ? n : 1;
        info.elem = size.ctype.c;
        return true;
    };
    if (name == "calloc" && alloc.kids.size() == 3) {
        sized(*alloc.kids[2], alloc.kids[1].get());
        return;
    }
    if (name != "malloc" || alloc.kids.size() != 2) return;
    const Expr& a = *alloc.kids[1];
    if (a.k == EK::Binary && a.text == "*" && (sized(*a.kids[1], a.kids[0].get()) || sized(*a.kids[0], a.kids[1].get()))) return;
    if (sized(a, nullptr)) return;
    if (constant(a, n)) {
        info.count = n;
        info.elem = "char";
    }
}

void Borrow::indexBounds(const Expr& e) {
    const Expr& base = *e.kids[0];
    long long len = 0;
    std::string what;
    if (arrayLength(base, len)) {
        if (base.k == EK::Member && len <= 1) return;  // the old "struct hack": `char data[1]` at the end
        what = base.k == EK::Ident ? "'" + base.text + "'" : "the array";
    } else {
        Place p;
        if (!base.type.ptrlike() || !placeOf(base, p)) return;
        const Held* h = heldAt(p);
        if (!h || h->objs.size() != 1 || h->interior) return;
        const ObjInfo& info = info_[(size_t)*h->objs.begin()];
        if (info.count < 0 || base.type.c != info.elem + "*") return;
        len = info.count;
        what = "the memory of '" + named(p) + "'";
    }
    if (len <= 0) return;
    const long long end = taking_ ? len + 1 : len;  // `&a[n]` one past the end is legal
    const Expr& at = *e.kids[1];
    const std::string size = " (it has " + std::to_string(len) + " element" + (len == 1 ? ")" : "s)");
    long long k = 0;
    if (constant(at, k)) {
        if (k < 0 || k >= end) herr(e.loc, "index " + std::to_string(k) + " is outside " + what + size);
        return;
    }
    // `a[i]`, `a[i + 1]` with `i` the counter of a loop with constant limits, and no `if` in between
    const Expr* i = &at;
    long long off = 0;
    if (at.k == EK::Binary && (at.text == "+" || at.text == "-") && constant(*at.kids[1], off)) {
        i = at.kids[0].get();
        if (at.text == "-") off = -off;
    }
    if (i->k != EK::Ident || !i->var || cond_) return;
    auto r = ranges_.find(i->var);
    if (r == ranges_.end() || r->second.branch != branch_) return;
    if (r->second.hi + off >= end)
        hwarn(e.loc, "this index goes up to " + std::to_string(r->second.hi + off) + ", outside " + what + size);
    else if (r->second.lo + off < 0)
        hwarn(e.loc, "this index goes down to " + std::to_string(r->second.lo + off) + ", outside " + what + size);
}

void Borrow::libraryBounds(const Expr& call, const std::string& name) {
    const size_t n = call.kids.size() - 1;
    auto arg = [&](size_t i) -> const Expr& { return *call.kids[i + 1]; };
    // bytes of a destination of known size
    auto room = [&](const Expr& e, long long& out) {
        long long len = 0;
        const Expr& x = stripCasts(e);
        if (arrayLength(x, len)) {
            out = len * sizeOfType(*x.type.elem);
            return out > 0;
        }
        Place p;
        if (!x.type.ptrlike() || !placeOf(x, p)) return false;
        const Held* h = heldAt(p);
        if (!h || h->objs.size() != 1 || h->interior) return false;
        const ObjInfo& info = info_[(size_t)*h->objs.begin()];
        if (info.count < 0) return false;
        out = info.count * (info.elem == "char" ? 1 : sizeOfType(typeFromC(info.elem)));
        return out > 0;
    };
    auto check = [&](const Expr& dst, long long need) {
        long long have = 0;
        if (room(dst, have) && need > have)
            hwarn(call.loc, name + "() uses " + std::to_string(need) + " bytes here, but the memory has " + std::to_string(have));
    };

    if (name == "gets") hwarn(call.loc, "gets() cannot know the size of the buffer: use fgets()");
    if ((name == "scanf" && n >= 1) || ((name == "fscanf" || name == "sscanf") && n >= 2)) {
        const Expr& fmt = arg(name == "scanf" ? 0 : 1);
        if (fmt.k == EK::Str && (fmt.text.find("%s") != std::string::npos || fmt.text.find("%[") != std::string::npos))
            hwarn(call.loc, name + "() with '%s' reads without a limit: give the size, as in %31s");
    }
    long long k = 0;
    if ((name == "strcpy" || name == "strcat") && n == 2 && arg(1).k == EK::Str) {
        const long long len = literalLength(arg(1).text);
        if (len >= 0) check(arg(0), len + 1);
    }
    if ((name == "memcpy" || name == "memmove" || name == "memset" || name == "memcmp" || name == "strncpy") && n == 3 &&
        constant(arg(2), k)) {
        check(arg(0), k);
        if (name != "memset" && name != "strncpy") check(arg(1), k);
    }
    if (name == "snprintf" && n >= 2 && constant(arg(1), k)) check(arg(0), k);
    if (name == "fgets" && n == 3 && constant(arg(1), k)) check(arg(0), k);
}

// `for (i = 0; i < 8; i++)` with a body that leaves `i` alone and runs every turn to the end.
bool Borrow::loopRange(const Stmt& s, const VarInfo*& v, Range& r) const {
    if (s.k != SK::For || !s.init || !s.e || !s.step) return false;
    const Expr* from = nullptr;
    v = nullptr;
    if (s.init->k == SK::Decl) {
        v = s.init->var;
        from = s.init->e.get();
    } else if (s.init->k == SK::Expr && s.init->e->k == EK::Assign && s.init->e->text == "=") {
        v = s.init->e->kids[0]->var;
        from = s.init->e->kids[1].get();
    }
    long long lo = 0, hi = 0, by = 0;
    if (!v || !from || !constant(*from, lo)) return false;
    const Expr& c = *s.e;
    if (c.k != EK::Binary || (c.text != "<" && c.text != "<=" && c.text != "!=") || c.kids[0]->k != EK::Ident ||
        c.kids[0]->var != v || !constant(*c.kids[1], hi))
        return false;
    const Expr& step = *s.step;
    const bool one = ((step.k == EK::Postfix || step.k == EK::Unary) && step.text == "++") ||
                     (step.k == EK::Assign && step.text == "+=" && constant(*step.kids[1], by) && by == 1);
    if (!one || step.kids[0]->k != EK::Ident || step.kids[0]->var != v) return false;
    if (c.text != "<=") hi--;
    if (hi < lo || disturbs(*s.body, v)) return false;
    r = {lo, hi, branch_};
    return true;
}

}  // namespace hn
