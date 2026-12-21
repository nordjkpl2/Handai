// Functions, declarations and statements.
#include "sema_impl.hpp"

namespace hn {

namespace {

// The variables a statement uses, and the ones it declares itself.
void namesIn(const Stmt& s, std::set<std::string>& used, std::set<std::string>& own);

void namesIn(const Expr& e, std::set<std::string>& used, std::set<std::string>& own) {
    if (e.k == EK::Ident && e.var) used.insert(e.text);
    if (e.k == EK::Assign && e.declares) own.insert(e.kids[0]->text);
    for (auto& k : e.kids)
        if (k) namesIn(*k, used, own);
    if (e.body) namesIn(*e.body, used, own);
}

void namesIn(const Stmt& s, std::set<std::string>& used, std::set<std::string>& own) {
    if (s.k == SK::Decl) own.insert(s.name);
    for (const Expr* e : {s.e.get(), s.step.get()})
        if (e) namesIn(*e, used, own);
    for (auto& c : s.stmts) namesIn(*c, used, own);
    for (const Stmt* c : {s.init.get(), s.body.get(), s.els.get()})
        if (c) namesIn(*c, used, own);
}

}  // namespace

// ---- functions / statements ----

void Sema::func(Func& f) {
    const bool cAbi = f.externC || f.exportC;
    const char* abi = f.externC ? "extern \"C\"" : "export \"C\"";
    if (cAbi && (f.ret.k == TK::Slice || f.ret.k == TK::Owned))
        err(f.loc, std::string(abi) + " functions can only use C types");
    for (auto& p : f.params) {
        if (cAbi && (p.type.k == TK::Slice || p.type.k == TK::Owned || p.mode != PMode::Value))
            err(f.loc, std::string(abi) + " functions can only use C types (pass a slice as `xs.ptr, xs.len`)");
        if (p.mode == PMode::Take && p.type.k != TK::Owned) err(f.loc, "'take' needs an owned<T> parameter: '" + p.name + "'");
        if (p.mode == PMode::Mut && f.name == "main") err(f.loc, "main cannot have 'mut' parameters");
    }
    visitType(f.ret);
    if (!f.body) return;
    curFn_ = &f;
    if (!f.method.empty()) {
        auto st = structs_.find(f.owner);
        if (st != structs_.end() && member(*st->second, f.method)) err(f.loc, "'" + f.method + "' is already a member of '" + f.owner + "'");
    }
    labels_.clear();
    activeDefers_ = 0;
    for (auto& s : f.body->stmts) collectLabels(*s);
    push();
    for (size_t i = 0; i < f.params.size(); i++) {
        Param& p = f.params[i];
        if (p.name.empty()) continue;
        p.var = declare(p.name, p.type, f.loc, false);
        p.var->isGlobal = false;
        p.var->isParam = true;
        p.var->mode = p.mode;
        p.var->param = (int)i;
    }
    for (auto& s : f.body->stmts) stmt(*s, &f);  // params and body share one scope, as in C
    pop();
    curFn_ = nullptr;
}

// defaults are expanded at the call site: only names valid everywhere

void Sema::defaults(Func& f) {
    bool had = false;
    for (auto& p : f.params) {
        if (!p.def) {
            if (had) err(f.loc, "'" + p.name + "' needs a default value too: it follows a parameter that has one");
            continue;
        }
        had = true;
        Type t = expr(*p.def);
        if (!constantDefault(*p.def) || p.mode != PMode::Value)
            err(p.def->loc, "a default argument must be a constant (literal, enum value or macro) of a plain parameter");
        else if (!compatible(p.type, t)) err(p.def->loc, "the default of '" + p.name + "' is a '" + shown(t) + "', not a '" + shown(p.type) + "'");
    }
}

bool Sema::constantDefault(const Expr& e) {
    if (e.k == EK::Int || e.k == EK::Float || e.k == EK::Str || e.k == EK::Char || e.k == EK::SizeofT) return true;
    if (e.k == EK::Ident) return !e.var || e.var->isConst;
    if (e.k == EK::Unary && (e.text == "-" || e.text == "~" || e.text == "!")) return constantDefault(*e.kids[0]);
    if (e.k == EK::Binary && e.text != ",") return constantDefault(*e.kids[0]) && constantDefault(*e.kids[1]);
    return false;
}

void Sema::collectLabels(const Stmt& s) {
    if (s.k == SK::Label && !labels_.insert(s.name).second) err(s.loc, "duplicate label '" + s.name + "'");
    for (auto& c : s.stmts) collectLabels(*c);
    if (s.body) collectLabels(*s.body);
    if (s.els) collectLabels(*s.els);
    if (s.init) collectLabels(*s.init);
    if (s.e) collectLabels(*s.e);
    if (s.step) collectLabels(*s.step);
}

void Sema::collectLabels(const Expr& e) {
    if (e.k == EK::StmtExpr && e.body) collectLabels(*e.body);
    for (auto& k : e.kids)
        if (k) collectLabels(*k);
}

void Sema::decl(Stmt& s, Func* fn) {
    visitType(s.type);
    const bool infer = s.type.k == TK::Unknown;  // `const x = 5`, `static x = 5`
    const bool global = fn == nullptr;
    auto make = [&] {
        const bool unusedOk = s.maybeUnused || s.attrs.contains("unused") ||
                              s.type.c.contains("unused");
        const bool fileStatic = global && staticNames_.contains({s.loc.file, s.name});
        s.var = declare(s.name, s.type, s.loc, !global && !s.isExtern && !unusedOk, global && (s.isExtern || !s.e),
                        fileStatic ? s.loc.file : -1);
        if (fileStatic && clashes(s.name)) s.var->name = s.name = s.name + "__hn" + std::to_string(s.loc.file);
        s.var->isStatic = s.isStatic || s.isExtern;
        s.var->isConst = s.isConst;
        s.var->isConstexpr = s.isConstexpr;
        s.var->ref = s.byRef;
    };
    if (s.isConstexpr && !s.e) err(s.loc, "a constexpr needs a value");
    if (inDefer_ && s.isStatic) err(s.loc, "a defer cannot declare a static variable");
    if (s.byRef) {
        reference(s);
        make();
        return;
    }
    if (!infer) make();  // as in C, the name is visible inside its own initializer
    if (s.e) {
        if (s.e->k == EK::InitList) {
            if (infer) inferFail(s.loc, s.name);
            else initList(*s.e, s.type);
        } else {
            Type rt = expr(*s.e);
            if (infer) {
                rt = decay(rt);
                if (!inferable(rt)) inferFail(s.loc, s.name);
                s.type = rt;
            } else if (!convert(*s.e, s.type, rt) && !compatible(s.type, rt)) {
                err(s.e->loc, "cannot initialize '" + shown(s.type) + "' with '" + shown(rt) + "'");
            }
        }
    }
    if (s.type.k == TK::Void) err(s.loc, "variable '" + s.name + "' has type void");
    if (infer) make();
    if (s.type.k == TK::Owned) {
        if (s.e && s.var) s.var->deleter = deleterOf(*s.e);
        P_.usesOwned = true;
        if (global || s.isStatic || s.isExtern) err(s.loc, "an owned<T> must be a local variable or a parameter");
        else if (inStmtExpr_) err(s.loc, "an owned<T> inside ({ ... }) is not supported");
        else if (!s.e) err(s.loc, "an owned<T> needs a value: '" + s.name + " = owned(...)'");
    }
    const Type* elem = &s.type;
    while (elem->k == TK::Array && elem->elem) elem = elem->elem.get();
    if (P_.owning(*elem)) {  // its fields are freed at its end: one known value, set from the start
        if (elem != &s.type || global || s.isStatic || s.isExtern || inStmtExpr_)
            err(s.loc, "a struct with owned<T> fields must be a single local variable or a parameter");
        else if (!s.e) err(s.loc, "'" + s.name + "' has owned<T> fields: give it a value ('= {}' leaves them empty)");
    }
}

void Sema::stmt(Stmt& s, Func* fn) {
    switch (s.k) {
        case SK::Block: {
            const int defers = activeDefers_;
            push();
            for (auto& c : s.stmts) stmt(*c, fn);
            pop();
            activeDefers_ = defers;
            break;
        }
        case SK::Group:
            for (auto& c : s.stmts) stmt(*c, fn);
            break;
        case SK::Decl: decl(s, fn); break;
        case SK::DoWhile:
            loops_.push_back(&s);
            stmt(*s.body, fn);
            loops_.pop_back();
            expr(*s.e);
            break;
        case SK::Switch: {
            if (dataSwitch(s)) { stmt(s, fn); break; }
            Type t = expr(*s.e);
            if (t.known() && !t.integral() && !opaque(t)) err(s.e->loc, "switch needs an integer value");
            cases_.emplace_back();
            hasDefault_.push_back(false);
            for (auto& c : s.body->stmts)
                if (c->k == SK::Defer) err(c->loc, "put this defer inside braces: a 'case' cannot jump past it");
            loops_.push_back(&s);
            switchDefers_.push_back(activeDefers_);
            stmt(*s.body, fn);
            switchDefers_.pop_back();
            loops_.pop_back();
            cases_.pop_back();
            hasDefault_.pop_back();
            break;
        }
        case SK::Case: {
            if (!switchDefers_.empty() && activeDefers_ > switchDefers_.back()) err(s.loc, "a 'case' cannot jump past a defer");
            Type t = expr(*s.e);
            if (s.step) { expr(*s.step); break; }
            if (cases_.empty()) { err(s.loc, "'case' outside a switch"); break; }
            if (t.known() && !t.integral() && !opaque(t)) err(s.e->loc, "case value must be an integer");
            std::string key = constKey(*s.e);
            if (!key.empty() && !cases_.back().insert(key).second) err(s.loc, "duplicate case value");
            break;
        }
        case SK::Default:
            if (cases_.empty()) err(s.loc, "'default' outside a switch");
            else if (hasDefault_.back()) err(s.loc, "duplicate 'default' in switch");
            else hasDefault_.back() = true;
            break;
        case SK::Struct: {
            if (s.isFwd) break;
            std::string key = (s.isUnion ? "union " : "struct ") + s.name;
            auto prev = structs_.find(key);
            if (prev != structs_.end()) {
                if (prev->second->guard == s.guard && s.guard.empty()) err(s.loc, "'" + key + "' is defined twice");
                lenient_.insert(&s);
            }
            for (auto& m : s.stmts)
                if (m->k == SK::Directive) lenient_.insert(&s);
            structs_[key] = &s;
            std::set<std::string> seen;
            fields(s, seen, fn);
            break;
        }
        case SK::Enum:
            for (auto& d : s.stmts) {
                if (d->k == SK::Directive) { directive(d->name); continue; }
                if (d->e) expr(*d->e);
                declare(d->name, d->type, d->loc, false)->isConst = true;
            }
            break;
        case SK::Typedef: {
            auto it = structs_.find(baseKey(s.type.c));
            if (it != structs_.end() && s.type.k == TK::Other) structs_[s.name] = it->second;
            break;
        }
        case SK::Expr:
            discarded_ = s.e.get();
            expr(*s.e, true);
            discarded_ = nullptr;
            break;
        case SK::Return:
            if (inDefer_) err(s.loc, "'return' cannot leave a defer");
            if (s.e) {
                Type rt = expr(*s.e);
                if (fn && fn->inferRet && !fn->ret.known()) {
                    if (!rt.known()) err(s.e->loc, "cannot tell the return type of '" + fn->name + "': write it");
                    fn->ret = rt;
                }
                if (fn && fn->ret.known() && fn->ret.k != TK::Void && rt.k != TK::Void && !convert(*s.e, fn->ret, rt) &&
                    !compatible(fn->ret, rt))
                    err(s.e->loc, "cannot return '" + shown(rt) + "' from a function returning '" + shown(fn->ret) + "'");
            }
            break;
        case SK::If:
            expr(*s.e);
            stmt(*s.body, fn);
            if (s.els) stmt(*s.els, fn);
            break;
        case SK::While:
            expr(*s.e);
            loops_.push_back(&s);
            stmt(*s.body, fn);
            loops_.pop_back();
            break;
        case SK::For:
            push();
            if (s.init) stmt(*s.init, fn);
            if (s.e) expr(*s.e);
            if (s.step) expr(*s.step);
            loops_.push_back(&s);
            stmt(*s.body, fn);
            loops_.pop_back();
            if (s.parallel) parFor(s);
            pop();
            break;
        case SK::Goto:
            if (inDefer_) err(s.loc, "'goto' cannot be used inside a defer");
            if (s.e) expr(*s.e);
            else if (!labels_.contains(s.name)) err(s.loc, "no label '" + s.name + "' in this function");
            break;
        case SK::MacroBlock:
            push();
            for (auto& n : s.args) {
                if (Var* v = find(n)) v->used = true;
                else if (!findFunc(n, s.loc) && !macros_.contains(n) && !isKnownTypedef(n)) declare(n, Type{}, s.loc, false);
            }
            inMacroBlock_++;
            stmt(*s.body, fn);
            inMacroBlock_--;
            pop();
            break;
        case SK::RangeFor: rangeFor(s, fn); break;
        case SK::Directive: {
            directive(s.name);
            for (const std::string& n : s.args) {  // C or C++ written as it is
                if (n[0] == '+') declare(n.substr(1), {TK::Unknown, "auto"}, s.loc, false);
                else if (Var* v = find(n)) {
                    v->used = true;
                    if (v->info->type.k == TK::Owned && !v->info->isGlobal)
                        err(s.loc, std::string(P_.cpp ? "C++" : "C") + " copied as written cannot use the owned<T> '" + n +
                                       "' (hn cannot see how long it is kept): use a plain pointer to it");
                    s.copied.push_back(v->info);
                } else if (s.asWritten && !P_.cpp && fn && !findFunc(n, s.loc) && !macros_.contains(n) && !isKnownTypedef(n)) {
                    declare(n, Type{}, s.loc, false);  // it may declare n: the C compiler knows
                }
            }
            if (!fn || s.name.empty() || s.name[0] != '#') break;
            const size_t i = s.name.find_first_not_of("# \t");
            const std::string d = i == std::string::npos ? "" : s.name.substr(i);
            if (d.starts_with("if")) {
                condMarks_.push_back(scopes_.back().size());
            } else if ((d.starts_with("else") || d.starts_with("elif")) && !condMarks_.empty()) {
                if (scopes_.back().size() > condMarks_.back()) scopes_.back().resize(condMarks_.back());
            } else if (d.starts_with("endif") && !condMarks_.empty()) {
                condMarks_.pop_back();
            }
            break;
        }
        case SK::StaticAssert: expr(*s.e); break;
        case SK::Label:
            if (inDefer_) err(s.loc, "a defer cannot have labels");
            break;
        case SK::Break:
        case SK::Continue: jump(s); break;
        case SK::Defer: deferred(s, fn); break;
    }
}

// `defer stmt`: checked where it is written, run on every way out of its block.
void Sema::deferred(Stmt& s, Func* fn) {
    const size_t floor = loopFloor_;
    loopFloor_ = loops_.size();
    inDefer_++;
    stmt(*s.body, fn);
    inDefer_--;
    loopFloor_ = floor;
    activeDefers_++;
    // defer is copied to each exit: names must resolve the same there
    std::set<std::string> used, own;
    namesIn(*s.body, used, own);
    for (const std::string& n : used)
        if (!own.contains(n)) held_.push_back({n, scopes_.size(), s.loc.line});
}

// `break` / `continue`, plain or naming a loop (C2y).
void Sema::jump(Stmt& s) {
    const bool brk = s.k == SK::Break;
    const std::string word = brk ? "'break'" : "'continue'";
    for (size_t i = loops_.size(); i-- > 0;) {
        Stmt& l = *loops_[i];
        if (s.name.empty() ? !brk && l.k == SK::Switch : l.label != s.name) continue;
        if (i < loopFloor_) {
            err(s.loc, word + " cannot leave a defer");
        } else if (!s.name.empty()) {
            if (!brk && l.k == SK::Switch) err(s.loc, "'continue' needs a loop, and '" + s.name + "' is a switch");
            (brk ? l.brkUsed : l.cntUsed) = true;
        }
        return;
    }
    if (!s.name.empty()) err(s.loc, "no loop or switch named '" + s.name + "' around this " + word);
    else if (inDefer_) err(s.loc, word + " cannot leave a defer");
}

// `T &r = place`: r is that variable, field or element. In the C it is a pointer.
void Sema::reference(Stmt& s) {
    const Type vt = expr(*s.e);
    const Expr& v = *s.e;
    const bool place = (v.k == EK::Ident && v.var) || v.k == EK::Index || v.k == EK::Member || v.k == EK::Compound ||
                       (v.k == EK::Unary && v.text == "*");
    if (!place) err(v.loc, "a reference needs a variable, field or element");
    if (vt.k == TK::Owned) err(v.loc, "a reference to an owned<T> itself is not supported: refer to its value (= *p)");
    else if (s.type.k == TK::Unknown) {
        if (!vt.known()) inferFail(s.loc, s.name);
        s.type = vt;
    } else if (!sameElem(s.type, vt)) {
        err(v.loc, "'" + s.name + "' cannot refer to a '" + shown(vt) + "': it is a '" + shown(s.type) + "'");
    }
    if (!s.isConst) checkConst(v);
    s.e->addr = true;
}

// `for (x : xs) body` becomes a plain loop over {pointer, length}, taken once. No bounds check: the index
// cannot leave the range.

void Sema::rangeFor(Stmt& s, Func* fn) {
    if (s.step) return intRange(s, fn);
    const size_t errors = diags_.size();
    Type rt = expr(*s.e);
    const bool seq = rt.k == TK::Slice || rt.k == TK::Array;
    if (P_.cpp && !seq) {  // a container: C++'s own range-for
        push();
        Stmt& var = *s.init;
        if (!var.type.known()) var.type = {TK::Unknown, var.isConst ? "const auto" : "auto"};
        var.var = declare(var.name, var.type, var.loc, false);
        loops_.push_back(&s);
        stmt(*s.body, fn);
        loops_.pop_back();
        pop();
        return;
    }
    if (!seq || rt.elem->k == TK::Array) {
        if (diags_.size() == errors)
            err(s.e->loc, "for (x : xs) needs a slice or an array (a pointer has no length: use p[0:n])");
        return;
    }
    const Type elem = *rt.elem;
    const Loc l = s.loc;
    const std::string n = std::to_string(rangeCount_++), seqName = "hn_s" + n, idxName = "hn_i" + n;
    auto node = [&](SK k) {
        auto x = std::make_unique<Stmt>();
        x->k = k;
        x->loc = l;
        return x;
    };
    auto mk = [&](EK k, const std::string& text) {
        auto x = std::make_unique<Expr>();
        x->k = k;
        x->loc = l;
        x->text = text;
        return x;
    };
    auto field = [&](const char* name) {
        auto m = mk(EK::Member, ".");
        m->member = name;
        m->kids.push_back(makeIdent(seqName, l));
        return m;
    };

    auto whole = node(SK::Decl);
    whole->name = seqName;
    whole->type = sliceOf(elem);
    whole->e = std::move(s.e);

    auto var = std::move(s.init);
    if (!var->type.known()) var->type = elem;
    else if (s.byRef ? !sameElem(var->type, elem) : !compatible(var->type, elem))
        err(var->loc, "the elements are '" + shown(elem) + "', not '" + shown(var->type) + "'");
    var->byRef = s.byRef;
    auto at = mk(EK::Index, "[]");
    at->kids.push_back(field("ptr"));
    at->kids.push_back(makeIdent(idxName, l));
    var->e = std::move(at);

    auto idx = node(SK::Decl);
    idx->name = idxName;
    idx->type = {TK::ULLong, "size_t"};
    idx->e = mk(EK::Int, "0");
    auto loop = node(SK::For);
    loop->label.swap(s.label);
    loop->init = std::move(idx);
    loop->e = mk(EK::Binary, "<");
    loop->e->kids.push_back(makeIdent(idxName, l));
    loop->e->kids.push_back(field("len"));
    loop->step = mk(EK::Postfix, "++");
    loop->step->kids.push_back(makeIdent(idxName, l));
    loop->body = node(SK::Block);
    loop->body->stmts.push_back(std::move(var));
    loop->body->stmts.push_back(std::move(s.body));

    s.k = SK::Block;
    s.stmts.push_back(std::move(whole));
    s.stmts.push_back(std::move(loop));
    stmt(s, fn);
}

void Sema::fields(const Stmt& s, std::set<std::string>& seen, Func* fn) {
    for (auto& f : s.stmts) {
        if (f->k == SK::Directive) {  // members of the other #if branch may repeat names
            seen.clear();
            continue;
        }
        if (f->k == SK::StaticAssert) {
            expr(*f->e);
            continue;
        }
        if (f->anon) {
            fields(*f->anon, seen, fn);
            continue;
        }
        visitType(f->type);
        if (f->bits) expr(*f->bits);
        if (!f->name.empty() && !seen.insert(f->name).second) err(f->loc, "duplicate member '" + f->name + "'");
        if (f->type.k == TK::Void) err(f->loc, "member '" + f->name + "' has type void");
        if (f->type.k == TK::Owned) {
            if (fn || s.isUnion || s.name.empty()) err(f->loc, "an owned<T> field goes in a named struct at file level");
            else P_.owningStructs[s.name].push_back(f->name);
            P_.usesOwned = true;
        }
        const Type* elem = &f->type;
        while (elem->k == TK::Array && elem->elem) elem = elem->elem.get();
        if (P_.owning(*elem)) err(f->loc, "a struct with owned<T> fields inside another value is not supported yet");
    }
}

}  // namespace hn
