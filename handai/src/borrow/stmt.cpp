// Statements and control flow.
#include "borrow_impl.hpp"

#include <algorithm>
#include <cstdint>

namespace hn {

void Borrow::stmt(Stmt& s) {
    if (!s_.live && s.k != SK::Label && s.k != SK::Block && s.k != SK::Group && s.k != SK::Case && s.k != SK::Default)
        return;
    switch (s.k) {
        case SK::Block:
            scopes_.push_back({});
            scopes_.back().stmts = &s.stmts;
            for (size_t i = 0; i < s.stmts.size(); i++) step(*s.stmts[i], i);
            endScope(s);
            break;
        case SK::Group:
            for (auto& c : s.stmts) stmt(*c);
            break;
        case SK::Decl: decl(s); break;
        case SK::Expr:
            full([&] {
                eval(*s.e);
                threadOwner(nullptr);  // `std::thread(..).detach()`: nobody joins it
                if (isAlloc(*s.e) && heapWarnings_)
                    warn(s.e->loc, "the allocated memory is thrown away: keep the pointer and free() it");
            });
            break;
        case SK::Return: ret(s); break;
        case SK::Break:
        case SK::Continue: {
            size_t j = jumps_.size();
            bool viaMacro = false;  // what a plain break does in a macro block depends on the macro: assume an outer loop
            while (j > 0 && (jumps_[j - 1].isMacro ||
                             (s.name.empty() ? s.k == SK::Continue && jumps_[j - 1].isSwitch : jumps_[j - 1].label != s.name))) {
                viaMacro |= jumps_[j - 1].isMacro && s.name.empty();
                j--;
            }
            if (viaMacro && cleanups_) {
                err(s.loc, std::string("a plain '") + (s.k == SK::Break ? "break" : "continue") +
                               "' in a macro block: not supported in a function with owned<T> or defer");
                s_.live = false;
                break;
            }
            if (!j) break;
            const size_t depth = jumps_[j - 1].depth;
            jumpOut(s, depth);
            Flow f = s_;
            leave(f, varsFrom(depth));
            (s.k == SK::Break ? jumps_[j - 1].breaks : jumps_[j - 1].continues).push_back(std::move(f));
            s_.live = false;
            break;
        }
        case SK::If: branch(s); break;
        case SK::While:
        case SK::DoWhile:
        case SK::For: loop(s); break;
        case SK::RangeFor: loop(s); break;  // C++ containers; ours are rewritten by sema
        case SK::Switch: switchStmt(s); break;
        case SK::Label: label(s.name); break;
        case SK::Goto:
            if (!s.e && s_.live) {
                if (cleanups_) gotoOut(s);
                auto at = gotos_.find(s.name);
                if (at == gotos_.end()) gotos_.emplace(s.name, s_);
                else at->second = join(at->second, s_);
            }
            s_.live = false;
            break;
        case SK::Directive:  // inline asm, or C copied as written, may write any variable it names
            if (s.name.contains("asm") || (s.asWritten && !P_.cpp))
                for (auto& [p, h] : s_.p)
                    if (s.name.contains(p.first->name)) h.given = Given::Yes, h.null = false;
            break;
        case SK::MacroBlock: loop(s); break;  // its body may run any number of times
        case SK::Defer: scopes_.back().defers.push_back(&s); break;
        default: break;  // types, directives, case labels nested deeper than their switch
    }
}

// What arrives by `goto` joins what falls through. Variables of blocks that were jumped out of are gone.
void Borrow::label(const std::string& name) {
    auto at = gotos_.find(name);
    if (at == gotos_.end()) {
        s_.live = true;
        return;
    }
    s_ = join(s_, at->second);
    std::set<const VarInfo*> here;
    for (const Scope& sc : scopes_) here.insert(sc.vars.begin(), sc.vars.end());
    for (auto it = s_.p.begin(); it != s_.p.end();)
        it = here.contains(it->first.first) || isStaticVar(it->first.first) ? std::next(it) : s_.p.erase(it);
}

void Borrow::decl(Stmt& s) {
    if (!s.var) return;
    indexChanged(s.var);
    setInt(s.var, s.e.get());
    VState st;
    if (s.var->ref) {  // a range-for reference points where the element lives
        full([&] { st.borrows = place(*s.e); });
        noteAliases(s.var, st.borrows);
        declare(s.var, std::move(st));
        return;
    }
    Held h;
    bool holds = false;
    if (s.e) {
        full([&] {
            if (P_.owns(s.type)) {
                st.borrows = moveFrom(*s.e, s.var);
                return;
            }
            const Origins r = eval(*s.e);
            if (carries(s.type)) st.borrows = r;
            if (isStaticVar(s.var) || s.e->k == EK::InitList) escapeHeap(*s.e);
            else holds = true;
        });
        noteAliases(s.var, st.borrows);
        if (closure(*s.e)) closures_.insert(s.var);
        if (s.type.c.contains("thread") && s.e->k == EK::Raw)  // `std::thread t([&] {..})`
            for (auto& k : s.e->kids)
                if (isLambda(*k)) threadLambda(*k);
        threadOwner(s.var);
        if (isStaticVar(s.var)) escape(st.borrows, {}, s.e->loc, s.type);
        if (holds) h = valueOf(*s.e);
        long long v = 0;
        if (s.isConst && s.type.integral() && constant(*s.e, v)) constVars_[s.var] = v;
        if (s.type.k == TK::Array && !s.type.len) {  // `int a[] = {1, 2, 3}`
            long long n = 0;
            bool plain = s.e->k == EK::InitList;
            for (auto& k : s.e->kids) {
                plain &= k->k != EK::Designated && k->k != EK::Directive;
                n++;
            }
            if (plain) lengths_[s.var] = n;
        }
    }
    declare(s.var, std::move(st));
    const Type& t = s.type;
    if (holds) assignPlace({s.var, ""}, false, s.e.get(), h, s.loc);
    else if (!s.e && !isStaticVar(s.var) && (t.num() || t.ptrlike() || t.k == TK::FuncPtr))
        s_.p[{s.var, ""}].given = Given::No;  // C gives it no value
    else s_.p.erase({s.var, ""});
}

void Borrow::ret(Stmt& s) {
    if (s.e) {
        full([&] {
            if (P_.owns(fn_->ret)) {
                moveFrom(*s.e, nullptr);
                return;
            }
            const Origins r = eval(*s.e);
            // returning a new allocation: caller releases it
            const Held v = valueOf(*s.e);
            if (!v.maybeNew.empty()) summary().fresh = v.maybeNew;
            for (size_t i = 0; i < fn_->params.size(); i++)
                for (const char* key : {"", "#"}) {
                    auto id = ids_.find({fn_->params[i].var, key});
                    if (id != ids_.end() && v.objs.contains(id->second)) summary().same[i] = 1;
                }
            for (int id : v.objs) {
                const Obj& o = s_.o[id];
                if (!o.escaped && !o.absent && o.life == Life::Live && !info_[(size_t)id].symbolic)
                    summary().fresh = info_[(size_t)id].deleter;
            }
            escapeHeap(*s.e);
            if (carries(fn_->ret) || holdsSlice(fn_->ret)) returned(r, s.e->loc, closure(*s.e));
        });
    }
    jumpOut(s, 0);
    atExit(s.loc);
    s_.live = false;
}

// A struct with a slice inside: returning it hands the slice out.
bool Borrow::holdsSlice(const Type& t, int depth) const {
    if (t.k == TK::Slice) return true;
    if (t.k != TK::Other || depth > 4) return false;
    std::string name = t.c.substr(t.c.rfind(' ') == std::string::npos ? 0 : t.c.rfind(' ') + 1);
    for (const StmtP& d : P_.types)
        if (d->k == SK::Struct && d->name == name)
            for (const StmtP& m : d->stmts)
                if (m->k == SK::Decl && holdsSlice(m->type, depth + 1)) return true;
    return false;
}

void Borrow::returned(const Origins& r, Loc l, bool lambda) {
    for (const Origin& o : r) {
        if (o.ext) {
            if (o.root->param >= 0) summary().ret[(size_t)o.root->param] = 1;
        } else if (!isStaticVar(o.root)) {
            const bool ours = owner(o.root) || arena(o.root) || holdsSlice(fn_->ret);
            const std::string what = lambda ? "lambda keeps a reference into "
                                            : std::string(fn_->ret.k == TK::Slice ? "slice" : "pointer") + " points into ";
            diag(ours, l, "the returned " + what + q(o.root) + (owner(o.root) ? ", which is freed" : ", which is gone") +
                              " when '" + fn_->name + "' returns");
        }
    }
}

void Borrow::branch(Stmt& s) {
    full([&] { eval(*s.e); });
    std::string key;
    bool pos = true;
    if (!condKey(*s.e, key, pos)) {  // not a test of a value: flags set in it can still tell its sides apart
        key = "\2" + std::to_string(reinterpret_cast<std::uintptr_t>(&s)) + "\2";
        unlink(key);  // the last time it ran
    }
    const Flow before = s_;
    branch_++;
    assume(*s.e, true);
    refine(*s.e, true);
    stmt(*s.body);
    Flow a = std::move(s_);
    s_ = before;
    assume(*s.e, false);
    refine(*s.e, false);
    if (s.els) stmt(*s.els);
    Flow b = std::move(s_);
    branch_--;
    // Moved on one side only: free it at the end of the other, so no flag is needed at run time.
    if (a.live && b.live) {
        for (auto& [v, st] : before.v) {
            if (!owner(v) || st.moved || st.dropped) continue;
            const bool ma = a.v[v].moved, mb = b.v[v].moved;
            if (ma == mb) continue;
            if (report_) addUnique(ma ? s.dropElse : s.dropThen, v);
            VState& live = ma ? b.v[v] : a.v[v];
            live.moved = true;
            live.movedAt = ma ? a.v[v].movedAt : b.v[v].movedAt;
        }
    }
    s_ = join(a, b);
    if (a.live && b.live) link(s_, a, b, key, pos);
}

bool Borrow::alwaysTrue(const Expr* c) {
    return !c || (c->k == EK::Int && c->text != "0") || (c->k == EK::Ident && c->text == "true");
}

void Borrow::loop(Stmt& s) {
    const bool isFor = s.k == SK::For, isDo = s.k == SK::DoWhile;
    scopes_.push_back({});  // the for-init variables
    const size_t outer = scopes_.size() - 1;
    if (isFor && s.init) stmt(*s.init);
    const Flow entry = s_;
    const VarInfo* counter = nullptr;
    Range range{0, 0, 0};
    const bool ranged = loopRange(s, counter, range);

    // One pass: from the loop head to the back edge. Returns the state when the loop ends normally.
    auto pass = [&](Flow& back, Jump& out) {
        Flow done;
        done.live = false;
        jumps_.push_back({scopes_.size(), false, {}, {}, s.label, s.k == SK::MacroBlock});
        if (!isDo) {
            if (s.e && s.k != SK::MacroBlock) full([&] { eval(*s.e); });
            if (s.k == SK::MacroBlock || !alwaysTrue(s.e.get())) {
                done = s_;
                if (s.k != SK::RangeFor && s.k != SK::MacroBlock) {  // there `e` is what is walked, not a condition
                    std::swap(s_, done);
                    assume(*s.e, false);
                    std::swap(s_, done);
                    assume(*s.e, true);
                }
            }
        }
        if (ranged) ranges_[counter] = range;
        stmt(*s.body);
        if (ranged) ranges_.erase(counter);
        for (auto& c : jumps_.back().continues) s_ = join(s_, c);
        if (s_.live) {
            if (isFor && s.step) full([&] { eval(*s.step); });
            if (isDo) {
                full([&] { eval(*s.e); });
                if (!alwaysTrue(s.e.get())) done = s_;
            }
        }
        back = s_;
        if (isDo && s.e->k == EK::Int && s.e->text == "0") back.live = false;  // `do { } while (0)` runs once
        out = std::move(jumps_.back());
        jumps_.pop_back();
        return done;
    };

    // First without reporting, to learn what comes around the back edge.
    const bool report = report_;
    report_ = false;
    Flow back;
    Jump out;
    pass(back, out);
    report_ = report;
    s_ = entry;
    if (back.live) {
        for (auto& [v, st] : s_.v) {
            auto it = back.v.find(v);
            if (it == back.v.end()) continue;
            unite(st.borrows, it->second.borrows);
            if (st.poison.empty()) { st.poison = it->second.poison; st.poisonIsError = it->second.poisonIsError; }
        }
        joinMemory(s_, back);
    }
    const Flow head = back;
    Flow done = pass(back, out);
    // assigned on every iteration => assigned after the loop (assume it ran)
    keepGiven(done, head);

    auto movedMismatch = [&](const Flow& other, const std::string& what) {
        if (!other.live) return;
        for (auto& [v, st] : entry.v) {
            if (!owner(v) || st.dropped) continue;
            auto it = other.v.find(v);
            if (it == other.v.end() || it->second.moved == st.moved) continue;
            err(it->second.moved ? it->second.movedAt : s.loc, q(v) + what);
        }
    };
    movedMismatch(back, " is moved inside a loop, so the next turn would use it again: give it a new value before the loop repeats");
    for (auto& b : out.breaks) {
        if (done.live) {
            for (auto& [v, st] : done.v) {
                auto it = b.v.find(v);
                if (owner(v) && it != b.v.end() && it->second.moved != st.moved)
                    err(it->second.moved ? it->second.movedAt : s.loc,
                        q(v) + " is moved on one way out of this loop but not on the other");
            }
        }
        done = join(done, b);
        keepGiven(done, b);
    }
    s_ = std::move(done);

    // owners declared in the for-init end with the loop
    if (s_.live) {
        for (size_t k = scopes_[outer].vars.size(); k-- > 0;) {
            const VarInfo* v = scopes_[outer].vars[k];
            if (ownsLive(v)) {
                if (report_) addUnique(s.dropAfter, v);
                s_.v[v].dropped = true;
            }
        }
        leaks(scopes_[outer].vars, {});
        dangleGone(scopes_[outer].vars);
    }
    leave(s_, scopes_[outer].vars);
    scopes_.pop_back();
}

void Borrow::switchStmt(Stmt& s) {
    full([&] { eval(*s.e); });
    const Flow entry = s_;
    scopes_.push_back({});
    jumps_.push_back({scopes_.size() - 1, true, {}, {}, s.label});
    bool hasDefault = false;
    s_.live = false;
    branch_++;
    for (auto& c : s.body->stmts) {
        if (c->k == SK::Case || c->k == SK::Default) {
            hasDefault |= c->k == SK::Default;
            s_ = join(s_, entry);
            continue;
        }
        stmt(*c);
        for (const VarInfo* v : scopes_.back().vars)
            if (owner(v)) err(v->loc, "declare " + q(v) + " inside braces: a 'case' cannot jump over an owned<T>");
    }
    branch_--;
    Flow end = std::move(s_);
    leave(end, scopes_.back().vars);
    Jump out = std::move(jumps_.back());
    jumps_.pop_back();
    scopes_.pop_back();

    std::vector<Flow> exits = std::move(out.breaks);
    if (end.live) exits.push_back(std::move(end));
    if (!hasDefault) exits.push_back(entry);
    Flow r;
    r.live = false;
    for (auto& e : exits) {
        if (r.live)
            for (auto& [v, st] : r.v) {
                auto it = e.v.find(v);
                if (owner(v) && it != e.v.end() && it->second.moved != st.moved)
                    err(it->second.moved ? it->second.movedAt : s.loc, q(v) + " is moved in some cases of this switch but not in all");
            }
        r = join(r, e);
    }
    s_ = std::move(r);
}

}  // namespace hn
