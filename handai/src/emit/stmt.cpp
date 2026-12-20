// Statements, with the frees the borrow stage placed.
#include "emitter.hpp"

namespace hn {

void Emitter::block(const Stmt& b, const std::vector<VarInfo*>* extra, const std::string& tail) {
    o_ << "{\n";
    ind_++;
    if (atStart_) {
        atStart_ = false;
        for (const Builtin& b : P_.builtins)
            if (!b.start.empty() && P_.usedBuiltins.count(&b)) {
                pad();
                o_ << b.start << "();\n";
            }
    }
    if (owns_) {
        for (const VarInfo* v : *owns_) guardOwner(*v);
        owns_ = nullptr;
    }
    if (start_) {
        const auto* v = start_;
        start_ = nullptr;
        drops(*v);
    }
    const size_t defers = defers_.size();
    for (auto& s : b.stmts) stmt(*s);
    const SK last = b.stmts.empty() ? SK::Block : b.stmts.back()->k;
    if (last != SK::Return && last != SK::Break && last != SK::Continue) deferred(defers);
    defers_.resize(defers);
    if (!P_.cpp) drops(b.dropEnd);  // C++: the guards
    if (extra) drops(*extra);
    if (!tail.empty()) {
        pad();
        o_ << tail << "\n";
    }
    ind_--;
    pad();
    o_ << "}";
}

// `defer`: no runtime list, the statements are written again at each way out.
void Emitter::deferred(size_t from) {
    for (size_t i = defers_.size(); i-- > from;) {
        const Stmt* d = defers_[i];  // not a reference: writing it may defer more
        stmt(*d->body);
    }
}

void Emitter::jumpDefers(const Stmt& jump) {
    for (size_t i = loops_.size(); i-- > 0;) {
        const Stmt& l = *loops_[i].s;
        if (jump.name.empty() ? jump.k == SK::Continue && l.k == SK::Switch : l.label != jump.name) continue;
        deferred(loops_[i].defers);
        return;
    }
}

// The body of a loop, with the target of `continue label` at its end.
void Emitter::loopBody(const Stmt& loop) {
    loops_.push_back({&loop, defers_.size()});
    if (P_.cpp && loop.cntUsed) {  // C++ rejects jumping past a decl: put the target outside the block
        o_ << "{\n";
        ind_++;
        pad();
        block(*loop.body);
        o_ << "\n";
        pad();
        o_ << "hn_cnt_" << loop.label << ":;\n";
        ind_--;
        pad();
        o_ << "}";
    } else {
        block(*loop.body, nullptr, loop.cntUsed ? "hn_cnt_" + loop.label + ":;" : "");
    }
    loops_.pop_back();
}

void Emitter::breakLabel(const Stmt& loop) {
    if (!loop.brkUsed) return;
    pad();
    o_ << "hn_brk_" << loop.label << ":;\n";
}

// Statement-level expression: `x = 5` that declares becomes `int x = 5`.

std::string Emitter::exprStmt(const Expr& e) {
    if (e.k == EK::Assign && e.declares)
        return declarator(e.kids[0]->type, e.kids[0]->text) + " = " + expr(*e.kids[1], true);
    return expr(e, true);
}

void Emitter::stmt(const Stmt& s) {
    o_ << s.guard;
    if (!s.lead.empty() && fn_ && s.k != SK::Group && s.k != SK::Directive) {
        pad();
        o_ << s.lead << "\n";
    }
    item(s);
    o_ << s.endif;
}

void Emitter::item(const Stmt& s) {
    if (fn_ && s.k != SK::Group && s.k != SK::Directive) line(s.loc);
    if (s.k == SK::Return && !P_.cpp && (!s.dropBefore.empty() || !defers_.empty()) && s.e) {  // the value is computed first
        pad();
        o_ << "{\n";
        ind_++;
        pad();
        const bool isVoid = fn_->ret.k == TK::Void;
        o_ << (isVoid ? expr(*s.e, true) : declarator(fn_->ret, "hn_r") + " = " + expr(*s.e, true)) << ";\n";
        deferred(0);
        drops(s.dropBefore);
        pad();
        o_ << (isVoid ? "return;\n" : "return hn_r;\n");
        ind_--;
        pad();
        o_ << "}\n";
        return;
    }
    if (s.k == SK::Return) deferred(0);
    if (s.k == SK::Break || s.k == SK::Continue) jumpDefers(s);
    if (s.k == SK::Goto && !P_.cpp) deferred(defers_.size() - s.defersOut);  // C++: the guards
    if (!P_.cpp) drops(s.dropBefore);
    const VarInfo* loopOwner = P_.cpp && s.k == SK::For && s.init ? declaredOwner(*s.init) : nullptr;
    if (s.k == SK::For && s.init && (!s.dropAfter.empty() || loopOwner)) {  // a for-init owner is freed inside its own scope
        pad();
        o_ << "{\n";
        ind_++;
        pad();
        o_ << (s.init->k == SK::Decl ? decl(*s.init) : exprStmt(*s.init->e)) << ";\n";
        if (loopOwner) guardOwner(*loopOwner);
        hoisted_ = true;
        statement(s);
        drops(s.dropAfter);
        ind_--;
        pad();
        o_ << "}\n";
        return;
    }
    statement(s);
    drops(s.dropAfter);
}

// a goto or a labeled break/continue (written as goto) in s
bool hasJump(const Stmt& s) {
    if (s.k == SK::Goto || ((s.k == SK::Break || s.k == SK::Continue) && !s.name.empty())) return true;
    for (auto& c : s.stmts) if (hasJump(*c)) return true;
    for (const Stmt* c : {s.init.get(), s.body.get(), s.els.get()}) if (c && hasJump(*c)) return true;
    return false;  // shortcut: a goto inside a `({ })` is not seen, add Expr bodies if one shows up
}

// `T x = v` that means the same as `T x; x = v`: a plain local scalar or pointer
static bool splittable(const Stmt& d) {
    if (!d.e || d.e->k == EK::InitList || d.e->k == EK::Raw || d.byRef || d.isConst || d.isConstexpr || d.isStatic || d.isExtern) return false;
    if (d.type.k == TK::Unknown || d.type.k == TK::Array || d.type.k == TK::Other || d.type.k == TK::Owned || d.type.k == TK::Slice || d.type.of) return false;
    return d.type.quals.find("const") == std::string::npos && d.type.c.compare(0, 6, "const ") != 0;
}

void Emitter::statement(const Stmt& s) {
    switch (s.k) {
        case SK::Block: pad(); block(s); o_ << "\n"; break;
        case SK::Group: for (auto& c : s.stmts) stmt(*c); break;
        case SK::Decl:
            pad();
            if (jumps_ && splittable(s)) {
                const std::string n = s.name == "this" ? "hn_this" : s.name;
                o_ << declarator(s.type, n) << s.attrs << "; " << n << " = " << converted(s.type, *s.e) << ";\n";
                break;
            }
            o_ << decl(s) << ";\n";
            if (P_.cpp && declaredOwner(s)) guardOwner(*declaredOwner(s));
            break;
        case SK::Expr:
            pad();
            if (s.e->k == EK::Assign && s.e->dropOld) {  // new value first, then free the old one
                const Expr& lhs = *s.e->kids[0];
                o_ << "{ " << declarator(lhs.type, "hn_n") << " = " << expr(*s.e->kids[1], true) << "; "
                   << (lhs.var ? release(*lhs.var, expr(lhs, true)) : (P_.cpp ? "hn_delete(" : "free(") + expr(lhs, true) + ")") << "; " << expr(lhs, true) << " = hn_n; }\n";
                break;
            }
            o_ << exprStmt(*s.e) << ";\n";
            if (P_.cpp && declaredOwner(s)) guardOwner(*declaredOwner(s));
            break;
        case SK::Return:
            pad();
            o_ << "return" << (s.e ? " " + (fn_ ? converted(fn_->ret, *s.e) : expr(*s.e, true)) : "") << ";\n";
            break;
        case SK::Break: pad(); o_ << (s.name.empty() ? "break" : "goto hn_brk_" + s.name) << ";\n"; break;
        case SK::Continue: pad(); o_ << (s.name.empty() ? "continue" : "goto hn_cnt_" + s.name) << ";\n"; break;
        case SK::Defer:
            if (!P_.cpp) {
                defers_.push_back(&s);
                break;
            }
            pad();
            o_ << "hn_scope hn_guard_" << guards_++ << "{[&] {\n";
            ind_++;
            stmt(*s.body);
            ind_--;
            pad();
            o_ << "}};\n";
            break;
        case SK::Goto: pad(); o_ << "goto " << (s.e ? "*(" + expr(*s.e, true) + ")" : s.name) << ";\n"; break;
        case SK::MacroBlock:
            pad();
            o_ << s.name << " ";
            block(*s.body);
            o_ << "\n";
            break;
        case SK::RangeFor:  // only a C++ container reaches here: ours are rewritten by sema
            pad();
            o_ << "for (" << declarator(s.init->type, (s.byRef && s.init->type.c.back() != '&' ? "&" : "") + s.init->name)
               << " : " << expr(*s.e, true) << ") ";
            loopBody(s);
            o_ << "\n";
            breakLabel(s);
            break;
        case SK::Label: pad(); o_ << s.name << ":;\n"; break;
        case SK::Directive: {
            // `#include <stdio.h>` in a function: C refuses a header there (it defines functions); it only declares, so to the top
            std::istringstream lines(s.name);  // several directives in a row come as one statement
            for (std::string l; std::getline(lines, l);) {
                const std::string w = squeeze(l);
                if (fn_ && (w.rfind("#include <", 0) == 0 || w.rfind("#include<", 0) == 0)) bodyIncludes_.insert(l);
                else o_ << l << "\n";
            }
            break;
        }
        case SK::StaticAssert:
            pad();
            o_ << "_Static_assert(" << expr(*s.e, true) << ", " << (s.name.empty() ? "\"\"" : s.name) << ");\n";
            break;
        case SK::If: pad(); ifChain(s); o_ << "\n"; break;
        case SK::While:
            pad();
            o_ << "while (" << expr(*s.e, true) << ") ";
            loopBody(s);
            o_ << "\n";
            breakLabel(s);
            break;
        case SK::DoWhile:
            pad();
            o_ << "do ";
            loopBody(s);
            o_ << " while (" << expr(*s.e, true) << ");\n";
            breakLabel(s);
            break;
        case SK::For: {
            if (s.parallel) { parFor(s); break; }
            pad();
            o_ << "for (";
            if (s.init && !hoisted_) o_ << (s.init->k == SK::Decl ? decl(*s.init) : exprStmt(*s.init->e));
            hoisted_ = false;
            o_ << "; " << (s.e ? expr(*s.e, true) : "") << "; " << (s.step ? expr(*s.step, true) : "") << ") ";
            loopBody(s);
            o_ << "\n";
            breakLabel(s);
            break;
        }
        case SK::Switch:
            pad();
            o_ << "switch (" << expr(*s.e, true) << ") {\n";
            loops_.push_back({&s, defers_.size()});
            for (auto& c : s.body->stmts) {
                const bool label = c->k == SK::Case || c->k == SK::Default;
                if (!label) ind_++;
                stmt(*c);
                if (!label) ind_--;
            }
            loops_.pop_back();
            if (!P_.cpp) drops(s.body->dropEnd);
            pad();
            o_ << "}\n";
            breakLabel(s);
            break;
        // a label may sit deeper than the switch's own block (Duff's device); `;` lets a declaration follow
        case SK::Case:
            pad();
            o_ << "case " << expr(*s.e, true) << (s.step ? " ... " + expr(*s.step, true) : "") << ":;\n";
            break;
        case SK::Default: pad(); o_ << "default:;\n"; break;
        case SK::Struct: case SK::Enum:
            if (fn_) localTypes_.insert(s.name);
            typeDef(s);
            break;
        case SK::Typedef: if (fn_) localTypes_.insert(s.name); pad();o_ << "typedef " << declarator(s.type, s.name) << s.attrs << ";\n"; break;
    }
}

void Emitter::ifChain(const Stmt& s) {
    o_ << "if (" << expr(*s.e, true) << ") ";
    block(*s.body, &s.dropThen);
    if (!s.els && s.dropElse.empty()) return;
    o_ << " else ";
    if (s.els && s.els->k == SK::Block) {
        block(*s.els, &s.dropElse);
    } else if (s.els && s.dropElse.empty()) {
        ifChain(*s.els);
    } else {  // values to free when the condition is false
        o_ << "{\n";
        ind_++;
        if (s.els) stmt(*s.els);
        drops(s.dropElse);
        ind_--;
        pad();
        o_ << "}";
    }
}

}  // namespace hn
