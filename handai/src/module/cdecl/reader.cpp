// Reads declarations from preprocessed headers (`cc -E -dD`). Just names and types: bodies, initializers
// and anything weird get skipped. No global state, so headers never change how the program parses.
#include "reader.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace hn {

namespace {

// Words that say nothing about the type.
const std::set<std::string> kIgnored = {
    "extern",       "static",      "inline",        "__inline",     "__inline__",  "__forceinline", "_Noreturn",
    "register",     "auto",        "__thread",      "_Thread_local", "volatile",   "__volatile__",  "restrict",
    "__restrict",   "__restrict__", "__extension__", "__unaligned", "__cdecl",     "__stdcall",     "__fastcall",
    "__thiscall",   "__vectorcall", "__ptr32",      "__ptr64",      "__uptr",      "__sptr",        "__w64",
    "_cdecl",       "_stdcall",    "__crt_bsearch", "_Nonnull",     "_Nullable",   "_Null_unspecified"};
// Words followed by a group in parentheses that is skipped.
const std::set<std::string> kGrouped = {"__attribute__", "__attribute", "__declspec", "_Alignas",  "__asm__",
                                        "__asm",         "asm",         "__pragma",   "_Pragma"};

// A type being built. `fn` set: a function type, not yet behind a pointer.
struct CT {
    Type t;
    std::shared_ptr<const FuncSig> fn;
};

struct Skip {};  // this declaration is beyond us

class Reader {
public:
    Reader(std::vector<Tok> tokens, CDecls& d) : t_(std::move(tokens)), d_(d) {}

    void run() {
        while (at().k) {
            if (accept(";") || accept("}")) continue;
            const size_t start = p_;
            try {
                declaration();
            } catch (const Skip&) {
                p_ = start;
                resync();
            }
        }
    }

private:
    std::vector<Tok> t_;
    size_t p_ = 0;
    CDecls& d_;
    std::map<std::string, CT> typedefs_;
    int anon_ = 0, depth_ = 0;

    const Tok& at(size_t k = 0) const {
        static const Tok end{"", 0};
        return p_ + k < t_.size() ? t_[p_ + k] : end;
    }
    bool is(const char* s, size_t k = 0) const { return at(k).s == s; }
    bool accept(const char* s) {
        if (!is(s)) return false;
        p_++;
        return true;
    }
    void expect(const char* s) {
        if (!accept(s)) throw Skip{};
    }

    // From an opening bracket to past the one that closes it.
    void skipGroup() {
        int depth = 0;
        do {
            if (!at().k) throw Skip{};
            if (is("(") || is("[") || is("{")) depth++;
            else if (is(")") || is("]") || is("}")) depth--;
            p_++;
        } while (depth > 0);
    }

    // An initializer or a bit-field width: up to `,` `;` or the closing bracket around it.
    void skipValue() {
        while (at().k && !is(",") && !is(";") && !is("}") && !is(")")) {
            if (is("(") || is("[") || is("{")) skipGroup();
            else p_++;
        }
    }

    void resync() {
        int depth = 0;
        while (at().k) {
            if (is("{") || is("(") || is("[")) depth++;
            else if (is("}") || is(")") || is("]")) {
                depth--;
                if (depth <= 0 && is("}")) { p_++; return; }
            } else if (depth <= 0 && is(";")) {
                p_++;
                return;
            }
            p_++;
        }
    }

    bool attributes() {
        bool any = false;
        for (;;) {
            if (at().k == 'i' && kGrouped.count(at().s)) {
                p_++;
                while (is("volatile") || is("__volatile__")) p_++;
                if (is("(")) skipGroup();
            } else if (is("[") && is("[", 1)) {
                skipGroup();
            } else if (at().k == 'i' && kIgnored.count(at().s)) {
                p_++;
            } else {
                return any;
            }
            any = true;
        }
    }

    void declaration() {
        if (is("extern") && at(1).k == 's') {  // `extern "C" {`
            p_ += 2;
            accept("{");
            return;
        }
        if (is("_Static_assert") || is("static_assert")) {
            p_++;
            skipGroup();
            return;
        }
        bool isTypedef = false, constant = false;
        CT base = specifiers(isTypedef, constant);
        if (accept(";")) return;
        for (;;) {
            std::string name;
            CT ct = declarator(base, name);
            attributes();
            if (name.empty()) throw Skip{};
            if (isTypedef) addTypedef(name, ct);
            else if (ct.fn) d_.funcs[name] = ct.fn;
            else d_.vars[name] = ct.t;
            if (accept("=")) skipValue();
            if (is("{")) {  // the body of an inline function
                skipGroup();
                return;
            }
            if (!accept(",")) break;
        }
        expect(";");
    }

    void addTypedef(const std::string& name, CT ct) {
        const std::string old = ct.t.c;
        ct.t.c = name;
        ct.t.spelled = true;
        typedefs_[name] = ct;
        d_.typedefs[name] = ct.t;
        if (ct.t.k == TK::Other) {  // a struct under another name
            std::string key = old.compare(0, 6, "const ") == 0 ? old.substr(6) : old;
            auto a = d_.aliases.find(key);
            if (a != d_.aliases.end()) key = a->second;
            if (key != name) d_.aliases[name] = key;
        }
    }

    CT specifiers(bool& isTypedef, bool& constant) {
        int longs = 0;
        bool uns = false, sig = false, sh = false, any = false;
        std::string base;
        CT named;
        for (;;) {
            if (attributes()) continue;
            const Tok& x = at();
            if (x.k != 'i') break;
            const std::string& w = x.s;
            if (w == "typedef") { isTypedef = true; p_++; continue; }
            if (w == "const" || w == "__const") { constant = true; p_++; continue; }
            if (w == "_Atomic") {
                p_++;
                if (is("(")) { skipGroup(); named.t = {}; any = true; }
                continue;
            }
            if (w == "long") { longs++; any = true; p_++; continue; }
            if (w == "short" || w == "__int16") { sh = true; any = true; p_++; continue; }
            if (w == "unsigned") { uns = true; any = true; p_++; continue; }
            if (w == "signed" || w == "__signed__") { sig = true; any = true; p_++; continue; }
            if (w == "__int64") { longs = 2; any = true; p_++; continue; }
            if (w == "__int8") { base = "char"; sig = !uns; any = true; p_++; continue; }
            if (w == "void" || w == "char" || w == "int" || w == "float" || w == "double" || w == "_Bool" || w == "__int32") {
                if (w != "__int32" && !(w == "int" && base == "char")) base = w;
                any = true;
                p_++;
                continue;
            }
            if (w == "__int128" || w == "_Complex" || w == "__complex__" || w == "_Float16" || w == "__float128" || w == "_Float128" ||
                w == "__fp16" || w == "__builtin_va_list" || w == "__bf16" || w == "__mfloat8") {
                named.t = {TK::Other, w};
                any = true;
                p_++;
                continue;
            }
            if ((w == "struct" || w == "union" || w == "enum") && !any) {
                named.t = tagged();
                any = true;
                continue;
            }
            if (w == "__typeof__" || w == "__typeof" || w == "typeof") {
                p_++;
                skipGroup();
                named.t = {};
                any = true;
                continue;
            }
            if (!any) {
                auto it = typedefs_.find(w);
                if (it != typedefs_.end()) named = it->second;
                else if (at(1).k == 'i' || is("*", 1)) named.t = {TK::Other, w};  // a compiler's own type
                else break;
                any = true;
                p_++;
                continue;
            }
            break;
        }
        if (!any) throw Skip{};
        CT r = named;
        if (base.empty() && !uns && !sig && !sh && !longs) {
            if (constant && !r.fn && r.t.c.compare(0, 6, "const ") != 0) r.t.c = "const " + r.t.c;
            return r;
        }
        TK k;
        if (base == "void") k = TK::Void;
        else if (base == "_Bool") k = TK::Bool;
        else if (base == "char") k = uns ? TK::UChar : sig ? TK::SChar : TK::Char;
        else if (base == "float") k = TK::Float;
        else if (base == "double") k = longs ? TK::LDouble : TK::Double;
        else if (sh) k = uns ? TK::UShort : TK::Short;
        else if (longs == 0) k = uns ? TK::UInt : TK::Int;
        else if (longs == 1) k = uns ? TK::ULong : TK::Long;
        else k = uns ? TK::ULLong : TK::LLong;
        r.t = typeOfKind(k);
        r.fn = nullptr;
        if (constant) r.t.c = "const " + r.t.c;
        return r;
    }

    // `struct tag`, `union { ... }`, `enum e { A, B }`.
    Type tagged() {
        const std::string kw = at().s;
        p_++;
        attributes();
        std::string tag;
        if (at().k == 'i') { tag = at().s; p_++; }
        if (is(":") && kw == "enum") {  // `enum e : unsigned`
            p_++;
            bool td = false, c = false;
            specifiers(td, c);
        }
        const bool body = is("{");
        if (tag.empty() && !body) throw Skip{};
        // an anonymous one gets a name that C cannot write: a value of it is declared with the compiler's inference
        const std::string key = kw + " " + (tag.empty() ? "<" + std::to_string(++anon_) + ">" : tag);
        if (body) {
            if (++depth_ > 64) throw Skip{};
            p_++;
            if (kw == "enum") enumBody();
            else structBody(key, tag, kw == "union");
            depth_--;
            attributes();
        }
        if (kw == "enum") return {TK::Int, tag.empty() ? "int" : key};
        return {TK::Other, key};
    }

    void enumBody() {
        while (!accept("}")) {
            attributes();
            if (at().k != 'i') throw Skip{};
            d_.vars[at().s] = typeOfKind(TK::Int);
            d_.constants.insert(at().s);
            p_++;
            attributes();
            if (accept("=")) skipValue();
            if (!accept(",") && !is("}")) throw Skip{};
        }
    }

    void structBody(const std::string& key, const std::string& tag, bool isUnion) {
        auto s = std::make_shared<Stmt>();
        s->k = SK::Struct;
        s->name = tag;
        s->isUnion = isUnion;
        while (!accept("}")) {
            if (!at().k) throw Skip{};
            if (accept(";")) continue;
            if (is("_Static_assert") || is("static_assert")) {
                p_++;
                skipGroup();
                continue;
            }
            bool td = false, constant = false;
            const CT base = specifiers(td, constant);
            if (accept(";")) {  // an anonymous member: its fields belong here
                auto it = d_.structs.find(base.t.c);
                if (base.t.k == TK::Other && base.t.c.find('<') != std::string::npos && it != d_.structs.end())
                    for (const StmtP& m : it->second->stmts) s->stmts.push_back(copyField(*m));
                continue;
            }
            for (;;) {
                std::string name;
                CT ct = is(":") ? base : declarator(base, name);
                attributes();
                if (accept(":")) skipValue();
                attributes();
                if (!name.empty()) {
                    auto f = std::make_unique<Stmt>();
                    f->k = SK::Decl;
                    f->name = name;
                    f->type = ct.t;
                    s->stmts.push_back(std::move(f));
                }
                if (!accept(",")) break;
            }
            if (!is("}")) expect(";");
        }
        d_.structs[key] = std::move(s);
    }

    static StmtP copyField(const Stmt& m) {
        auto f = std::make_unique<Stmt>();
        f->k = m.k;
        f->name = m.name;
        f->type = m.type;
        return f;
    }

    static CT pointerTo(const CT& in, const std::string& quals) {
        CT r;
        if (in.fn) {  // pointer to a function
            r.t.k = TK::FuncPtr;
            r.t.fn = in.fn;
            r.t.c = in.fn->ret.c + " (*)(...)";
            return r;
        }
        if (in.t.k == TK::FuncPtr || in.t.k == TK::Array) {
            r.t = {TK::Ptr, "void*"};
            return r;
        }
        const bool text = in.t.k == TK::Char;
        r.t = {text ? TK::Str : TK::Ptr, in.t.c + "*"};
        r.t.elem = std::make_shared<Type>(in.t);
        r.t.quals = quals;
        return r;
    }

    // One declarator over `base`: `*name[3]`, `(*name)(int)`, or the same without a name.
    CT declarator(const CT& base, std::string& name) {
        struct Op {
            char k;  // '*', '[', '('
            std::shared_ptr<FuncSig> sig;
        };
        if (++depth_ > 64) throw Skip{};
        std::vector<Op> ops;  // from the name outwards
        direct(ops, name);
        depth_--;
        CT r = base;
        for (size_t i = ops.size(); i-- > 0;) {
            const Op& op = ops[i];
            if (op.k == '*') {
                r = pointerTo(r, "");
            } else if (op.k == '[') {
                if (r.fn) throw Skip{};
                CT a;
                a.t.k = TK::Array;
                a.t.elem = std::make_shared<Type>(r.t);
                a.t.c = r.t.c + "[]";
                r = a;
            } else {
                op.sig->ret = r.t;
                CT f;
                f.fn = op.sig;
                r = f;
            }
        }
        return r;
    }

    template <class Ops>
    void direct(Ops& ops, std::string& name) {
        int stars = 0;
        for (;;) {
            if (attributes() || accept("const") || accept("__const")) continue;
            if (accept("*") || accept("^")) { stars++; continue; }
            break;
        }
        Ops inner;
        if (is("(") && grouping()) {
            p_++;
            direct(inner, name);
            expect(")");
        } else if (at().k == 'i') {
            name = at().s;
            p_++;
        }
        for (auto& op : inner) ops.push_back(op);
        for (;;) {
            attributes();
            if (is("[")) {
                skipGroup();
                ops.push_back({'[', nullptr});
            } else if (is("(")) {
                p_++;
                ops.push_back({'(', parameters()});
            } else {
                break;
            }
        }
        while (stars--) ops.push_back({'*', nullptr});
    }

    // `(` that wraps a declarator, rather than starting a parameter list.
    bool grouping() const {
        const Tok& n = at(1);
        if (n.s == "*" || n.s == "(" || n.s == "^" || n.s == "[") return true;
        if (n.k != 'i') return false;
        if (kGrouped.count(n.s) || n.s == "__cdecl" || n.s == "__stdcall" || n.s == "__fastcall") return true;
        return !isTypeWord(n.s) && at(2).s == ")";  // `int (name)(void)`
    }

    bool isTypeWord(const std::string& w) const {
        static const std::set<std::string> words = {"void",  "char",     "short",   "int",    "long",   "float",
                                                    "double", "signed",  "unsigned", "_Bool", "struct", "union",
                                                    "enum",  "const",    "__int64", "__int32", "__int16", "__int8"};
        return words.count(w) || typedefs_.count(w);
    }

    std::shared_ptr<FuncSig> parameters() {
        auto sig = std::make_shared<FuncSig>();
        if (accept(")")) return sig;
        if (is("void") && is(")", 1)) {
            p_ += 2;
            return sig;
        }
        for (;;) {
            if (accept("...")) {
                sig->variadic = true;
            } else {
                bool td = false, constant = false;
                const CT base = specifiers(td, constant);
                std::string name;
                CT ct = declarator(base, name);
                attributes();
                if (ct.fn) ct = pointerTo(ct, "");
                sig->params.push_back(ct.t);
            }
            if (!accept(",")) break;
        }
        expect(")");
        return sig;
    }
};

}  // namespace

void readCode(std::vector<Tok> tokens, CDecls& d) {
    Reader reader(std::move(tokens), d);
    reader.run();
}

}  // namespace hn
