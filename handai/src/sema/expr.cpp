// Expressions, including `x = 5` declaring x.
#include "sema_impl.hpp"

#include <cctype>

namespace hn {

namespace {
bool bitInt(const Type& t) { return t.c.contains("_BitInt("); }
}  // namespace

// Writing to a `const` variable, or to a field/element stored inside one.

void Sema::checkConst(const Expr& lhs) {
    const Expr* e = &lhs;
    while ((e->k == EK::Member && e->text == ".") || (e->k == EK::Index && e->kids[0]->type.k == TK::Array)) {
        if (e->k == EK::Member && e->kids[0]->type.k != TK::Other) return;  // through a pointer-like value
        e = e->kids[0].get();
    }
    if (e->k == EK::Ident && e->var && e->var->isConst) err(lhs.loc, "cannot modify '" + e->text + "': it is const");
}

Type Sema::exprImpl(Expr& e, bool allowDecl) {
    switch (e.k) {
        case EK::Int:
            // `100ms`, `5min`: a C++ user literal, of a type only C++ knows
            if (P_.cpp && e.type.k != TK::Bool && e.text.find_first_not_of("0123456789abcdefABCDEFxXuUlLzZ") != std::string::npos)
                return {};
            return e.type.k == TK::Bool ? e.type : intLiteral(e.text);
        case EK::Float: {
            char last = e.text.back();
            if (last == 'f' || last == 'F') return typeOfKind(TK::Float);
            if (last == 'l' || last == 'L') return typeOfKind(TK::LDouble);
            return typeOfKind(TK::Double);
        }
        case EK::Char: return typeOfKind(TK::Int);  // 'a' is an int in C
        case EK::Str:
            if (e.text.starts_with("L\"") || e.text.starts_with("u\"") || e.text.starts_with("U\""))
                return {TK::Ptr, "const void*"};
            return typeOfKind(TK::Str);
        case EK::Ident: return ident(e);
        case EK::Unary: {
            Type t = expr(*e.kids[0]);
            const std::string& op = e.text;
            if (op == "!") return typeOfKind(TK::Int);
            if (op == "__real__ " || op == "__imag__ ") return {};  // complex numbers: only C knows them
            if (op == "&") {
                const Expr& k0 = *e.kids[0];
                if (k0.k == EK::Ident && k0.var && k0.var->isConstexpr && t.k == TK::Int)
                    err(e.loc, "'" + k0.text + "' is a constexpr int: it has no address");
                if (t.k == TK::FuncPtr && k0.k == EK::Ident && !find(k0.text)) return t;  // &function
                if (t.k == TK::Owned) {
                    err(e.loc, "cannot take the address of an owned<T> (point at its contents: &p.field, &*p)");
                    return {};
                }
                if (t.k == TK::Array || t.k == TK::FuncPtr || t.k == TK::Slice) return Type{TK::Ptr, "void*"};
                return t.known() ? typeFromC(t.c + "*") : Type{};
            }
            if (op == "*" && t.k == TK::FuncPtr) return t;  // (*f)(x)
            if (op == "*" && t.k == TK::Owned) return *t.elem;
            t = decay(t);
            if (op == "*" && opaque(t)) return {};
            if (op == "*") {
                if (!t.ptrlike()) { if (t.known()) err(e.loc, "cannot dereference a non-pointer"); return {}; }
                return pointee(t);
            }
            if (op == "++" || op == "--") {
                checkConst(*e.kids[0]);
                if (t.k == TK::Owned) err(e.loc, "an owned<T> cannot be moved around with '" + op + "'");
                return t;
            }
            return t.num() ? promote(t) : t;
        }
        case EK::Postfix: {
            Type t = expr(*e.kids[0]);
            checkConst(*e.kids[0]);
            if (t.k == TK::Owned) err(e.loc, "an owned<T> cannot be moved around with '" + e.text + "'");
            return t;
        }
        case EK::Binary: return binary(e);
        case EK::Assign: return assign(e, allowDecl);
        case EK::Ternary: {
            expr(*e.kids[0]);
            Type a = expr(*e.kids[1]), b = expr(*e.kids[2]);
            if (a.k == TK::Owned || b.k == TK::Owned) err(e.loc, "'?:' cannot choose between owned<T> values: use if/else");
            return (a.num() && b.num()) ? arith(a, b) : a;
        }
        case EK::Call: return call(e);
        case EK::Cast: visitType(e.ctype); expr(*e.kids[0]); return e.ctype;
        case EK::SizeofT: visitType(e.ctype); return {TK::ULLong, "size_t"};
        case EK::LabelAddr:
            if (!labels_.contains(e.text)) err(e.loc, "no label '" + e.text + "' in this function");
            return {TK::Ptr, "void*"};
        case EK::StmtExpr: {
            Type last = typeOfKind(TK::Void);
            push();
            inStmtExpr_++;
            for (auto& c : e.body->stmts) {
                if (c->k == SK::Defer) err(c->loc, "a defer directly inside ({ ... }) is not supported: add braces");
                stmt(*c, curFn_);
                last = c->k == SK::Expr ? c->e->type : typeOfKind(TK::Void);
            }
            inStmtExpr_--;
            pop();
            return last;
        }
        case EK::SizeofE: expr(*e.kids[0]); return {TK::ULLong, "size_t"};
        case EK::TypeArg:
        case EK::Directive: return {};
        case EK::OwnedNew: return e.type;  // already typed by call()
        case EK::Arena:  // "make" and "free", written by the parser for `arena a(size)`; "new" is typed by call()
            if (e.text == "new") return e.type;
            if (e.text == "free") return expr(*e.kids[0]), typeOfKind(TK::Void);
            if (!decay(expr(*e.kids[0])).integral()) err(e.kids[0]->loc, "arena a(size) needs an integer size in bytes");
            if (curFn_ == nullptr || inStmtExpr_) err(e.loc, "an arena must be a local variable of a block");
            P_.usesArena = true;
            return e.type = Type(TK::Other, "hn_arena"), e.type.spelled = true, e.type;
        case EK::Raw: return raw(e);
        case EK::Lambda:
            err(e.loc, "(a, b) => ... is only accepted by sort_by, for now");
            return {};
        case EK::Generic: {
            Type ct = e.kids[0]->k == EK::TypeArg ? e.kids[0]->ctype : decay(expr(*e.kids[0]));
            Type picked, fallback;
            for (size_t i = 1; i < e.kids.size(); i++) {
                Type v = expr(*e.kids[i]);
                const Type& want = e.types[i - 1];
                if (!want.known()) fallback = v;
                else if (want.k == ct.k && (want.k != TK::Other || baseKey(want.c) == baseKey(ct.c))) picked = v;
            }
            return picked.known() ? picked : fallback;
        }
        case EK::Index: {
            Type bt = expr(*e.kids[0]), it = expr(*e.kids[1]);
            if (bt.integral() && (it.k == TK::Array || it.k == TK::Slice || it.ptrlike())) {  // `i[arr]` is `arr[i]` in C
                std::swap(e.kids[0], e.kids[1]);
                std::swap(bt, it);
            }
            if (it.known() && !it.integral() && !opaque(it) && !(P_.cpp && opaque(bt)))
                err(e.kids[1]->loc, "an index must be an integer");
            if (bt.k == TK::Array || bt.k == TK::Slice) return *bt.elem;
            if (opaque(bt) || arithOpaque(bt)) return {};  // also a GNU vector (`vector_size`): the C compiler checks it
            if (bt.ptrlike()) return pointee(bt);
            if (bt.known()) err(e.loc, "cannot index a value of type '" + shown(bt) + "'");
            return {};
        }
        case EK::Member: return memberExpr(e);
        case EK::SliceOp: {
            Type bt = expr(*e.kids[0]);
            bool hasHi = e.member.contains('h');
            for (size_t i = 1; i < e.kids.size(); i++) {
                Type it = expr(*e.kids[i]);
                if (it.known() && !it.integral()) err(e.kids[i]->loc, "a slice bound must be an integer");
            }
            Type elem;
            if (bt.k == TK::Slice) elem = *bt.elem;
            else if (bt.k == TK::Array) { elem = *bt.elem; e.kids[0]->toSlice = true; }
            else if (bt.ptrlike()) {
                elem = pointee(bt);
                if (!hasHi) err(e.loc, "slicing a pointer needs an upper bound: p[lo:hi]");
            } else {
                if (bt.known()) err(e.loc, "cannot slice a value of type '" + shown(bt) + "'");
                return {};
            }
            return sliceOf(elem);
        }
        case EK::Compound: initList(*e.kids[0], e.ctype); return e.ctype;
        case EK::InitList:
        case EK::Designated: err(e.loc, "an initializer list is only valid in a declaration or a compound literal"); return {};
    }
    return {};
}

namespace {

// How a lambda written as `text` captures each name: '&' by reference, '=' by copy, 0 not at all.
struct Captures {
    std::map<std::string, char> named;  // listed in `[ ]`, or hidden by a parameter (0)
    char byDefault = 0;
    char of(const std::string& n) const {
        auto it = named.find(n);
        return it == named.end() ? byDefault : it->second;
    }
};

bool wordChar(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

// names read, excluding members after `.` `->` `::`
std::vector<std::string> readNames(const std::string& s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        if (!wordChar(s[i])) { i++; continue; }
        size_t j = i;
        while (j < s.size() && wordChar(s[j])) j++;
        const bool member = i && (s[i - 1] == '.' || s[i - 1] == '>' || s[i - 1] == ':');
        if (!member && !std::isdigit((unsigned char)s[i])) out.push_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}

// comma-separated parts inside the bracket at `i`; leaves `i` past the close
std::vector<std::string> parts(const std::string& s, size_t& i) {
    std::vector<std::string> out(1);
    int depth = 0;
    for (; i < s.size(); i++) {
        const char c = s[i];
        const bool open = c == '(' || c == '[' || c == '{' || c == '<';
        const bool close = c == ')' || c == ']' || c == '}' || (c == '>' && i && s[i - 1] != '-');
        if (open && depth++ == 0) continue;
        if (close && --depth == 0) { i++; break; }
        if (c == ',' && depth == 1) out.emplace_back();
        else out.back() += c;
    }
    for (std::string& p : out) {
        const size_t a = p.find_first_not_of(" \t\r\n"), b = p.find_last_not_of(" \t\r\n");
        p = a == std::string::npos ? "" : p.substr(a, b - a + 1);
    }
    return out;
}

Captures captures(const std::string& text) {
    Captures c;
    std::set<std::string> own;  // `p` of `[p = q]`: a name of the lambda's own
    size_t i = 0;
    for (const std::string& item : parts(text, i)) {
        if (item == "&" || item == "=") { c.byDefault = item[0]; continue; }
        if (item.empty() || item == "this" || item == "*this") continue;
        const bool ref = item[0] == '&';
        const size_t eq = item.find('=');
        const std::vector<std::string> left = readNames(item.substr(0, eq));
        if (left.empty()) continue;
        if (eq == std::string::npos) { c.named[left[0]] = ref ? '&' : '='; continue; }
        own.insert(left.back());
        const size_t v = item.find_first_not_of(" \t", eq + 1);
        const bool address = v != std::string::npos && item[v] == '&';
        for (const std::string& n : readNames(item.substr(eq + 1))) c.named[n] = ref || address ? '&' : '=';
    }
    for (const std::string& n : own)
        if (!c.named.contains(n)) c.named[n] = 0;
    while (i < text.size() && std::isspace((unsigned char)text[i])) i++;
    if (i < text.size() && text[i] == '(')
        for (const std::string& param : parts(text, i)) {
            const std::vector<std::string> words = readNames(param.substr(0, param.find('=')));
            if (!words.empty()) c.named[words.back()] = 0;
        }
    return c;
}

// `p += n`, `p -= n`: a pointer moves by a number; nothing is assigned across types.
bool pointerStep(const std::string& op, const Type& to, const Type& by) {
    return (op == "+=" || op == "-=") && to.ptrlike() && (!by.known() || by.integral() || by.fromHeader);
}

}  // namespace

// C++ passthrough: names count as used, lambdas keep captures
Type Sema::raw(Expr& e) {
    for (auto& k : e.kids) {
        if (k->k == EK::InitList) initList(*k, Type{});
        else expr(*k);
    }
    const bool lambda = !e.text.empty() && e.text[0] == '[';
    std::set<const VarInfo*> seen;
    const Captures how = lambda ? captures(e.text) : Captures{};
    for (const std::string& n : e.names) {
        Var* v = find(n);
        if (!v) continue;
        v->used = true;
        if (!lambda || v->info->isGlobal || !how.of(n) || !seen.insert(v->info).second) continue;
        if (v->info->type.k == TK::Owned)
            err(e.loc, "a lambda cannot capture the owned<T> '" + n + "' (it may outlive it): pass it as a parameter");
        ExprP named = makeIdent(n, e.loc);  // for the borrow check
        named->var = v->info;
        named->type = v->info->type;
        named->addr = how.of(n) == '&';  // captured by reference (nothing is written from these)
        e.kids.push_back(std::move(named));
    }
    return e.ctype.known() ? e.ctype : Type{};  // `new T`: a T*
}

Type Sema::ident(Expr& e) {
    if (selfMember(e)) return memberExpr(e);
    if (Var* v = find(e.text)) {
        v->used = true;
        e.var = v->info;
        e.byRef = v->info->byRef();
        if (v->info->isGlobal) e.text = v->info->name;  // a renamed `static`
        return v->info->type;
    }
    if (Func* found = findFunc(e.text, e.loc)) {  // a function used as a value is a pointer to it
        const Func& f = *found;
        checkImport(f.package, e.text, e.loc);
        e.text = f.name;
        for (auto& p : f.params)
            if (p.mode != PMode::Value || p.type.k == TK::Owned || f.ret.k == TK::Owned) {
                err(e.loc, "cannot take a pointer to '" + e.text + "': mut/take/owned<T> are not part of function pointer types yet");
                break;
            }
        Type t;
        t.k = TK::FuncPtr;
        t.fn = sigOf(f);
        t.c = f.ret.c + " (*)(...)";
        return t;
    }
    if (e.text == "NULL") return {TK::Ptr, "void*"};
    auto m = macros_.find(e.text);
    if (m != macros_.end()) {
        Type t = m->second;
        if (!t.known() && haveInclude_) headerValue(e.text, t);  // a macro of a header, or built from one
        return t;
    }
    if (P_.cpp && e.text == "nullptr") return {TK::Ptr, "void*"};
    if (P_.cpp && (e.text == "true" || e.text == "false")) return typeOfKind(TK::Bool);
    if (e.text == "nullptr") {
        e.text = "NULL";
        return {TK::Ptr, "void*"};
    }
    if (e.text == "true" || e.text == "false") {  // what <stdbool.h> would give, without it
        e.k = EK::Int;
        e.text = e.text == "true" ? "1" : "0";
        return typeOfKind(TK::Bool);
    }
    Type t;
    const bool fromHeader = headerValue(e.text, t);
    if (fromHeader && t.known()) return t;
    if (headerName(e.loc, e.text, t) || fromHeader) return t;
    if (inMacroCall_) return {};  // a macro argument need not be a value: STR(name), offsetof-like uses
    if (!macroCallee_.empty() && headers() && headers()->funcMacros.contains(macroCallee_)) return {};
    undeclared(e.loc, e.text);
    return {};
}

Type Sema::memberExpr(Expr& e) {
    Type bt = expr(*e.kids[0]);
    const bool viaPtr = e.text == "->" && bt.k == TK::Ptr && bt.elem && bt.elem->k == TK::Slice;  // `u8[]* p`: p->len
    if ((bt.k == TK::Slice && e.text == ".") || viaPtr) {  // s.len, s.ptr
        if (viaPtr) bt = *bt.elem;
        if (e.member == "len") return {TK::ULLong, "size_t"};
        if (e.member == "ptr") return ptrTo(*bt.elem);
        err(e.loc, "a slice has only .len and .ptr");
        return {};
    }
    Type st = bt;
    if (bt.k == TK::Owned) {  // `p.x` and `p->x` both reach the owned value
        st = *bt.elem;
        e.arrow = e.text == ".";
        if (st.ptrlike()) err(e.loc, "the owned value is a pointer: use (*p)->" + e.member);
    } else if (e.text == "->") {
        bt = decay(bt);
        if (opaque(bt)) return {};
        if (!bt.ptrlike()) {
            if (bt.known()) err(e.loc, "'->' needs a pointer to a struct (use '.' on a value)");
            return {};
        }
        st = pointee(bt);
    } else if (bt.ptrlike()) {
        err(e.loc, "'.' on a pointer: use '->'");
        return {};
    }
    st = known(st);
    const Stmt* def = structOf(st);
    if (!def) {
        if (const Stmt* h = headerStruct(st))
            if (const Stmt* f = member(*h, e.member)) return taken(f->type);
        if (st.known() && st.k != TK::Other) err(e.loc, "'" + st.c + "' is not a struct or union");
        return {};  // opaque or from a C header
    }
    if (const Stmt* f = member(*def, e.member)) return f->type;
    if (lenient_.contains(def)) return {};
    err(e.loc, "no member '" + e.member + "' in '" + st.c + "'");
    return {};
}

Type Sema::binary(Expr& e) {
    const std::string& op = e.text;
    if (op == "==" || op == "!=") variantCompare(e);
    Type a = decay(expr(*e.kids[0])), b = decay(expr(*e.kids[1]));
    if (op == ",") return b;
    if (op == "?:") return (a.num() && b.num()) ? arith(a, b) : a;
    if ((a.k == TK::Owned || b.k == TK::Owned) && op != "==" && op != "!=") {
        err(e.loc, "invalid operands to '" + op + "': use *p for the owned value");
        return {};
    }
    if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=" || op == "&&" || op == "||")
        return typeOfKind(TK::Int);
    // _BitInt takes no integer promotion and mixing widths follows rules of its own: infer nothing from a mix
    if ((bitInt(a) || bitInt(b)) && a.c != b.c && op != "<<" && op != ">>") return {};
    if (opaque(a)) return a;
    if (opaque(b)) return b;
    if (a.num() && b.num()) {
        if (op == "<<" || op == ">>") return promote(a);
        return arith(a, b);
    }
    if (a.ptrlike() && b.integral() && (op == "+" || op == "-")) return a;
    if (a.integral() && b.ptrlike() && op == "+") return b;
    if (a.ptrlike() && b.ptrlike() && op == "-") return typeOfKind(TK::LLong);
    if (a.known() && b.known()) err(e.loc, "invalid operands to '" + op + "'");
    return {};
}

Type Sema::assign(Expr& e, bool allowDecl) {
    if (e.kids[1]->k == EK::InitList && e.text == "=") {  // `p = {1, 2}`: a compound literal of p's struct type
        Expr& l = *e.kids[0];
        Type t;
        if (l.k != EK::Ident) t = expr(l);
        else if (Var* v = find(l.text)) t = v->info->type;
        if (!structOf(t)) {
            err(e.kids[1]->loc, "`= {...}` needs a struct already typed: declare it `T x = {...}` or write `T{...}`");
            return {};
        }
        auto lit = std::make_unique<Expr>();
        lit->k = EK::Compound;
        lit->loc = e.kids[1]->loc;
        lit->ctype = t;
        lit->kids.push_back(std::move(e.kids[1]));
        e.kids[1] = std::move(lit);
    }
    Expr& lhs = *e.kids[0];
    Expr& rhs = *e.kids[1];
    if (lhs.k == EK::Ident) selfMember(lhs);
    if (lhs.k == EK::Ident) {
        Type rt = expr(rhs);
        Var* v = find(lhs.text);
        if (!v) {
            if (e.text != "=" || !allowDecl || P_.plainC) {  // C never declares by assigning
                Type ht;
                if (macros_.contains(lhs.text) || headerName(lhs.loc, lhs.text, ht) || headerValue(lhs.text, ht)) return rt;  // `errno = 0`
                undeclared(lhs.loc, lhs.text);
                return rt;
            }
            if (lhs.text == "errno" && haveInclude_) { lhs.type = typeOfKind(TK::Int); return lhs.type; }
            Type ht;
            if (headerLvalue(lhs.text, ht)) { lhs.type = ht; return ht; }
            if (P_.cpp && lhs.text.contains("::")) return rt;  // `Class::member = ...`
            rt = decay(rt);
            if (rt.k == TK::Other && rt.c == "hn_arena") return convert(rhs, rt, rt), rt;  // refused: a copy
            if (!inferable(rt)) {
                inferFail(lhs.loc, lhs.text);
                return rt;
            }
            e.declares = true;  // x = 5  ==  int x = 5
            lhs.var = declare(lhs.text, rt, lhs.loc, true);
            if (rt.k == TK::Owned) {
                P_.usesOwned = true;
                lhs.var->deleter = deleterOf(rhs);
            }
            lhs.type = rt;
            return rt;
        }
        if (e.text != "=" || v->info->ref) v->used = true;  // x += 1 reads x; writing through a reference counts
        lhs.var = v->info;
        lhs.byRef = v->info->byRef();
        const std::string name = lhs.text;
        if (v->info->isGlobal) lhs.text = v->info->name;
        const Type& vt = v->info->type;
        lhs.type = vt;
        if (v->info->isConst) err(e.loc, "cannot modify '" + name + "': it is const");
        if (vt.k == TK::Owned && (e.text != "=" || !allowDecl))
            err(e.loc, "an owned<T> can only be assigned by a statement of its own: `" + name + " = ...`");
        else if (!pointerStep(e.text, vt, rt) && !convert(rhs, vt, rt) && !compatible(vt, rt))
            err(e.loc, "cannot assign '" + shown(rt) + "' to '" + name + "', which has type '" + shown(vt) +
                           "' (a variable keeps its type)");
        else if (vt.k == TK::Owned && deleterOf(rhs) != v->info->deleter)
            err(e.loc, "'" + name + "' is freed by " + (v->info->deleter.empty() ? "free" : v->info->deleter) +
                           ": every value it holds must be freed the same way");
        return vt;
    }
    Type lt = expr(lhs);
    Type rt = expr(rhs);
    checkConst(lhs);
    if (lt.k == TK::Owned && lhs.k == EK::Member) {  // a field: freed with free(), like every owned<T> field
        if (rt.k != TK::Owned) err(e.loc, "an owned<T> field takes an owned<T>: owned(value)");
        else if (!deleterOf(rhs).empty()) err(e.loc, "an owned<T> field is freed with free(): it cannot hold this value");
    } else if (rt.k == TK::Owned && !lt.ptrlike())
        err(e.loc, "an owned<T> cannot be stored inside another value yet (use *p to copy the contents)");
    else if (!pointerStep(e.text, lt, rt) && !convert(rhs, lt, rt) && !compatible(lt, rt))
        err(e.loc, "incompatible types in assignment");
    return lt;
}

}  // namespace hn
