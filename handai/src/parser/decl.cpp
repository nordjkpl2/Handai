// Declarations and typedefs.
#include "parser_impl.hpp"

namespace hn {

// Declaration with explicit type, `const x = ...` or (after `static`) `x = ...`. `inFor`: the terminator is `;`
// and is consumed here. If `wordsIn` is given, the type words were already parsed by the caller (top level).

StmtP Parser::parseDecl(bool inFor, std::vector<std::string>* wordsIn, bool isStatic, bool isExtern) {
    Loc loc = cur().loc;
    const size_t from = p_;
    std::vector<std::string> words = wordsIn ? *wordsIn : typeWords();
    const bool isAuto = sawAuto_, isConstexpr = sawConstexpr_;
    sawAuto_ = sawConstexpr_ = false;
    auto group = mkS(SK::Group, loc);
    if (!wordsIn)
        for (auto& d : pending_) group->stmts.push_back(std::move(d));
    if (!wordsIn) pending_.clear();
    // `struct Point { ... }` / `struct Point;` alone: a type definition, no variable
    if (!inFor && !words.empty() && !declaratorFollows() && (words[0] == "struct" || words[0] == "union" || words[0] == "enum")) {
        acceptP(";");
        if (lastDefTag_ != words.back()) {
            auto f = mkS(SK::Struct, loc);
            f->name = words.back();
            f->isUnion = words[0] == "union";
            f->isFwd = true;
            if (words[0] == "enum") fail("an enum must have a body");
            group->stmts.push_back(std::move(f));
        }
        return group->stmts.size() == 1 ? std::move(group->stmts[0]) : std::move(group);
    }
    // `int[] x, y`: the `[]` belongs to the type, so every name is a slice
    int shared = 0;
    while (isP("[") && at(1).k == T::Punct && at(1).text == "]") { p_ += 2; shared++; }
    do {
        if (shared) ptrQual_.clear();
        int ptr = shared ? 0 : pointers();  // `int[]* p`: the `*` is the slice's (sliceSuffix), not the element's
        sharedSlices_ = shared;
        if (isAuto && std::all_of(words.begin(), words.end(), [](const std::string& w) { return kQualWords.contains(w); }))
            ptr = 0;  // `auto *p = &v`: the pointer comes from the value
        const std::string pq = ptr ? ptrQual_ : "";
        Loc nloc = cur().loc;
        auto d = mkS(SK::Decl, nloc);
        refAllowed_ = blockDepth_ > 0 && !wordsIn;  // `int &r = xs[i]`: another name for it
        Type ty = declarator(words, ptr, d->name, nloc, false);
        if (blockDepth_ > 0 && isKnownTypedef(d->name)) hidden_.push_back(d->name);  // C: the name is the variable's now
        const bool ref = sawRef_;
        d->loc = nloc;
        d->attrs = trailingAttrs();
        if (cpp_ && !cur().nl && (isP("(") || isP("{"))) d->e = cppArgs(mk(EK::Raw, nloc, ""));  // `T x(a, b)`
        if (isP("(") && blockDepth_ > 0 && !wordsIn && group->stmts.empty()) {
            if (at(pastGroup(0)).text == "{") fail("nested functions are a GNU extension that only gcc has");
            // `extern void abort(void);` in a body: a prototype, kept for the C compiler as written
            while (!isP(";") && cur().k != T::Eof && !cur().nl) p_++;
            auto raw = mkS(SK::Directive, loc);
            raw->name = std::string(isStatic ? "static " : isExtern ? "extern " : "");
            for (size_t i = from; i < p_; i++) raw->name += t_[i].text + " ";
            raw->name += ";";
            acceptP(";");
            return raw;
        }
        if (isP("(")) fail("nested function declarations are not supported");
        d->isStatic = isStatic;
        d->isExtern = isExtern;
        // the variable itself is const: `const int x`, `char* const p`; not `const char* p`
        d->isConst = ptr ? pq.contains("const")
                         : std::find(words.begin(), words.end(), "const") != words.end();
        if (ty.k == TK::Unknown && !(ty.c.empty() || ty.c == "const" || ty.c == "volatile" || ty.c == "const volatile"))
            fail("expected a type");
        d->type = ty;
        d->isConstexpr = isConstexpr;
        d->maybeUnused = maybeUnused_;
        d->byRef = ref;
        if (isConstexpr) d->isConst = true;
        if (ref && !isP("=")) fail("a reference needs what it refers to: '&" + d->name + " = ...'");
        if (d->e) {}
        else if (acceptP("=")) d->e = isP("{") ? parseInitList() : parseAssign();
        else if (ty.k == TK::Unknown) fail("the type of '" + d->name + "' is inferred, so it needs an initializer");
        group->stmts.push_back(std::move(d));
    } while (acceptP(","));
    sharedSlices_ = 0;
    if (inFor) expectP(";");
    else if (!(condDecl_ && isP(")"))) endStmt();
    if (group->stmts.size() == 1) return std::move(group->stmts[0]);
    return group;
}

// typedef <type> Name;   (struct/enum definitions are allowed inside the type)

StmtP Parser::parseTypedef() {
    Loc loc = cur().loc;
    p_++;
    auto words = typeWords();
    if (words.empty()) fail("expected a type after 'typedef'");
    auto g = mkS(SK::Group, loc);
    for (auto& d : pending_) g->stmts.push_back(std::move(d));
    pending_.clear();
    do {
        int ptr = pointers();
        auto s = mkS(SK::Typedef, cur().loc);
        Loc nl = cur().loc;
        Type ty = declarator(words, ptr, s->name, nl, false);
        s->loc = nl;
        s->type = ty;
        if (ty.k == TK::Owned) fail("a typedef of owned<T> is not supported yet");
        Type full = ty;  // keep what a pointer points to: `*p` and `p->x` need it
        if ((ty.k == TK::Ptr || ty.k == TK::Str) && !full.elem && !full.c.empty() && full.c.back() == '*')
            full.elem = std::make_shared<Type>(typeFromC(full.c.substr(0, full.c.size() - 1)));
        const bool keep = ty.k == TK::FuncPtr || ty.k == TK::Array || ty.k == TK::Slice || ty.k == TK::Ptr || ty.k == TK::Str;
        s->attrs = trailingAttrs();
        std::string all = s->attrs;  // the attribute may also stand before the name, among the type words
        for (const std::string& w : words) all += " " + w;
        std::set<std::string> active;  // a macro type, `vector(8, short)`, says what it is once expanded
        for (const std::string& w : words)
            if (w.starts_with("typeof#")) all += " " + expand(typeofs_[w].c, active, 0);
        // vectors, and aliases of a type only C understands (`typedef unsigned __int128 u128`)
        if (all.contains("vector_size") || all.contains("ext_vector_type") ||
            arithOpaque(ty)) {
            declareArithType(s->name);
            declareType(s->name, TK::Other, s->name, false);
        } else {
            declareType(s->name, ty.k, s->name, false, keep ? &full : nullptr);
        }
        g->stmts.push_back(std::move(s));
    } while (acceptP(","));
    endStmt();
    return g;
}

}  // namespace hn
