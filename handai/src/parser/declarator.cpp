// What follows the type words: names, arrays, slices, function pointers, parameter lists.
#include "parser_impl.hpp"

namespace hn {

// Array suffixes `[n][m]` after a declarator name: dimensions, outermost first (null = `[]`).

std::vector<ExprP> Parser::dimList() {
    std::vector<ExprP> dims;
    while (isP("[")) {
        p_++;
        while (cur().k == T::Ident && (kQualWords.contains(cur().text) || cur().text == "static")) {
            if (cur().text != "static") dimQuals_ += (dimQuals_.empty() ? "" : " ") + cur().text;
            p_++;
        }
        if (isP("*") && at(1).text == "]") p_++;
        if (isP("]")) dims.push_back(nullptr);
        else dims.push_back(parseExpr());
        expectP("]");
    }
    return dims;
}

Type Parser::wrapDims(Type t, std::vector<ExprP>& dims) {
    for (size_t i = dims.size(); i-- > 0;) {
        Type a;
        a.k = TK::Array;
        a.elem = std::make_shared<Type>(std::move(t));
        a.c = a.elem->c + "[]";
        a.len = std::shared_ptr<Expr>(std::move(dims[i]));
        t = std::move(a);
    }
    return t;
}

// `int[] xs`: `[]` right after the type (before any name) makes a slice; `int xs[]` stays a C array.

Type Parser::sliceSuffix(Type t) {
    int shared = sharedSlices_;
    sharedSlices_ = 0;  // only the declaration's own base type takes them, not nested parameters
    while (shared > 0 || (isP("[") && at(1).k == T::Punct && at(1).text == "]")) {
        if (shared > 0) shared--;
        else p_ += 2;
        Type s;
        s.k = TK::Slice;
        s.elem = std::make_shared<Type>(std::move(t));
        s.c = s.elem->c + "[]";
        t = std::move(s);
    }
    while (t.k == TK::Slice && isP("*")) {  // `u8[]* s`: a pointer to the caller's slice, so a callee can move it
        p_++;
        Type q;
        q.k = TK::Ptr;
        q.elem = std::make_shared<Type>(std::move(t));
        q.c = q.elem->c + "*";
        t = std::move(q);
    }
    return t;
}

int Parser::pointers() {
    int n = 0;
    ptrQual_.clear();
    while (acceptP("*")) {
        n++;
        ptrQual_.clear();
        while (cur().k == T::Ident && !cur().nl && kQualWords.contains(cur().text))
            ptrQual_ += (ptrQual_.empty() ? "" : " ") + t_[p_++].text;
        while (atAttribute()) ptrQual_ += (ptrQual_.empty() ? "" : " ") + attribute();  // `T * __attribute__((x)) f(`
    }
    return n;
}

// Parameter list after `(` up to before `)`: `int a, Point* p, int (*cb)(int), ...`. Names are optional.

void Parser::paramList(std::vector<Param>& ps, bool& variadic) {
    if (isP(")")) return;
    if (isId("void") && at(1).k == T::Punct && at(1).text == ")") { p_++; return; }
    do {
        if (acceptP("...")) { variadic = true; break; }
        PMode mode = PMode::Value;  // `mut T x`, `take owned<T> x`: contextual, only before a type
        skipAttrs();
        if ((isId("mut") || isId("take")) && (typeStartAt(1) || (at(1).k == T::Ident && at(2).k == T::Ident))) {
            mode = isId("mut") ? PMode::Mut : PMode::Take;
            p_++;
        }
        inParams_ = true;
        auto w = typeWords();
        inParams_ = false;
        if (w.empty()) fail("expected a parameter type");
        int ptr = pointers();
        Param pa;
        pa.mode = mode;
        Loc nl = cur().loc;
        dimQuals_.clear();
        pa.type = declarator(w, ptr, pa.name, nl, true);
        adjustParam(pa.type, dimQuals_);
        skipAttrs();
        trailingAttrs();  // shortcut: `int a __attribute__((unused))` is dropped, keep it if one changes the ABI
        if (acceptP("=")) pa.def = std::shared_ptr<Expr>(parseAssign());
        ps.push_back(std::move(pa));
    } while (acceptP(","));
}

static bool doesSomething(const Expr& e, const std::map<std::string, std::string>& macros) {
    if (e.k == EK::Postfix || e.k == EK::Assign || (e.k == EK::Unary && (e.text == "++" || e.text == "--"))) return true;
    if (e.k == EK::Call && !e.kids.empty() && !macros.contains(e.kids[0]->text)) return true;
    return std::any_of(e.kids.begin(), e.kids.end(), [&](const ExprP& k) { return k && doesSomething(*k, macros); });
}

// `int a[]` / `int a[10]` as a parameter is a pointer, as in C.
void Parser::adjustParam(Type& t, const std::string& dimQuals) {
    if (t.k != TK::Array) return;
    if (t.len && doesSomething(*t.len, defs_)) fail("the size of an array parameter runs code (`a[i++]`), which hn would drop: do it in the body");
    Type e = *t.elem;
    if (e.k == TK::Array || e.k == TK::FuncPtr) {  // `int m[][4]` is `int (*m)[4]`
        t = Type{TK::Ptr, "void*"};
        t.elem = std::make_shared<Type>(std::move(e));
    } else {
        t = typeFromC(e.c + "*");
        t.quals = dimQuals;
    }
}

// K&R `int f(a, b) int a; char* b; {`: names, then decls or body. `int f(HANDLE);` is a prototype
bool Parser::oldStyleAhead() const {
    size_t k = 0;
    for (;;) {
        const Token& n = at(k);
        if (n.k != T::Ident || kKeywords.contains(n.text) || typeStartAt(k)) return false;
        if (at(k + 1).text == ")") break;
        if (at(k + 1).text != ",") return false;
        k += 2;
    }
    const Token& after = at(k + 2);
    return after.text == "{" || (after.k == T::Ident && typeStartAt(k + 2));
}

// The K&R form is written to the C as a prototype with the types the caller really passes (the default argument
// promotions), and the declared type is a local: same calling convention, same meaning.
void Parser::oldStyleFunction(Func& f) {
    do {
        Param p;
        p.name = expectIdent("a parameter name");
        p.type = typeOfKind(TK::Int);  // not declared: int
        f.params.push_back(std::move(p));
    } while (acceptP(","));
    expectP(")");
    std::vector<StmtP> locals;
    while (!isP("{")) {
        skipAttrs();
        if (!startsDecl()) fail("expected a parameter declaration or '{'");
        StmtP d = parseDecl(false, nullptr);
        std::vector<StmtP> list;
        if (d->k == SK::Group) list = std::move(d->stmts);
        else list.push_back(std::move(d));
        for (StmtP& x : list) {
            auto p = std::find_if(f.params.begin(), f.params.end(), [&](const Param& a) { return a.name == x->name; });
            if (x->k != SK::Decl || p == f.params.end() || x->e)
                throw CompileError{x->loc, "only the parameters of '" + f.name + "' can be declared here"};
            adjustParam(x->type, "");
            p->type = x->type;
            const TK k = x->type.k;
            const bool narrow = k >= TK::Bool && k <= TK::UShort;
            if (!narrow && k != TK::Float) continue;
            p->type = typeOfKind(narrow ? TK::Int : TK::Double);
            const std::string passed = "hn_kr_" + p->name;
            x->e = mk(EK::Ident, x->loc, passed);
            x->maybeUnused = true;
            p->name = passed;
            locals.push_back(std::move(x));
        }
    }
    f.body = parseBlock();
    f.body->stmts.insert(f.body->stmts.begin(), std::make_move_iterator(locals.begin()), std::make_move_iterator(locals.end()));
}

// Everything after the type words and `*`s: a name, array suffixes, or a function pointer `(*name)(params)`.
// Handles `int[] xs` slices. `nameOpt`: the name may be missing (parameters, casts, sizeof).

Type Parser::declarator(const std::vector<std::string>& words, int ptr, std::string& name, Loc& nameLoc, bool nameOpt) {
    Type base = sliceSuffix(baseType(words, ptr));
    if (cpp_ && (isP("&") || isP("&&"))) {  // a C++ reference, written as it is
        if (base.k == TK::Unknown) base.c += base.c.empty() ? "auto" : " auto";
        Type ref{TK::Other, base.c + cur().text};
        ref.spelled = true;
        base = std::move(ref);
        p_++;
    }
    sawRef_ = !cpp_ && refAllowed_ && acceptP("&");
    refAllowed_ = false;
    if (isP("(") && at(1).k == T::Punct && at(1).text == "*") {
        p_++;
        int stars = 0;
        while (acceptP("*")) { stars++; while (isId("const") || isId("volatile")) p_++; }
        if (stars != 1) fail("only a single `(*name)(...)` function pointer is supported yet (use a typedef for more)");
        if (cur().k == T::Ident && !kKeywords.contains(cur().text)) { nameLoc = cur().loc; name = cur().text; p_++; }
        else if (!nameOpt) fail("expected a name");
        auto dims = dimList();
        if (isP("(")) fail("a function returning a function pointer is only supported as a top-level function");
        expectP(")");
        if (isP("[")) {  // `int (*row)[3]`: pointer to an array
            if (!dims.empty()) fail("an array of pointers to arrays: declare a typedef for the pointer type first");
            Type arr = arrays(std::move(base));
            Type pt;
            pt.k = TK::Ptr;
            pt.c = "void*";
            pt.elem = std::make_shared<Type>(std::move(arr));
            return pt;
        }
        expectP("(");
        std::vector<Param> ps;
        bool variadic = false;
        paramList(ps, variadic);
        expectP(")");
        return wrapDims(fnPtrType(base, ps, variadic), dims);
    }
    // `T (b) = a`: a name in parentheses is the name (`(T)` with T a type stays a parameter list, as in C)
    const bool grouped = isP("(") && at(1).k == T::Ident && !kKeywords.contains(at(1).text) && !typeStartAt(1) &&
                         at(2).text == ")" && at(3).text != "(";
    if (grouped) p_++;
    if (cur().k == T::Ident && !kKeywords.contains(cur().text)) { nameLoc = cur().loc; name = cur().text; p_++; }
    else if (!nameOpt) fail("expected a name");
    if (grouped) expectP(")");
    return arrays(std::move(base));
}

Type Parser::fnPtrType(const Type& ret, const std::vector<Param>& ps, bool variadic) const {
    auto sig = std::make_shared<FuncSig>();
    sig->ret = ret;
    sig->variadic = variadic;
    std::string shown = ret.c + " (*)(";
    for (size_t i = 0; i < ps.size(); i++) shown += (i ? ", " : "") + ps[i].type.c;
    if (variadic) shown += ps.empty() ? "..." : ", ...";
    if (ps.empty() && !variadic) shown += "void";
    for (auto& p : ps) {
        if (p.mode != PMode::Value) fail("a function pointer type cannot have mut/take parameters yet");
        sig->params.push_back(p.type);
    }
    if (ret.k == TK::Owned) fail("a function pointer cannot return owned<T> yet");
    Type fn;
    fn.k = TK::FuncPtr;
    fn.c = shown + ")";
    fn.fn = sig;
    return fn;
}

}  // namespace hn
