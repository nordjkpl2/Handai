// The driver of the checks: setup, names a C header provides, scopes.
#include "sema_impl.hpp"

#include <algorithm>
#include <cctype>
#include <tuple>

#include "../common/directive.hpp"

namespace hn {

std::vector<Diag> Sema::run() {
    for (auto& d : P_.directives) directive(d.text);

    for (auto& m : P_.headerMacros) macros_.emplace(m, Type{});
    collectFileNames();

    push();
    // local headers only teach us names: the C compiler checks their contents
    for (auto& t : P_.headerItems) {
        const size_t n = diags_.size();
        guard_ = t->guard + "header";
        curFile_ = t->loc.file;
        stmt(*t, nullptr);
        diags_.resize(n);
    }
    for (auto& v : scopes_.back()) v.warnUnused = false;
    for (auto* list : {&P_.types, &P_.globals})
        for (auto& t : *list) {
            guard_ = t->guard;
            curFile_ = t->loc.file;
            stmt(*t, nullptr);
        }
    for (auto& f : P_.funcs) {
        guard_ = f.guard;
        curFile_ = f.loc.file;
        if (!f.fromHeader) defaults(f);
    }
    // `fn` functions first, so callers see their return type (a call before its `return` is known stays Unknown)
    for (int pass = 0; pass < 2; pass++)
        for (auto& f : P_.funcs) {
            if (f.fromHeader || f.inferRet != (pass == 0)) continue;
            guard_ = f.guard;
            curFile_ = f.loc.file;
            func(f);
            if (f.inferRet && !f.ret.known()) f.ret = typeOfKind(TK::Void);
        }
    pop();

    std::stable_sort(diags_.begin(), diags_.end(), [](const Diag& a, const Diag& b) {
        return std::tie(a.loc.file, a.loc.line, a.loc.col) < std::tie(b.loc.file, b.loc.line, b.loc.col);
    });
    diags_.erase(std::unique(diags_.begin(), diags_.end(),
                             [](const Diag& a, const Diag& b) {
                                 return a.loc.file == b.loc.file && a.loc.line == b.loc.line && a.loc.col == b.loc.col && a.msg == b.msg;
                             }),
                 diags_.end());
    return std::move(diags_);
}

// The files of a program are one C file, but `static` still means "this file only", as in C: a name that two files
// use is renamed in the C for the ones that made it static.
void Sema::collectFileNames() {
    auto note = [&](const std::string& name, int file, bool isStatic) {
        declaredIn_[name].insert(file);
        if (!isStatic) return;
        staticNames_.insert({file, name});
        private_.insert(name);
    };
    for (auto& f : P_.funcs)
        if (!f.fromHeader && f.method.empty()) note(f.name, f.loc.file, f.isStatic);
    for (auto& g : P_.globals)
        if (g->k == SK::Decl && !g->isExtern) note(g->name, g->loc.file, g->isStatic);

    for (auto& f : P_.funcs) {
        const bool isStatic = !f.fromHeader && f.method.empty() && staticNames_.count({f.loc.file, f.name});
        Func*& slot = isStatic ? statics_[{f.loc.file, f.name}] : funcs_[f.name];
        bool overload = P_.cpp && slot && slot->params.size() != f.params.size();
        for (size_t i = 0; P_.cpp && slot && !overload && i < f.params.size(); i++)
            overload = slot->params[i].type.c != f.params[i].type.c;
        if (overload) overloaded_.insert(f.name);  // which one a call means is C++'s to say
        else if (slot && slot->body && f.body && slot->guard == f.guard && !f.fromHeader && !slot->fromHeader)
            err(f.loc, "function '" + f.name + "' is defined twice");
        if (!slot || f.body) slot = &f;
    }
    // a default written on the prototype counts for the definition, and the reverse
    for (auto& f : P_.funcs) {
        Func* main = findFunc(f.name, f.loc);
        if (!main) continue;
        for (size_t i = 0; i < f.params.size() && i < main->params.size(); i++)
            if (f.params[i].def && !main->params[i].def) main->params[i].def = f.params[i].def;
    }
    for (auto& f : P_.funcs)
        if (!f.fromHeader && statics_.count({f.loc.file, f.name}) && clashes(f.name))
            f.name += "__hn" + std::to_string(f.loc.file);
}

bool Sema::clashes(const std::string& n) const {
    auto it = declaredIn_.find(n);
    return it != declaredIn_.end() && it->second.size() > 1;
}

Func* Sema::findFunc(const std::string& n, Loc at) {
    if (overloaded_.count(n)) return nullptr;
    auto s = statics_.find({at.file, n});
    if (s != statics_.end()) return s->second;
    auto it = funcs_.find(n);
    return it == funcs_.end() ? nullptr : it->second;
}

void Sema::undeclared(Loc l, const std::string& n) {
    if (lax() || P_.plainC) return;
    noteMissing(l, n);
    std::string hint;
    if (P_.scriptVars.count(n))
        hint = " ('" + n + "' is local to the top-level code: pass it as a parameter, or declare a typed global like `int " + n + " = 0`)";
    else if (private_.count(n)) hint = " ('" + n + "' is static in another file, so it is private to that file)";
    err(l, "undeclared identifier '" + n + "'" + hint);
}

// `#include` turns on header names; `#define NAME ...` makes NAME known.

void Sema::directive(const std::string& text) {
    size_t i = 1;
    auto skip = [&] { while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) i++; };
    auto word = [&] {
        size_t s = i;
        while (i < text.size() && (std::isalnum((unsigned char)text[i]) || text[i] == '_')) i++;
        return text.substr(s, i - s);
    };
    if (text.empty() || text[0] != '#') return;  // a macro line or asm, kept for the C compiler
    skip();
    const std::string d = word();
    if (d == "include") haveInclude_ = true;
    if (d == "include" && text.find("complex.h") != std::string::npos) haveComplex_ = true;
    if (d != "define") return;
    skip();
    const std::string name = word();
    Type t;
    if (i >= text.size() || text[i] != '(') {  // object-like: a single literal gives the type
        skip();
        std::string body = text.substr(i);
        if (!body.empty() && body[0] == '"' && body.back() == '"') t = typeOfKind(TK::Str);
        else if (!body.empty() && std::isdigit((unsigned char)body[0])) {
            const bool plain = body.find_first_not_of("0123456789abcdefABCDEFxXuUlL") == std::string::npos;
            if (plain) t = intLiteral(body);
            else if (body.find_first_not_of("0123456789.") == std::string::npos) t = typeOfKind(TK::Double);
        }
    }
    macros_[name] = t;
}

Type Sema::known(const Type& t) const {
    if (t.k != TK::Other || !haveInclude_ || t.c.empty()) return t;
    const std::string key = baseKey(t.c);
    if (key.find(' ') != std::string::npos || structs_.count(key)) return t;  // struct/union/enum, or ours
    const auto& names = P_.cheaders.get().typedefs;
    const auto it = names.find(key);
    if (it == names.end()) return t;
    const TK k = it->second.k;
    if (!it->second.num() && k != TK::Str && k != TK::Ptr && k != TK::FuncPtr) return t;
    Type r = it->second;
    r.c = t.c;
    r.spelled = true;
    return taken(r);
}

bool Sema::headerValue(const std::string& n, Type& t) const {
    const CDecls* h = headers();
    if (!h) return false;
    if (auto v = h->vars.find(n); v != h->vars.end()) {
        t = taken(known(v->second));
        return true;
    }
    if (auto f = h->funcs.find(n); f != h->funcs.end()) {
        t = {};
        t.k = TK::FuncPtr;
        t.fn = f->second;
        t.c = f->second->ret.c + " (*)(...)";
        return true;
    }
    if (auto m = h->macros.find(n); m != h->macros.end()) {
        t = taken(known(m->second));
        return true;
    }
    t = {};
    return h->typedefs.count(n) > 0;  // `sizeof(name)`, a macro argument
}

// `optind = 1`: where a header has the variable, C's assignment, not a new variable of ours.
bool Sema::headerLvalue(const std::string& n, Type& t) const {
    const CDecls* h = headers();
    if (!h) return false;
    const auto v = h->vars.find(n);
    if (v != h->vars.end() && !h->constants.count(n)) {
        t = taken(known(v->second));
        return true;
    }
    const auto m = h->macros.find(n);
    if (m == h->macros.end() || h->funcMacros.count(n) || m->second.k == TK::FuncPtr) return false;
    t = taken(known(m->second));
    return true;
}

const Stmt* Sema::headerStruct(const Type& t) const {
    const CDecls* h = headers();
    return h ? h->structFor(baseKey(t.c)) : nullptr;
}

// What hn cannot name but a header gives, the C compiler infers (`__auto_type`).
bool Sema::inferable(Type& t) {
    if (t.k == TK::Void || (t.k == TK::Owned && !t.elem->known())) return false;
    if (P_.cpp && (!t.known() || (t.k == TK::Other && !structOf(t)))) {  // a class, a template: C++ infers it
        t = {TK::Unknown, "auto"};
        return true;
    }
    if (t.known() && (t.k != TK::Other || structOf(t) || opaque(t))) return true;
    if (!haveInclude_) return false;
    if (t.k == TK::Other && t.c.find('<') == std::string::npos &&
        (headerStruct(t) || P_.cheaders.get().typedefs.count(baseKey(t.c))))
        return true;
    t = {TK::Unknown, "__auto_type"};
    return true;
}

// declared by a C header or the compiler, not visible to us

bool Sema::headerName(Loc l, const std::string& n, Type& t) {
    if (n == "__func__" || n == "__FUNCTION__" || n == "__PRETTY_FUNCTION__" || n == "__FILE__") { t = typeOfKind(TK::Str); return true; }
    if (n == "__LINE__") { t = typeOfKind(TK::Int); return true; }
    if (!haveInclude_) return false;
    if (n == "stdin" || n == "stdout" || n == "stderr") { t = {TK::Ptr, "FILE*"}; return true; }
    if (n == "I" && haveComplex_) { t = {TK::Other, "_Complex"}; return true; }
    if (n == "errno") { t = typeOfKind(TK::Int); noteMissing(l, n); return true; }  // glibc: only <errno.h> has it
    // by convention an ALL_CAPS name is a macro (INT_MAX, EOF, EXIT_SUCCESS); the C compiler checks it
    if (n.size() > 1 && std::all_of(n.begin(), n.end(), [](char c) {
            return std::isupper((unsigned char)c) || std::isdigit((unsigned char)c) || c == '_';
        })) {
        t = {};
        noteMissing(l, n);  // none of the included headers has it: another standard header may
        return true;
    }
    return false;
}

void Sema::pop() {
    for (auto& v : scopes_.back())
        if (v.warnUnused && !v.used) warn(v.info->loc, "unused variable '" + v.name + "'");
    scopes_.pop_back();
    while (!held_.empty() && held_.back().depth > scopes_.size()) held_.pop_back();
}

Var* Sema::find(const std::string& n) {
    for (size_t i = scopes_.size(); i-- > 0;) {
        Var* shared = nullptr;
        for (auto& v : scopes_[i]) {
            if (v.name != n) continue;
            if (v.file == curFile_) return &v;  // the file's own `static` comes first
            if (v.file < 0 && !shared) shared = &v;
        }
        if (shared) return shared;
    }
    return nullptr;
}

void Sema::noteMissingTypes(Loc l, const std::string& spelling) {
    std::string w;
    for (size_t i = 0; i <= spelling.size(); i++) {
        const char c = i < spelling.size() ? spelling[i] : ' ';
        if (std::isalnum((unsigned char)c) || c == '_') { w += c; continue; }
        // the generated C always has <stddef.h> (emit_c.cpp)
        const bool stddef = w == "size_t" || w == "ptrdiff_t" || w == "wchar_t" || w == "max_align_t";
        if (!w.empty() && !stddef && isStdTypedef(w)) {
            bool own = false;  // the program's own typedef of that name wins
            for (auto& s : P_.types) own |= s->k == SK::Typedef && s->name == w;
            if (!own) noteMissing(l, w);
        }
        w.clear();
    }
}

VarInfo* Sema::declare(const std::string& n, const Type& t, Loc l, bool warnUnused, bool tentative, int file) {
    noteMissingTypes(l, t.c);
    for (auto& v : scopes_.back()) {
        // in two files, with one of them keeping it `static`: two different variables
        if (v.name != n || (v.info->loc.file != l.file && (v.file >= 0 || file >= 0))) continue;
        if (scopes_.size() == 1 && (v.tentative || tentative) && sameElem(v.info->type, t)) return v.info;
        if (v.guard != guard_) return v.info;  // the other branch of an #if
        err(l, "'" + n + "' is already declared in this scope");
        return v.info;
    }
    for (const Held& h : held_)
        if (h.name == n) {
            err(l, "'" + n + "' hides the variable used by the defer at line " + std::to_string(h.line) + ": use another name");
            break;
        }
    // frees are written by name in the C output, so nothing may hide an owner
    if (Var* outer = find(n); outer && outer->info->type.k == TK::Owned)
        err(l, "'" + n + "' hides the owned<T> declared at line " + std::to_string(outer->info->loc.line) + ": use another name");
    P_.vars.push_back(std::make_unique<VarInfo>());
    VarInfo* info = P_.vars.back().get();
    info->name = n;
    info->type = t;
    info->loc = l;
    info->isGlobal = scopes_.size() == 1;
    scopes_.back().push_back({n, info, false, warnUnused, tentative, guard_, file});
    return info;
}

void Sema::inferFail(Loc l, const std::string& name) {
    err(l, "cannot infer the type of '" + name + "' (the value has an unknown or non-value type): declare it with an explicit type");
}

const Stmt* Sema::structOf(const Type& t) {
    auto it = structs_.find(baseKey(t.c));
    return it == structs_.end() ? nullptr : it->second;
}

// ---- expressions ----
// allowDecl: this assignment is a whole statement (or for-init), so `x = 5` may declare x.

Type Sema::expr(Expr& e, bool allowDecl) {
    Type t = known(exprImpl(e, allowDecl));
    e.type = t;
    return t;
}

std::vector<Diag> check(Program& prog) { return Sema(prog).run(); }

}  // namespace hn
