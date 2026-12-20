// By name, before any check: an item of a library is kept when kept code mentions a name it defines. Mentioning too
// much only keeps something extra, which the linker then drops.
#include "prune.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "../common/directive.hpp"

namespace hn {

namespace {

using Names = std::set<std::string>;

void words(const std::string& text, Names& out) {
    std::string w;
    for (size_t i = 0; i <= text.size(); i++) {
        const char c = i < text.size() ? text[i] : ' ';
        if (std::isalnum((unsigned char)c) || c == '_') {
            w += c;
        } else if (!w.empty()) {
            if (!std::isdigit((unsigned char)w[0])) out.insert(w);
            w.clear();
        }
    }
}

void mentions(const Stmt& s, Names& out);
void mentions(const Expr& e, Names& out);

void mentions(const Type& t, Names& out) {
    words(t.c, out);
    if (t.elem) mentions(*t.elem, out);
    if (t.len) mentions(*t.len, out);
    if (t.of) mentions(*t.of, out);
    if (t.fn) {
        mentions(t.fn->ret, out);
        for (const Type& p : t.fn->params) mentions(p, out);
    }
}

void mentions(const Expr& e, Names& out) {
    words(e.text, out);  // an identifier, or a string glued to a macro
    words(e.member, out);
    mentions(e.ctype, out);
    for (const Type& t : e.types) mentions(t, out);
    for (auto& k : e.kids)
        if (k) mentions(*k, out);
    if (e.body) mentions(*e.body, out);
}

void mentions(const Stmt& s, Names& out) {
    if (s.k == SK::Directive || s.k == SK::MacroBlock) words(s.name, out);
    out.insert(s.args.begin(), s.args.end());
    mentions(s.type, out);
    for (auto& c : s.stmts) mentions(*c, out);
    for (const Expr* e : {s.e.get(), s.step.get(), s.bits.get()})
        if (e) mentions(*e, out);
    for (const Stmt* c : {s.init.get(), s.body.get(), s.els.get(), s.anon.get()})
        if (c) mentions(*c, out);
}

void mentions(const Func& f, Names& out) {
    mentions(f.ret, out);
    words(f.owner, out);
    for (const Param& p : f.params) {
        mentions(p.type, out);
        if (p.def) mentions(*p.def, out);
    }
    if (f.body) mentions(*f.body, out);
}

Names defines(const Stmt& s) {
    Names out;
    if ((s.k == SK::Struct || s.k == SK::Enum || s.k == SK::Typedef || s.k == SK::Decl) && !s.name.empty()) out.insert(s.name);
    if (s.k == SK::Enum)
        for (auto& e : s.stmts)
            if (e->k == SK::Decl) out.insert(e->name);
    return out;
}

// One function, type or global of a library.
struct Item {
    size_t part;
    const Func* f;
    const Stmt* s;
    bool kept = false;
};

}  // namespace

void pruneLibraries(std::vector<Program>& parts, const std::vector<std::string>& package) {
    bool anything = false;  // <std> only declares names: then there is nothing to pick, and nothing to walk
    for (size_t i = 0; i < parts.size(); i++) {
        const Program& p = parts[i];
        anything |= !package[i].empty() && !(p.funcs.empty() && p.types.empty() && p.globals.empty() &&
                                             p.directives.empty() && p.rawFuncs.empty());
    }
    if (!anything) return;

    Names wanted, mine;  // names mentioned by kept code; names the user's own code defines
    std::vector<Item> items;
    for (size_t i = 0; i < parts.size(); i++) {
        const Program& p = parts[i];
        const bool lib = !package[i].empty();
        for (const Func& f : p.funcs) {
            if (f.fromHeader) continue;
            if (lib) {
                items.push_back({i, &f, nullptr});
            } else {
                mentions(f, wanted);
                mine.insert(f.name);
            }
        }
        for (auto* list : {&p.types, &p.globals})
            for (const StmtP& s : *list) {
                if (lib) {
                    items.push_back({i, nullptr, s.get()});
                } else {
                    mentions(*s, wanted);
                    const Names d = defines(*s);
                    mine.insert(d.begin(), d.end());
                }
            }
        if (!lib) {
            for (const Directive& d : p.directives) words(d.text, wanted);
            for (const StmtP& r : p.rawFuncs) words(r->name, wanted);
        }
    }

    Names provided;  // names some library item defines
    for (const Item& it : items) {
        if (it.f) provided.insert(it.f->name);
        else
            for (const std::string& n : defines(*it.s)) provided.insert(n);
    }

    std::vector<bool> used(parts.size(), false);  // a library file that contributes something
    for (size_t i = 0; i < parts.size(); i++) {
        for (const Directive& d : parts[i].directives)
            if (!package[i].empty() && directiveWord(d.text) == "define" && wanted.contains(macroName(d.text))) used[i] = true;
    }

    auto keep = [&](Item& it) {
        it.kept = true;
        used[it.part] = true;
        Names more;
        if (it.f) mentions(*it.f, more);
        else mentions(*it.s, more);
        for (const std::string& n : more)
            if (mine.contains(n) && provided.contains(n)) {
                const Loc at = it.f ? it.f->loc : it.s->loc;
                const bool own = it.f ? it.f->name == n : defines(*it.s).contains(n);
                if (!own)
                    throw CompileError{at, "'" + n + "' is defined both by your program and by <" + package[it.part] +
                                               ">, which uses it: rename yours"};
            }
        wanted.insert(more.begin(), more.end());
    };

    for (bool changed = true; changed;) {
        changed = false;
        for (Item& it : items) {
            if (it.kept) continue;
            bool need = false;
            if (it.f && !it.f->method.empty()) {  // `x.name()`: the method of a struct that is itself kept
                Names owner;
                words(it.f->owner, owner);
                need = wanted.contains(it.f->method) || wanted.contains(it.f->name);
                need = need && std::all_of(owner.begin(), owner.end(), [&](const std::string& w) { return wanted.count(w); });
            } else if (it.f) {
                need = wanted.contains(it.f->name) && !mine.contains(it.f->name);
            } else {
                const Names d = defines(*it.s);
                for (const std::string& n : d) need |= wanted.contains(n) && !mine.contains(n);
                // nameless (a pragma, a macro line, a static assert): goes with its file
                if (d.empty()) need = used[it.part];
            }
            if (need) {
                keep(it);
                changed = true;
            }
        }
    }

    std::set<const void*> kept;
    for (const Item& it : items)
        if (it.kept) kept.insert(it.f ? (const void*)it.f : (const void*)it.s);
    for (size_t i = 0; i < parts.size(); i++) {
        if (package[i].empty()) continue;
        Program& p = parts[i];
        std::vector<Func> funcs;
        std::vector<bool> keepFunc;
        for (const Func& f : p.funcs) keepFunc.push_back(f.fromHeader || kept.contains(&f));
        for (size_t k = 0; k < p.funcs.size(); k++)
            if (keepFunc[k]) funcs.push_back(std::move(p.funcs[k]));
        p.funcs = std::move(funcs);
        for (auto* list : {&p.types, &p.globals})
            list->erase(std::remove_if(list->begin(), list->end(), [&](const StmtP& s) { return !kept.contains(s.get()); }),
                        list->end());
        if (!used[i]) {  // nothing of this file is used: not even its #include lines
            p.directives.clear();
            p.rawFuncs.clear();
        }
    }
}

}  // namespace hn
