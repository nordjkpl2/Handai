// The file level: items, #if guards, struct methods, and code outside functions (the implicit main).
#include "parser_impl.hpp"

namespace hn {

Program Parser::program() {
    Program prog;
    std::vector<size_t> cond;  // open #if blocks: the directive that started the current branch of each
    std::set<size_t> marked;   // branches that hold declarations
    const bool hasMain = module_ || definesMain();
    const std::set<std::string> changing = changingMacros();
    MacroState state;
    std::shared_ptr<const MacroState> snapshot;
    int ifDepth = 0;
    int seg = 0;
    bool items = false;  // an item seen: a later `#include` keeps its place after it
    while (cur().k != T::Eof) {
        skipAttrs();
        if (cur().k == T::Eof) break;
        if (cur().k == T::Directive) {
            const std::string text = cur().text, d = directiveWord(text);
            if (d == "if" || d == "ifdef" || d == "ifndef") cond.push_back(prog.directives.size());
            else if ((d == "else" || d.starts_with("elif")) && !cond.empty()) cond.back() = prog.directives.size();
            else if (d == "endif" && !cond.empty()) cond.pop_back();
            else if (d == "define") { noteMacro(text); noteDef(text); }
            else if (d == "undef") defs_.erase(macroName(text));
            else if (d == "include") {
                includeLocal(text, prog);
                // `#include "x"` keeps its place after the items before it; a `<system>` header only declares: to the top
                if (items && text.contains('"')) { seg++; items = false; }
            }
            if (d == "if" || d == "ifdef" || d == "ifndef") ifDepth++;
            else if (d == "endif") ifDepth--;
            // A macro that changes along the file cannot move to the top: it travels with the items.
            if (!ifDepth && (d == "define" || d == "undef") && changing.contains(macroName(text))) {
                state[macroName(text)] = text;
                snapshot = std::make_shared<const MacroState>(state);
                p_++;
            } else if (d == "pragma" && (text.contains("push_macro") || text.contains("pop_macro"))) {
                fail("#pragma push_macro/pop_macro: hn moves macros to the top, so their order would change");
            } else if (d == "pragma") {  // order against the types matters (#pragma pack)
                if (!text.contains("once")) {
                    prog.types.push_back(directiveStmt());
                    prog.types.back()->seg = seg;
                    guardNew(prog, cond, marked, prog.types.size() - 1, prog.funcs.size(), top_.size());
                } else {
                    p_++;
                }
            } else {
                prog.directives.push_back({text, cur().loc, seg});
                p_++;
            }
            continue;
        }
        const size_t types = prog.types.size(), funcs = prog.funcs.size(), top = top_.size();
        const size_t raws = prog.rawFuncs.size();
        while (isId("__extension__")) p_++;
        skipAttrs();
        sawAuto_ = sawConstexpr_ = false;
        bool cppFunction = false;
        if (cur().k == T::Using) {
            p_++;  // the loader has already followed it
        } else if (cpp_ && cppItemAhead(cppFunction)) {
            StmtP raw = cppRaw(true);
            (cppFunction ? prog.rawFuncs : prog.types).push_back(std::move(raw));
        } else if ((isId("extern") || isId("export")) && at(1).k == T::Str) {
            const bool exp = isId("export");
            p_++;
            if (cur().text != "\"C\"") fail("expected \"C\"");
            p_++;
            if (acceptP("{")) {
                while (!acceptP("}")) {
                    if (cur().k == T::Eof) fail("missing '}'");
                    if (!acceptP(";")) topDecl(prog, !exp, exp);
                }
            } else {
                topDecl(prog, !exp, exp);
            }
        } else if (isId("_Static_assert") || isId("static_assert")) {
            prog.types.push_back(staticAssert());
        } else if (acceptP(";")) {
        } else if (atAsm()) {
            prog.types.push_back(asmStmt());
        } else if (macroHeadedFunction()) {
            prog.rawFuncs.push_back(rawFunction(prog));
        } else if (hasMain && macroLine()) {  // `DECLARE_LIST(int)`: a macro that expands to declarations
            prog.types.push_back(rawMacro());
            for (auto& n : expandedNames(prog.types.back()->name)) prog.headerMacros.insert(n);
        } else if (cur().k == T::Ident && at(1).k == T::Punct && at(1).text == "=") {
            topAssign();
        } else if (isId("fn") && !isKnownTypedef("fn") && at(1).k == T::Ident && at(2).text == "(") {
            // `fn f(int a) {`: no return type written; never valid C, so no C meaning changes
            p_++;
            Func f;
            f.loc = cur().loc;
            f.name = expectIdent("a function name");
            f.inferRet = true;
            expectP("(");
            params(f);
            expectP(")");
            f.body = parseBlock();
            for (auto& d : pending_) prog.types.push_back(std::move(d));
            pending_.clear();
            prog.funcs.push_back(std::move(f));
        } else if (cur().k == T::Ident && at(1).text == "(" && !kKeywords.contains(cur().text) && !macros_.contains(cur().text) && !startsDecl() &&
                   pastGroup(1) && at(pastGroup(1)).text == "{" && !at(pastGroup(1)).nl) {
            // `sw(int x) { ... }`: no return type, inferred as with `fn` (C has no meaning for it at file level)
            Func f;
            f.loc = cur().loc;
            f.name = expectIdent("a function name");
            f.inferRet = f.name != "main";
            if (!f.inferRet) f.ret = typeOfKind(TK::Int);
            expectP("(");
            params(f);
            expectP(")");
            f.body = parseBlock();
            for (auto& d : pending_) prog.types.push_back(std::move(d));
            pending_.clear();
            prog.funcs.push_back(std::move(f));
        } else if (bareFunction()) {  // `main { ... }`: a name, then `{` on the same line
            Func f;
            f.loc = cur().loc;
            f.name = cur().text;
            if (f.name == "main") f.ret = typeOfKind(TK::Int);
            else f.inferRet = true;  // like `fn`: the first `return value` gives the type, none = void
            p_++;
            f.body = parseBlock();
            for (auto& d : pending_) prog.types.push_back(std::move(d));
            pending_.clear();
            prog.funcs.push_back(std::move(f));
        } else if (startsTopStmt()) {
            if (isId("main") && at(1).text == "(") fail("write `int main()`: a function needs a return type");
            StmtP s = parseStmt();
            top_.push_back({std::move(s), Top::Stmt});
        } else {
            const size_t start = p_;
            try {
                topDecl(prog, false, false);
            } catch (const CompileError& e) {
                if (!cpp_ && !copyUnread_) throw;
                p_ = start;
                blockDepth_ = 0;
                hidden_.clear();
                prog.types.resize(types);
                prog.funcs.resize(funcs);
                top_.resize(top);
                pending_.clear();
                if (cpp_) prog.rawFuncs.push_back(cppRaw(true));
                else placeRawItem(start, cRaw(true, e), prog);
            }
        }
        parseMethods(prog);
        guardNew(prog, cond, marked, types, funcs, top);
        for (size_t i = types; i < prog.types.size(); i++) { prog.types[i]->macros = snapshot; prog.types[i]->seg = seg; }
        for (size_t i = funcs; i < prog.funcs.size(); i++)
            if (!prog.funcs[i].fromHeader) { prog.funcs[i].macros = snapshot; prog.funcs[i].seg = seg; }
        for (size_t i = top; i < top_.size(); i++) { top_[i].s->macros = snapshot; top_[i].s->seg = seg; }
        for (size_t i = raws; i < prog.rawFuncs.size(); i++) { prog.rawFuncs[i]->macros = snapshot; prog.rawFuncs[i]->seg = seg; }
        items = items || prog.types.size() > types || prog.funcs.size() > funcs || top_.size() > top || prog.rawFuncs.size() > raws;  // `using` is none
    }
    finalMacros_ = snapshot;
    prog.segs = seg + 1;
    for (auto it = marked.rbegin(); it != marked.rend(); ++it)  // from the end: indices stay valid
        prog.directives.insert(prog.directives.begin() + (long long)*it + 1,
                               {"#define " + marker(*it) + " 1", prog.directives[*it].loc, prog.directives[*it].seg});
    placeTopLevel(prog);
    for (auto& f : synth_) prog.funcs.push_back(std::move(f));  // constructors of the enums with data
    prog.dataEnums = std::move(dataEnums_);
    return prog;
}

bool Parser::allCaps(const std::string& n) {
    return n.size() > 1 && std::all_of(n.begin(), n.end(), [](char c) {
               return std::isupper((unsigned char)c) || std::isdigit((unsigned char)c) || c == '_';
           });
}

bool Parser::macroHeadedFunction() const {
    return cur().k == T::Ident && (macros_.contains(cur().text) || allCaps(cur().text)) && macroBlockAhead();
}

// Skips a method inside a struct body, to be parsed once the struct is complete.

bool Parser::deferMethod(const Stmt& s, size_t start) {
    size_t k = 0;
    while (at(k).text == "*") k++;
    if (at(k).k != T::Ident) return false;
    const size_t body = pastGroup(k + 1);
    if (!body || at(body).text != "{") return false;
    if (blockDepth_) fail("methods are only supported on file-level structs");
    methods_.push_back({s.name, s.isUnion, start});
    p_ += body;
    int depth = 0;
    do {
        if (cur().k == T::Eof) fail("missing '}'");
        if (isP("{")) depth++;
        else if (isP("}")) depth--;
        p_++;
    } while (depth > 0);
    acceptP(";");
    return true;
}

void Parser::parseMethods(Program& prog) {
    std::vector<Method> list;
    list.swap(methods_);
    const size_t back = p_;
    for (const Method& m : list) {
        p_ = m.at;
        skipAttrs();
        Func f;
        while (isId("static")) {
            f.staticMethod = true;
            p_++;
        }
        auto words = typeWords();
        if (words.empty()) fail("a method needs a return type");
        const int ptr = pointers();
        f.ret = sliceSuffix(baseType(words, ptr));
        f.loc = cur().loc;
        f.method = expectIdent("a method name");
        f.owner = (m.isUnion ? "union " : "struct ") + m.tag;
        f.name = "hn_" + m.tag + "_" + f.method;
        expectP("(");
        if (!f.staticMethod) {
            Param self;
            self.type = typeFromC(f.owner + "*");
            self.name = "this";
            f.params.push_back(std::move(self));
        }
        params(f);
        expectP(")");
        f.body = parseBlock();
        for (auto& d : pending_) prog.types.push_back(std::move(d));
        pending_.clear();
        prog.funcs.push_back(std::move(f));
    }
    p_ = back;
}

// Items parsed inside #if blocks are written back under the same condition. The condition is not repeated:
// the branch defines a marker where it was first evaluated, among the directives at the top.

void Parser::guardNew(Program& prog, const std::vector<size_t>& cond, std::set<size_t>& marked, size_t types, size_t funcs,
              size_t top) {
    if (cond.empty() || (types == prog.types.size() && funcs == prog.funcs.size() && top == top_.size())) return;
    marked.insert(cond.back());  // an inner marker already implies the outer ones
    const std::string guard = "#ifdef " + marker(cond.back()) + "\n", endif = "#endif\n";
    for (size_t i = types; i < prog.types.size(); i++) { prog.types[i]->guard = guard; prog.types[i]->endif = endif; }
    for (size_t i = funcs; i < prog.funcs.size(); i++) { prog.funcs[i].guard = guard; prog.funcs[i].endif = endif; }
    for (size_t i = top; i < top_.size(); i++) { top_[i].s->guard = guard; top_[i].s->endif = endif; }
}

// Not C (`x {` is never valid at file level), so no C meaning changes. `{` on the next line stays a block.
bool Parser::bareFunction() const {
    return cur().k == T::Ident && at(1).k == T::Punct && at(1).text == "{" && !at(1).nl &&
           !startsDecl() && !isKnownTypedef(cur().text) && !isTagName(cur().text);
}

bool Parser::definesMain() const {
    for (size_t i = 0; i + 1 < t_.size(); i++)
        if (t_[i].k == T::Ident && t_[i].text == "main" && t_[i + 1].text == "{" && !t_[i + 1].nl &&
            (i == 0 || t_[i - 1].nl || t_[i - 1].text == ";" || t_[i - 1].text == "}" || t_[i - 1].text == "]" ||
             t_[i - 1].text == "*" || (t_[i - 1].k == T::Ident && t_[i - 1].text != "struct" &&
                                        t_[i - 1].text != "union" && t_[i - 1].text != "enum"))) return true;
    for (size_t i = 1; i + 1 < t_.size(); i++)
        if (t_[i].k == T::Ident && t_[i].text == "main" && t_[i + 1].text == "(" && t_[i - 1].k == T::Ident) return true;
    return false;
}

bool Parser::atAttribute() const {
    return cur().k == T::Ident && kAttrWords.contains(cur().text) && at(1).k == T::Punct && at(1).text == "(";
}

Type Parser::arrays(Type t) {
    auto dims = dimList();
    return wrapDims(std::move(t), dims);
}

Type Parser::parseType() {
    auto w = typeWords();
    int ptr = pointers();
    std::string nm;
    Loc l = cur().loc;
    return declarator(w, ptr, nm, l, true);
}

// ---- top level ----

void Parser::topDecl(Program& prog, bool externC, bool exportC) {
    bool isStatic = false, isExtern = false;
    while (isId("static") || isId("extern")) {
        (isId("static") ? isStatic : isExtern) = true;
        p_++;
    }
    if (isId("typedef")) {
        StmtP g = parseTypedef();
        for (auto& x : g->stmts) prog.types.push_back(std::move(x));
        return;
    }
    auto words = typeWords();
    // `inline static int f()`; but `struct P { }` followed by `static` on a new line is two declarations
    if (!words.empty() && isId("static") && !(cur().nl && t_[p_ - 1].text == "}")) {
        isStatic = true;
        p_++;
        for (auto& w : typeWords()) words.push_back(w);
    }
    for (auto& d : pending_) prog.types.push_back(std::move(d));
    pending_.clear();
    if (words.empty()) {
        // `static x = 5` at file level: inferred global
        if (!(cur().k == T::Ident && at(1).k == T::Punct && at(1).text == "=")) fail("expected a declaration");
        if (externC) fail("extern \"C\" variables are not supported yet");
        addGlobals(parseDecl(false, &words, isStatic, isExtern));
        return;
    }
    // type definition alone: `struct Point { ... }` (already queued above) or `struct Point;`
    if (!declaratorFollows() && (words[0] == "struct" || words[0] == "union" || words[0] == "enum")) {
        acceptP(";");
        if (!pendingWasDef(words) && words[0] != "enum") {  // `enum E;` has no forward form in C: the name is known already
            auto f = mkS(SK::Struct, cur().loc);
            f->name = words.back();
            f->isUnion = words[0] == "union";
            f->isFwd = true;
            prog.types.push_back(std::move(f));
        }
        return;
    }
    size_t save = p_;
    int ptr = pointers();
    Type rt = sliceSuffix(baseType(words, ptr));
    // `int (*get(void))(int)`: a function returning a function pointer
    const bool returnsFn = isP("(") && at(1).text == "*" && at(2).k == T::Ident && at(3).text == "(";
    if (returnsFn) p_ += 2;
    // `int main { ... }`, `int[] main {`: a typed `main` without `()`, as the bare `main {`
    if (!returnsFn && isId("main") && at(1).text == "{" && !at(1).nl) {
        Func f;
        f.isStatic = isStatic;
        f.loc = cur().loc;
        f.ret = rt;
        f.name = "main";
        p_++;
        f.body = parseBlock();
        for (auto& d : pending_) prog.types.push_back(std::move(d));
        pending_.clear();
        prog.funcs.push_back(std::move(f));
        return;
    }
    if (cur().k == T::Ident && at(1).k == T::Punct && at(1).text == "(" && !(cpp_ && constructorAhead())) {
        if (sawConstexpr_) fail("constexpr functions are not supported");
        Func f;
        f.externC = externC;
        f.exportC = exportC;
        f.isStatic = isStatic;
        f.loc = cur().loc;
        f.ret = rt;
        f.name = expectIdent("a function name");
        expectP("(");
        const bool oldStyle = !returnsFn && oldStyleAhead();
        const bool empty = isP(")");
        if (!oldStyle) {
            params(f);
            expectP(")");
        }
        if (returnsFn) {
            expectP(")");
            expectP("(");
            std::vector<Param> ps;
            bool variadic = false;
            paramList(ps, variadic);
            expectP(")");
            f.ret = fnPtrType(rt, ps, variadic);
        }
        if (oldStyle) {
            oldStyleFunction(f);
        } else {
            f.attrs = trailingAttrs();
            if (isP("{")) {
                if (externC) fail("an extern \"C\" function cannot have a body");
                f.body = parseBlock();
            } else {
                f.unprototyped = empty && !externC;
                endStmt();
            }
        }
        prog.funcs.push_back(std::move(f));
        return;
    }
    if (externC) fail("extern \"C\" variables are not supported yet");
    p_ = save;
    addGlobals(parseDecl(false, &words, isStatic, isExtern));
}

// topDecl's flushed definition, if any, is the last queued type

bool Parser::pendingWasDef(const std::vector<std::string>& words) const {
    return lastDefTag_ == words.back();
}

void Parser::addGlobals(StmtP d) {
    if (d->k == SK::Group) for (auto& x : d->stmts) top_.push_back({std::move(x), Top::Decl});
    else top_.push_back({std::move(d), Top::Decl});
}

// At file level: not a declaration, so a statement of the implicit main.

bool Parser::startsTopStmt() const {
    if (cur().k != T::Ident) return true;  // `{`, `*p = 0`, `++n`
    if (atDefer()) return true;
    return !(isId("static") || isId("extern") || isId("typedef") || startsDecl());
}

// `x = 5` (also `x = 1, y = 2`): a global or a statement, decided once the whole file is read.

void Parser::topAssign() {
    do {
        auto s = mkS(SK::Expr, cur().loc);
        s->e = parseAssign();
        top_.push_back({std::move(s), Top::Assign});
    } while (acceptP(","));
    endStmt();
}

// True if C would refuse `e` as the initializer of a global.

bool Parser::needsRuntime(const Expr& e, const std::set<std::string>& locals, const std::set<std::string>& values) {
    if (e.k == EK::Call || e.k == EK::Assign || e.k == EK::Postfix || e.k == EK::SliceOp || e.k == EK::StmtExpr) return true;
    if (e.k == EK::Raw) return true;  // C++: a constructor, a lambda
    if (e.k == EK::Unary && (e.text == "++" || e.text == "--")) return true;
    if (e.k == EK::Unary && e.text == "&" && e.kids[0]->k == EK::Ident) return locals.contains(e.kids[0]->text);
    if (e.k == EK::Ident) return locals.contains(e.text) || values.contains(e.text);
    if (e.k == EK::SizeofE) return false;
    for (auto& k : e.kids)
        if (k && needsRuntime(*k, locals, values)) return true;
    return false;
}

// Statements outside any function make the file a script: they become main's body.
// `x = ...` is a local of main (stays in registers). Typed decls with a constant stay globals, like C.

void Parser::placeTopLevel(Program& prog) {
    const hn::Stmt* first = nullptr;
    for (auto& t : top_)
        if (t.kind == Top::Stmt) { first = t.s.get(); break; }
    const bool script = first != nullptr;
    if (script)
        for (auto& f : prog.funcs)
            if (f.name == "main")
                throw CompileError{first->loc, "this file has a main(): put this line inside it, or remove main()"};

    Func main;
    if (script) {
        main.name = "main";
        main.ret = typeOfKind(TK::Int);
        main.loc = first->loc;
        main.body = mkS(SK::Block, first->loc);
    }
    if (script) main.macros = finalMacros_;
    std::set<std::string> globals, values;  // `values`: non-array globals, not usable in a C constant
    for (auto& t : top_) {
        if (t.kind == Top::Stmt) {
            main.body->stmts.push_back(std::move(t.s));
        } else if (t.kind == Top::Assign) {
            Expr& lhs = *t.s->e->kids[0];
            if (script) {
                if (!globals.contains(lhs.text)) prog.scriptVars.insert(lhs.text);
                main.body->stmts.push_back(std::move(t.s));
            } else {
                auto d = mkS(SK::Decl, lhs.loc);
                d->name = lhs.text;
                d->macros = t.s->macros;
                d->seg = t.s->seg;
                d->e = std::move(t.s->e->kids[1]);
                prog.globals.push_back(std::move(d));
            }
        } else {
            hn::Stmt& d = *t.s;
            bool local = false;
            if (script && !d.isStatic && d.k == SK::Decl) {
                local = d.e && needsRuntime(*d.e, prog.scriptVars, values);
                for (const Type* ty = &d.type; ty && ty->k == TK::Array; ty = ty->elem.get())
                    if (ty->len && needsRuntime(*ty->len, prog.scriptVars, {})) local = true;
            }
            if (local) {
                prog.scriptVars.insert(d.name);
                main.body->stmts.push_back(std::move(t.s));
            } else {
                globals.insert(d.name);
                if (d.type.k != TK::Array) values.insert(d.name);
                prog.globals.push_back(std::move(t.s));
            }
        }
    }
    if (script) {
        prog.scriptAt = main.loc;
        prog.funcs.push_back(std::move(main));
    }
}

}  // namespace hn
