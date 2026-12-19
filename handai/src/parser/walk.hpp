#pragma once
// Visits every statement and expression under a statement, parents before children. Used by the checks and the emitter
// that must look inside a loop body (`parfor`).
#include <functional>

#include "ast.hpp"

namespace hn {

struct Walk {
    std::function<void(const Stmt&)> onStmt;
    std::function<void(const Expr&, const Expr* parent)> onExpr;  // parent is null at the top of a statement

    void stmt(const Stmt& s) {
        if (onStmt) onStmt(s);
        for (auto& c : s.stmts) if (c) stmt(*c);
        if (s.e) expr(*s.e, nullptr);
        if (s.step) expr(*s.step, nullptr);
        if (s.init) stmt(*s.init);
        if (s.body) stmt(*s.body);
        if (s.els) stmt(*s.els);
    }
    void expr(const Expr& e, const Expr* parent) {
        if (onExpr) onExpr(e, parent);
        for (auto& k : e.kids) if (k) expr(*k, &e);
        if (e.body) stmt(*e.body);
    }
};

}  // namespace hn
