// `for (i : a..b)`: a counting loop over integers.
#include "sema_impl.hpp"

namespace hn {

// `for (i : a..b)` -> `{ T hn_eN = b; for (T i = a; i < hn_eN; i++) ... }`, end read once.
// `a..=b` uses `<=` (so up to the type's max loops forever, same as C). T defaults to the type of `a + b`.

void Sema::intRange(Stmt& s, Func* fn) {
    const Loc l = s.loc;
    const Type from = expr(*s.e), to = expr(*s.step);
    auto integer = [](const Type& t) { return t.k >= TK::Bool && t.k <= TK::ULLong; };
    if (!integer(from) || !integer(to)) {
        err(s.e->loc, "for (i : a..b) counts integers: '" + shown(integer(from) ? to : from) + "' is not one");
        return;
    }
    auto var = std::move(s.init);
    if (!var->type.known()) var->type = arith(from, to);
    else if (!integer(var->type)) err(var->loc, "for (i : a..b) counts integers: '" + var->name + "' is a '" + shown(var->type) + "'");
    const std::string endName = "hn_e" + std::to_string(rangeCount_++);

    auto end = std::make_unique<Stmt>();
    end->k = SK::Decl;
    end->loc = l;
    end->name = endName;
    end->type = var->type;
    end->isConst = true;
    end->e = std::move(s.step);

    auto cmp = std::make_unique<Expr>();
    cmp->k = EK::Binary;
    cmp->loc = l;
    cmp->text = s.upTo ? "<=" : "<";
    cmp->kids.push_back(makeIdent(var->name, l));
    cmp->kids.push_back(makeIdent(endName, l));
    auto inc = std::make_unique<Expr>();
    inc->k = EK::Postfix;
    inc->loc = l;
    inc->text = "++";
    inc->kids.push_back(makeIdent(var->name, l));

    auto loop = std::make_unique<Stmt>();
    loop->k = SK::For;
    loop->loc = l;
    loop->label.swap(s.label);
    var->e = std::move(s.e);
    var->byRef = false;
    loop->init = std::move(var);
    loop->e = std::move(cmp);
    loop->step = std::move(inc);
    loop->body = std::move(s.body);

    s.k = SK::Block;
    s.stmts.push_back(std::move(end));
    s.stmts.push_back(std::move(loop));
    stmt(s, fn);
}

}  // namespace hn
