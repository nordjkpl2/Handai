// `switch` on an enum with data (see Parser::dataEnum). Becomes a plain switch on the tag; each
// `case Card(last4):` starts by copying out the fields it names.
#include "sema_impl.hpp"

namespace hn {

namespace {

ExprP identOf(Loc l, const std::string& n) {
    auto e = std::make_unique<Expr>();
    e->k = EK::Ident;
    e->loc = l;
    e->text = n;
    return e;
}

ExprP memberOf(Loc l, ExprP base, const std::string& m, const std::string& op = ".") {
    auto e = std::make_unique<Expr>();
    e->k = EK::Member;
    e->loc = l;
    e->text = op;
    e->member = m;
    e->kids.push_back(std::move(base));
    return e;
}

// name or member chain: safe to read twice
bool simpleSubject(const Expr& e) {
    if (e.k == EK::Ident) return true;
    return e.k == EK::Member && simpleSubject(*e.kids[0]);
}

ExprP cloneSubject(const Expr& e) {
    if (e.k == EK::Ident) return identOf(e.loc, e.text);
    return memberOf(e.loc, cloneSubject(*e.kids[0]), e.member, e.text);
}

// The enum a variant name belongs to, empty if it is none.
std::string enumOf(const Program& P, const std::string& variant) {
    for (auto& [tag, de] : P.dataEnums)
        for (auto& v : de.variants)
            if (v.name == variant) return tag;
    return "";
}

// `case Card(last4):` / `case Cash:`: the call that names a variant, or null.
const Expr* variantLabel(const Program& P, const Stmt& c) {
    if (c.k != SK::Case || !c.e || c.e->k != EK::Call || c.e->kids[0]->k != EK::Ident) return nullptr;
    return enumOf(P, c.e->kids[0]->text).empty() ? nullptr : c.e.get();
}

}  // namespace

// Returns true when `s` was turned into a block holding the switch (the caller checks it again), false when `s` was
// rewritten in place or is not a switch on an enum with data.
bool Sema::dataSwitch(Stmt& s) {
    if (P_.dataEnums.empty()) return false;
    const Expr* first = nullptr;
    for (auto& c : s.body->stmts)
        if ((first = variantLabel(P_, *c))) break;
    if (!first) return false;
    const std::string tag = enumOf(P_, first->kids[0]->text);
    auto found = P_.dataEnums.find(tag);
    if (found == P_.dataEnums.end()) return false;
    const DataEnum& de = found->second;
    const Type self = classify({"struct", tag}, 0);

    if (!simpleSubject(*s.e)) {  // `switch (parse())`: evaluate it once, into a variable
        auto inner = std::make_unique<Stmt>(std::move(s));
        auto d = std::make_unique<Stmt>();
        d->k = SK::Decl;
        d->loc = inner->loc;
        d->name = "hn_sw" + std::to_string(dataSwitches_++);
        d->type = self;
        d->e = std::move(inner->e);
        inner->e = identOf(inner->loc, d->name);
        s.k = SK::Block;
        s.loc = inner->loc;
        s.stmts.push_back(std::move(d));
        s.stmts.push_back(std::move(inner));
        return true;
    }

    std::vector<StmtP> out;
    Stmt* block = nullptr;  // the case being read: the statements that follow its label go inside
    std::set<std::string> covered;
    bool hasDefault = false;
    for (auto& c : s.body->stmts) {
        if (c->k == SK::Default) {
            hasDefault = true;
            block = nullptr;
            out.push_back(std::move(c));
        } else if (c->k == SK::Case) {
            const Expr* label = variantLabel(P_, *c);
            block = nullptr;
            if (!label || enumOf(P_, label->kids[0]->text) != tag) {
                err(c->loc, "a case of this switch must name a variant of '" + tag + "'");
                out.push_back(std::move(c));
                continue;
            }
            const std::string name = label->kids[0]->text;
            const Variant* v = nullptr;
            for (auto& x : de.variants)
                if (x.name == name) v = &x;
            const size_t given = label->kids.size() - 1;
            if (!covered.insert(name).second) err(c->loc, "duplicate case '" + name + "'");
            if (given != v->fields.size())
                err(c->loc, "'" + name + "' has " + std::to_string(v->fields.size()) + " field(s), the case names " + std::to_string(given));
            auto bind = std::make_unique<Stmt>();
            bind->k = SK::Block;
            bind->loc = c->loc;
            for (size_t i = 0; i < v->fields.size() && i < given; i++) {
                const Expr& arg = *label->kids[i + 1];
                if (arg.k != EK::Ident) { err(arg.loc, "name a variable for this field"); continue; }
                if (arg.text == "_") continue;
                auto d = std::make_unique<Stmt>();
                d->k = SK::Decl;
                d->loc = arg.loc;
                d->name = arg.text;
                d->type = v->fields[i].type;
                d->e = memberOf(arg.loc, memberOf(arg.loc, memberOf(arg.loc, cloneSubject(*s.e), "u"), name), v->fields[i].name);
                bind->stmts.push_back(std::move(d));
            }
            c->e = identOf(c->loc, tag + "_" + name);
            out.push_back(std::move(c));
            if (!bind->stmts.empty()) {
                block = bind.get();
                out.push_back(std::move(bind));
            }
        } else if (block) {
            block->stmts.push_back(std::move(c));
        } else {
            out.push_back(std::move(c));
        }
    }
    s.body->stmts = std::move(out);
    if (!hasDefault)
        for (auto& v : de.variants)
            if (!covered.contains(v.name)) err(s.loc, "this switch does not handle '" + v.name + "' of '" + tag + "'; add it or a default");
    s.e = memberOf(s.e->loc, std::move(s.e), "tag");
    return false;
}

// `p == Cash` / `Card != p`: a test of the tag, `p.tag == Pay_Cash` (one compare, the fields are not read).
void Sema::variantCompare(Expr& e) {
    if (P_.dataEnums.empty()) return;
    for (int side = 0; side < 2; side++) {
        // `Cash` without data was already written as the call `Cash()`
        const Expr* name = e.kids[side].get();
        if (name->k == EK::Call && name->kids.size() == 1) name = name->kids[0].get();
        if (name->k != EK::Ident) continue;
        const std::string tag = enumOf(P_, name->text);
        if (tag.empty()) continue;
        const std::string variant = name->text;
        Expr& other = *e.kids[1 - side];
        const Type t = known(expr(other));
        if (t.c != "struct " + tag) {
            err(e.loc, "'" + variant + "' is a variant of '" + tag + "': compare it with a value of that enum");
            return;
        }
        e.kids[side] = identOf(e.kids[side]->loc, tag + "_" + variant);
        e.kids[1 - side] = memberOf(other.loc, std::move(e.kids[1 - side]), "tag");
        return;
    }
}

}  // namespace hn
