// C++ threads: locals that a thread lambda sees by reference, and who may change them while it runs.
// All of it is compile time: nothing reaches the exe.
#include "borrow_impl.hpp"

namespace hn {

namespace {

// What runs its argument on another thread.
bool startsThread(const std::string& n) {
    static const std::set<std::string> names = {"std::thread", "std::jthread", "std::async", "thread", "jthread", "async"};
    return names.contains(n);
}

// What waits for the thread held by its object.
bool waits(const std::string& m) { return m == "join" || m == "get" || m == "wait"; }

bool unguarded(const VarInfo* v) {
    const std::string& t = v->type.c;
    return !t.contains("atomic") && !t.contains("mutex");
}

// The body takes a lock: `std::lock_guard`, `std::scoped_lock`, `std::unique_lock`, `m.lock()`.
// shortcut: which mutex, and whether the use falls inside the locked part, are not checked.
bool locks(const std::string& body) {
    return body.contains("lock_guard") || body.contains("scoped_lock") || body.contains("unique_lock") ||
           body.contains(".lock()");
}

}  // namespace

// Two threads that see the same local by reference, one of them writing it: a race, as Rust's E0373/Sync refuse.
void Borrow::threadLambda(const Expr& lambda) {
    const bool counted = !spawned_.insert(&lambda).second;
    for (auto& k : lambda.kids) {
        if (!k->addr || !k->var || isStaticVar(k->var) || !unguarded(k->var)) continue;
        fresh_.push_back(k->var);
        if (counted) continue;
        Shared& sh = shared_[k->var];
        sh.threads++;
        sh.locked += locks(lambda.text);
        sh.written |= writesName(lambda.text, k->text);
        if (sh.threads < 2 || !sh.written || sh.locked == sh.threads || sh.told) continue;
        sh.told = true;
        err(lambda.loc, "two threads share " + q(k->var) + " by reference and one of them changes it: a data race. "
                        "Make it std::atomic, guard it with a std::mutex, or give each thread its own copy");
    }
}

void Borrow::threadCall(const Expr& e) {
    const bool start = e.k == EK::Raw ? startsThread(e.text) : !e.kids.empty() && e.kids[0]->k == EK::Ident && startsThread(e.kids[0]->text);
    if (start) {  // `std::async(f)` is a call, `std::thread(f)` a constructor written as it is
        for (auto& k : e.kids)
            if (isLambda(*k)) threadLambda(*k);
        return;
    }
    if (e.k != EK::Call) return;
    const Expr& f = *e.kids[0];
    if (f.k != EK::Member || !waits(f.member)) return;
    const Expr& obj = *f.kids[0];
    // shortcut: a join on something not seen holding a thread (`ts[i].join()`) ends every thread nobody holds
    const VarInfo* t = obj.k == EK::Ident && obj.var ? obj.var : nullptr;
    bool held = false;
    for (auto& [v, ts] : running_) held |= t && ts.contains(t);
    for (auto& [v, ts] : running_) {
        ts.erase(held ? t : nullptr);
        if (ts.empty() && shared_.contains(v)) shared_[v] = {.told = shared_[v].told};  // no thread sees it now
    }
}

// shortcut: a `std::jthread` or `std::async` future that ends its scope also waits; it is still seen as running.
void Borrow::threadOwner(const VarInfo* t) {
    for (const VarInfo* v : fresh_) running_[v].insert(t);
    fresh_.clear();
}

// shortcut: only writes by the parent are checked; its reads while a thread writes are not.
void Borrow::parentWrites(const VarInfo* v, Loc at) {
    auto it = running_.find(v);
    if (!v || it == running_.end() || it->second.empty() || !unguarded(v)) return;
    const VarInfo* t = *it->second.begin();
    it->second.clear();  // told once
    err(at, "changing " + q(v) + " while a thread" + (t ? " (" + q(t) + ")" : std::string()) +
                " still sees it by reference: a data race. Change it after join(), or make it std::atomic");
}

}  // namespace hn
