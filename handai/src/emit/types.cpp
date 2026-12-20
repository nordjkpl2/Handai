// C declarators, prototypes and type definitions.
#include "emitter.hpp"

namespace hn {

// `int a[3][4]`, `int (*f)(int)`, `int (*row)[3]`, `hn_slice xs`: the C declarator for `name` of type `t`
// (name may be empty, or a bigger declarator that wraps around).

std::string Emitter::declarator(const Type& t, const std::string& name) {
    if (t.of) {
        const std::string q = t.c.starts_with("const ") ? "const " : "";
        const std::string base = q + (t.unqual ? "__typeof_unqual__(" : "__typeof__(") + expr(*t.of, true) + ")";
        if (name.empty()) return base;
        return base + (name[0] == '[' ? "" : " ") + name;
    }
    if (t.k == TK::Ptr && t.elem && t.elem->of) return declarator(*t.elem, "*" + name);
    if (!t.spelled) {
        switch (t.k) {
            case TK::Array: return declarator(*t.elem, name + "[" + (t.len ? expr(*t.len, true) : "") + "]");
            case TK::Owned: return declarator(*t.elem, "*" + name);
            case TK::Ptr:
                if (t.elem && t.elem->k == TK::Array) return declarator(*t.elem, "(*" + name + ")");
                if (t.elem && (t.elem->k == TK::FuncPtr || t.elem->k == TK::Slice)) return declarator(*t.elem, "*" + name);
                break;
            case TK::FuncPtr: {
                std::string ps;
                for (size_t i = 0; i < t.fn->params.size(); i++) ps += (i ? ", " : "") + declarator(t.fn->params[i], "");
                if (t.fn->variadic) ps += t.fn->params.empty() ? "..." : ", ...";
                if (ps.empty()) ps = "void";
                return declarator(t.fn->ret, "(*" + name + ")(" + ps + ")");
            }
            default: break;
        }
    }
    std::string base = t.c;
    if (t.k == TK::Slice && !t.spelled) { usesSlice_ = true; base = "hn_slice"; }
    if (!t.quals.empty()) base += " " + t.quals;
    if (name.empty()) return base;
    return base + (name[0] == '[' ? "" : " ") + name;
}

std::string Emitter::proto(const Func& f, bool forHeader) {
    std::string ps;
    if (f.params.empty() && !f.variadic && !f.unprototyped) ps = "void";
    for (size_t i = 0; i < f.params.size(); i++) {
        const Param& p = f.params[i];
        if (i) ps += ", ";
        const bool byRef = p.mode == PMode::Mut && p.type.k != TK::Slice && p.type.k != TK::Owned;
        ps += declarator(p.type, (byRef ? "*" : "") + (p.name == "this" ? "hn_this" : p.name));
    }
    if (f.variadic) ps += f.params.empty() ? "..." : ", ...";
    // C++ exports promise no throw: callers skip unwind tables, a throw inside terminates instead of crossing C
    const std::string after = forHeader ? " HN_NOEXCEPT" : P_.cpp && f.exportC ? " noexcept" : "";
    if (forHeader) return declarator(f.ret, f.name + "(" + ps + ")" + after);
    std::string linkage = f.externC ? "extern " : "";
    // C++: the names that C sees keep their plain form
    if (P_.cpp && (f.externC || f.exportC ||
                   (P_.linksC && !f.isStatic && f.name != "main" && f.method.empty() && !overloaded_.contains(f.name))))
        linkage = "extern \"C\" ";
    // a library's own functions stay inside its object: no clash with same names in the C it links with
    const bool internal = library_ && !f.exportC && !f.externC && !f.fromHeader && f.name != "main" &&
                          f.method.empty() && defined_.contains(f.name);
    if (internal && !f.isStatic) linkage = "static ";
    return linkage + (f.isStatic ? "static " : "") + declarator(f.ret, f.name + "(" + ps + ")" + after);
}

std::string Emitter::decl(const Stmt& d) {
    // a constexpr int is a real constant expression in C only as an enumerator
    if (d.isConstexpr && d.type.k == TK::Int && !d.type.spelled && d.e && d.e->k != EK::InitList)
        return "enum { " + d.name + " = " + expr(*d.e, true) + " }";
    if (d.byRef) return declarator(d.type, "(*" + d.name + ")") + " = " + expr(*d.e, true);
    std::string s = d.isExtern ? "extern " : d.isStatic || d.isConstexpr ? "static " : "";
    const bool addConst = d.isConst && d.type.k != TK::Array && !d.type.quals.contains("const") &&
                          !d.type.c.starts_with("const ");
    s += declarator(d.type, (addConst ? "const " : "") + (d.name == "this" ? "hn_this" : d.name)) + d.attrs;  // as its uses (expr.cpp)
    if (d.e && d.e->k == EK::Raw && d.e->text.empty()) s += argsOf(*d.e);  // `T x(a, b)`
    else if (d.e) s += " = " + converted(d.type, *d.e);
    return s;
}

void Emitter::members(const Stmt& s) {
    for (auto& m : s.stmts) {
        const Stmt& f = *m;
        if (f.k == SK::Directive) {  // a macro line
            o_ << f.name << "\n";
            continue;
        }
        if (f.k == SK::StaticAssert) {
            statement(f);
            continue;
        }
        if (f.anon) {  // anonymous struct/union: its members belong to the outer one
            pad();
            o_ << (f.anon->isUnion ? "union " : "struct ") << f.anon->attrs << "{\n";
            ind_++;
            members(*f.anon);
            ind_--;
            pad();
            o_ << "};\n";
            continue;
        }
        pad();
        o_ << declarator(f.type, f.name) << (f.bits ? " : " + expr(*f.bits, true) : "") << f.attrs << ";\n";
    }
}

void Emitter::typeDef(const Stmt& s) {
    const char* kw = s.isUnion ? "union" : "struct";
    pad();
    if (s.k == SK::Struct) {
        if (s.isFwd) { o_ << kw << " " << s.name << ";\n"; return; }
        o_ << kw << " " << s.attrs << s.name << " {\n";
    } else {
        o_ << "enum " << s.attrs << s.name << (s.type.known() ? " : " + declarator(s.type, "") : "") << " {\n";
    }
    ind_++;
    if (s.k == SK::Struct) {
        members(s);
    } else {
        for (size_t i = 0; i < s.stmts.size(); i++) {
            const Stmt& f = *s.stmts[i];
            if (f.k == SK::Directive) { o_ << f.name << "\n"; continue; }
            pad();
            o_ << f.name << (f.e ? " = " + expr(*f.e, true) : "") << (i + 1 < s.stmts.size() ? "," : "") << "\n";
        }
    }
    ind_--;
    pad();
    o_ << "};\n";
}

}  // namespace hn
