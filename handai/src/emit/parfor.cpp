// parfor: the body becomes its own function, run in chunks by the pool in lib/core/par.h.
// Outer values are copied into a struct once so they stay in registers (arrays go by address).
// Sema already forbids writes to shared stuff, so a copy is as good as sharing.
#include "../parser/walk.hpp"
#include "emitter.hpp"

namespace hn {

void Emitter::parFor(const Stmt& s) {
    const bool declared = s.init->k == SK::Decl;
    const VarInfo* iv = declared ? s.init->var : s.init->e->kids[0]->var;
    const Expr& first = declared ? *s.init->e : *s.init->e->kids[1];
    const Expr& bound = *s.e->kids[1];
    const int id = pars_++;
    const std::string n = std::to_string(id), ctx = "hn_pctx_" + n, body = "hn_pbody_" + n;

    // what the body names from outside
    std::set<const VarInfo*> own{iv}, seen;
    std::vector<const VarInfo*> caps;
    Walk d;
    d.onStmt = [&](const Stmt& c) { if (c.k == SK::Decl && c.var) own.insert(c.var); };
    d.onExpr = [&](const Expr& e, const Expr*) {
        if (e.k == EK::Assign && e.declares && e.kids[0]->var) own.insert(e.kids[0]->var);
    };
    d.stmt(*s.body);
    Walk c;
    c.onExpr = [&](const Expr& e, const Expr*) {
        if (e.k == EK::Ident && e.var && !e.var->isGlobal && !own.contains(e.var) && seen.insert(e.var).second)
            caps.push_back(e.var);
    };
    c.stmt(*s.body);

    // Rough cost per iteration, so tiny loops skip the pool: op = 1, call = 20, inner loop x64.
    long long work = 0;
    int loops = 0;
    Walk cost;
    cost.onStmt = [&](const Stmt& x) { loops += x.k == SK::For || x.k == SK::While || x.k == SK::DoWhile; };
    cost.onExpr = [&](const Expr& e, const Expr*) {
        if (e.k == EK::Call) work += 20;
        else if (e.k != EK::Ident && e.k != EK::Int && e.k != EK::Float && e.k != EK::Char && e.k != EK::Str) work++;
    };
    cost.stmt(*s.body);
    if (work < 1) work = 1;
    for (int i = 0; i < loops && i < 3; i++) work *= 64;

    auto field = [&](const VarInfo& v) {
        if (v.type.k == TK::Array && v.type.elem) return declarator(*v.type.elem, "(*" + v.name + ")");
        if (v.byRef()) return declarator(v.type, "*" + v.name);
        return declarator(v.type, v.name);
    };

    // struct + function, emitted before function bodies
    std::ostringstream saved;
    o_.swap(saved);
    const int ind = ind_;
    ind_ = 0;
    o_ << "struct " << ctx << " {\n";
    for (const VarInfo* v : caps) o_ << "    " << field(*v) << ";\n";
    o_ << "    long long hn_start;\n};\n";
    o_ << "static void " << body << "(void* hn_c, size_t hn_lo, size_t hn_hi) {\n";
    o_ << "    struct " << ctx << "* hn_x = (struct " << ctx << "*)hn_c;\n";
    for (const VarInfo* v : caps) o_ << "    " << field(*v) << " = hn_x->" << v->name << ";\n";
    o_ << "    for (size_t hn_k = hn_lo; hn_k < hn_hi; hn_k++) {\n";
    o_ << "        " << declarator(iv->type, iv->name) << " = (" << declarator(iv->type, "") << ")(hn_x->hn_start + (long long)hn_k);\n";
    ind_ = 2;
    loops_.push_back({&s, defers_.size()});
    pad();
    block(*s.body);
    o_ << "\n";
    loops_.pop_back();
    o_ << "    }\n}\n\n";
    parCode_ += o_.str();
    o_.swap(saved);
    ind_ = ind;

    // the call
    pad();
    o_ << "{\n";
    ind_++;
    pad();
    o_ << "long long hn_s = (long long)(" << expr(first, true) << "), hn_e = (long long)(" << expr(bound, true) << ");\n";
    pad();
    o_ << "struct " << ctx << " hn_c = { ";
    for (const VarInfo* v : caps) o_ << v->name << ", ";
    o_ << "hn_s };\n";
    pad();
    o_ << "hn_par_for(" << body << ", &hn_c, hn_e > hn_s ? (size_t)(hn_e - hn_s) : 0, " << work << ");\n";
    ind_--;
    pad();
    o_ << "}\n";
}

}  // namespace hn
