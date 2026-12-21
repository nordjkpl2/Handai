#pragma once
// borrow stage internals, split across this folder's .cpp files
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "borrow.hpp"

namespace hn {

struct Origin {
    const VarInfo* root;
    bool ext;  // caller's memory via a param: outlives the function
    bool operator<(const Origin& o) const { return root != o.root ? root < o.root : ext < o.ext; }
};

using Origins = std::set<Origin>;

// ---- raw C memory, followed only to warn (heap.cpp) ----
enum class Life { Live, Freed, Maybe };
enum class Given { Yes, No, Maybe };  // has the place been given a value

// A variable (""), or a field or element reached from it: ".d", "->d", "[2]", "*".
using Place = std::pair<const VarInfo*, std::string>;

struct Held {             // what a place holds
    std::set<int> objs;   // the allocations it may point at
    bool unknown = false;   // on some path it points at something we did not follow
    bool interior = false;  // not at their start
    bool null = false;      // certainly NULL
    Given given = Given::Yes;
    std::string notHeap;    // free() must not get it: "points at 'x'"
    std::string maybeNew;   // from a function that gives new memory or what it was given: how to release the new
    std::string releases;   // a function pointer that holds "free" or "fclose"
};

struct Obj {              // one allocation, as it stands at this point
    Life life = Life::Live;
    bool escaped = false;   // somebody else may free it
    bool absent = false;    // on this path it never came to be (the result was NULL)
    bool told = false;      // already warned about
    Loc freedAt;
    std::string freedBy;    // "free", "fclose", "realloc", or the function of ours that did it
    int lastLine = 0;
    // Different on the two sides of an `if`: the key of its condition (guards.cpp) and the state on each side,
    // so a later test of the same condition knows which. Empty: no such link.
    std::string guard;
    std::shared_ptr<const Obj> ifTrue, ifFalse;
};

struct ObjInfo {          // what never changes about it
    Loc at;
    std::string deleter = "free";
    bool symbolic = false;     // came from outside this function: losing it is not our leak
    long long count = -1;      // elements, when the size is a constant
    std::string elem;          // of this type
    std::vector<int> replaces;  // realloc: what stays alive if it failed
    Place home{nullptr, ""};    // the first name it was held by: `q->d` is looked up as `p->d` when `q = p`
};

struct VState {
    bool moved = false, dropped = false;
    Loc movedAt;
    Origins borrows;      // what the value (or what is stored inside it) points into
    std::string poison;   // not empty: the memory it points into is gone
    bool poisonIsError = false;
};

struct Flow {
    bool live = true;  // reachable
    std::map<const VarInfo*, VState> v;
    std::map<Place, Held> p;
    std::map<int, Obj> o;
    std::map<Place, std::pair<const VarInfo*, Loc>> dangles;  // outlives the function but holds a local's address
    std::map<const VarInfo*, long long> ints;  // locals with a known constant value (`done = 1`)
    struct Flag { std::string key; long long ifTrue = 0, ifFalse = 0; };
    std::map<const VarInfo*, Flag> flags;  // set to a different constant on each side of the `if` with this key
};

// What a function does with its parameters.
struct Summary {
    std::vector<char> takes, ret, keeps, frees;
    std::vector<char> same;  // returns the param's own memory, not something reached through it
    std::set<std::pair<int, int>> flows;  // parameter `first` is stored inside what parameter `second` points at
    // `frees`: 1 = on every way out, 2 = on some. Paths are of fields of a parameter, as "->d".
    std::map<std::pair<int, std::string>, int> freesPath;  // freed and left that way, on this many ways out
    std::vector<int> exits;                                // ways out on which the parameter was there
    std::set<std::pair<int, std::string>> moves;      // freed or reallocated at some point: pointers into it go stale
    std::set<std::pair<int, Place>> stashes;  // parameter `first` is still held by this part of a global on return
    std::set<const VarInfo*> writes;                    // globals it (or what it calls) assigns
    std::string fresh;  // not empty: returns a new allocation, which this releases ("free", "fclose")
    bool operator!=(const Summary& o) const {
        return takes != o.takes || ret != o.ret || keeps != o.keeps || frees != o.frees || flows != o.flows ||
               freesPath != o.freesPath || moves != o.moves || fresh != o.fresh || stashes != o.stashes ||
               writes != o.writes || same != o.same;
    }
};

void unite(Origins& a, const Origins& b);
Flow join(const Flow& a, const Flow& b);
void joinMemory(Flow& into, const Flow& other);  // the C memory part of join
// What `from` gave a value counts as given in `into`: said only when no path of an `if` or `switch` gives it.
void keepGiven(Flow& into, const Flow& from);
bool carries(const Type& t);
const Expr& stripCasts(const Expr& e);
bool isNullValue(const Expr& e);
bool isOffset(const Expr& e);  // `((T*)0)->a.b[2]`: a place counted from NULL, whose address reads nothing
// Called by name, not a variable or one of our functions.
std::string cName(const Expr& call);
bool isAlloc(const Expr& e);
bool isLambda(const Expr& e);
bool writesName(const std::string& text, const std::string& name);  // C++ text assigns or steps `name`
bool isReference(const Type& t);   // C++ `T&`
bool keepsPointers(const Type& t);  // a C++ class type whose template arguments can hold one
std::string releaserOf(const std::string& name);  // "malloc" -> "free", "fopen" -> "fclose"; empty if not one
// C library functions that use a pointer during the call and do not keep it.
bool keepsNothing(const std::string& n);
bool neverReturns(const std::string& n);
bool givesItsOwn(const std::string& n);
bool mentions(const Expr& e, const std::set<const VarInfo*>& vars);
bool mentions(const Stmt& s, const std::set<const VarInfo*>& vars);
bool keptByCpp(const Stmt& s, const std::set<const VarInfo*>& vars);
void addUnique(std::vector<VarInfo*>& v, const VarInfo* x);

class Borrow {
public:
    explicit Borrow(Program& p) : P_(p) {}
    std::vector<Diag> run();

private:
    Program& P_;
    std::vector<Diag> diags_;
    std::set<std::tuple<int, int, int, std::string>> seen_;
    std::map<const Func*, Summary> sum_;
    std::map<const Func*, std::map<const VarInfo*, std::set<const VarInfo*>>> aliasesOf_;  // owner -> who borrows it
    std::map<const Func*, std::set<const VarInfo*>> pinnedOf_;  // owners whose address escapes: freed at scope end

    // ---- the function being walked ----
    Func* fn_ = nullptr;
    bool report_ = false;
    bool heapWarnings_ = true;  // off with goto, #if, macro blocks: frees may happen out of sight
    Flow s_;
    struct Scope {
        std::vector<const VarInfo*> vars;
        const std::vector<StmtP>* stmts = nullptr;  // the block, to find the last use of a new owner
        size_t at = 0;
        std::map<const VarInfo*, const Stmt*> lastUse;
        std::vector<Stmt*> defers;  // `defer` seen so far: walked on every way out of the scope
    };
    std::vector<Scope> scopes_;
    struct Jump {
        size_t depth;  // scopes at this depth and deeper are left by break/continue
        bool isSwitch;
        std::vector<Flow> breaks, continues;
        std::string label;  // of the loop or switch, for `break label`
        bool isMacro = false;  // `FOREACH(x) { }`: a plain break may mean the macro's loop or an outer one
    };
    std::vector<Jump> jumps_;
    std::map<std::string, Flow> gotos_;  // by label: the state at the `goto`s that lead there
    int cond_ = 0;  // inside the maybe-evaluated side of && || ?:
    int branch_ = 0;  // inside an `if` or `case`
    // Runs whenever the function does. Valid C may hold a bad read on a path that never runs: only a warning there.
    bool certain() const { return !branch_ && jumps_.empty(); }
    bool taking_ = false;  // the place being walked is only having its address taken
    std::vector<ObjInfo> info_;                              // by object id
    std::map<std::pair<const void*, std::string>, int> ids_;  // place of birth -> object id
    std::map<std::string, long long> consts_;                 // enumerators and numeric macros
    std::map<const VarInfo*, long long> constVars_;           // const locals with a constant value
    std::map<const VarInfo*, long long> lengths_;             // arrays sized by their initializer
    struct Range { long long lo, hi; int branch; };
    std::map<const VarInfo*, Range> ranges_;                  // counters of the `for` loops around
    std::set<const VarInfo*> closures_;  // what they point at, they got from a C++ lambda
    struct Shared { int threads = 0, locked = 0; bool written = false, told = false; };
    std::map<const VarInfo*, Shared> shared_;  // locals that thread lambdas capture by reference
    std::set<const Expr*> spawned_;            // thread lambdas already counted (loops walk a body twice)
    std::vector<const VarInfo*> fresh_;        // captured by the thread started in this statement
    std::map<const VarInfo*, std::set<const VarInfo*>> running_;  // captured local -> thread objects not joined yet
    void threadLambda(const Expr& lambda);
    void threadCall(const Expr& e);                     // starts (`std::async(..)`) or joins (`t.join()`) a thread
    void threadOwner(const VarInfo* t);                 // the threads of this statement are held by `t` (null: none)
    void parentWrites(const VarInfo* v, Loc at);        // the parent changes `v`: a race while a thread sees it
    std::map<const Expr*, std::unique_ptr<VarInfo>> temps_;  // compound literals, as unnamed locals
    std::map<const VarInfo*, int> uses_;  // per full expression
    std::map<const VarInfo*, Loc> movedNow_;

    // ---- diagnostics ----
    void diag(bool error, Loc l, const std::string& m);
    void err(Loc l, const std::string& m) { diag(true, l, m); }
    void warn(Loc l, const std::string& m) { diag(false, l, m); }
    static std::string q(const VarInfo* v) { return "'" + v->name + "'"; }
    static std::string ln(Loc l) { return "line " + std::to_string(l.line); }

    Summary& summary() { return sum_[fn_]; }
    bool takesParam(const VarInfo* v) { return v->isParam && v->param >= 0 && summary().takes[(size_t)v->param]; }
    // Does this function own the value, so that it has to free it?
    bool owner(const VarInfo* v) { return P_.owns(v->type) && !v->isGlobal && (!v->isParam || takesParam(v)); }
    bool ownsLive(const VarInfo* v);
    // `arena a(..)`: what `a.new` gives points into it, so it must not outlive its block (an error, as for owned<T>)
    static bool arena(const VarInfo* v) { return v->type.k == TK::Other && v->type.c == "hn_arena"; }
    static bool isStaticVar(const VarInfo* v) { return v->isGlobal || v->isStatic; }

    // ---- `take` inference ----
    void inferTakes();
    static bool isVar(const Expr& e, const VarInfo* v) { return e.k == EK::Ident && e.var == v; }
    bool movedIn(const Expr& e, const VarInfo* v);
    bool movedIn(const Stmt& s, const VarInfo* v, const Func& f);

    // ---- function ----
    static bool hasStmtExpr(const Expr& e);
    void scan(const Stmt& s, const char*& opaque, bool& hasOwned, bool& hasDefer, bool& hasGoto, Loc& where);
    void walkFunction(Func& f, bool report);
    void walkBody(Func& f);

    // ---- scopes ----
    const Stmt* lastUse(const VarInfo* v, size_t from);
    void step(Stmt& s, size_t i);
    void declare(const VarInfo* v, VState st);
    void leave(Flow& flow, const std::vector<const VarInfo*>& vars);
    void endScope(Stmt& blockStmt);
    void jumpOut(Stmt& s, size_t depth);
    void gotoOut(Stmt& s);
    bool cleanups_ = false;
    bool hasIf_ = false;
    static bool isIf(const Stmt& s);
    bool ifRegion(const std::vector<StmtP>& list, size_t& i, Loc& where);  // the function has owned<T> or defer: a goto must release on its way
    void runDefers(size_t depth);
    std::vector<const VarInfo*> varsFrom(size_t depth);

    // ---- statements ----
    // eval order is unspecified in C: a moved value may appear only once per expression
    template <class F>
    void full(F body) {
        uses_.clear();
        movedNow_.clear();
        const size_t before = diags_.size();
        body();
        for (auto& [v, l] : movedNow_)
            if (uses_[v] > 1 && diags_.size() == before) err(l, q(v) + " is moved and used again in the same expression: split it into two statements");
        uses_.clear();
        movedNow_.clear();
    }
    void stmt(Stmt& s);
    void label(const std::string& name);
    void decl(Stmt& s);
    void ret(Stmt& s);
    void returned(const Origins& r, Loc l, bool lambda);
    bool holdsSlice(const Type& t, int depth = 0) const;
    void branch(Stmt& s);
    static bool alwaysTrue(const Expr* c);
    void loop(Stmt& s);
    void switchStmt(Stmt& s);

    // ---- uses, moves, stores ----
    void use(const VarInfo* v, Loc l);
    void noteAliases(const VarInfo* v, const Origins& o);
    void poisonBorrowers(const VarInfo* root, const std::string& why);
    Origins moveFrom(Expr& e, const VarInfo* dest);
    void escape(const Origins& value, const Origins& into, Loc l, const Type& type);
    void unseen(const Origins& value);
    void store(const Origins& into, const Origins& value, Loc l, const Type& type);

    // ---- raw C memory (heap.cpp): only warnings, except on slices ----
    void hwarn(Loc l, const std::string& m) { if (heapWarnings_) warn(l, m); }
    void herr(Loc l, const std::string& m) { if (heapWarnings_) err(l, m); }  // sure on every path: an error
    bool placeOf(const Expr& e, Place& p, bool* through = nullptr) const;
    static std::string named(const Place& p);
    static std::string written(const Expr& e);  // as the program spells it, for the messages
    static std::string indexTag(const VarInfo* i);
    Place home(const Place& p) const;           // the first name of what `p` points at
    void adopt(int id, const Place& p) { if (!info_[(size_t)id].home.first) info_[(size_t)id].home = p; }
    void indexChanged(const VarInfo* i);                  // `a[i]` is no longer the element it was
    void forgetElements(const VarInfo* base, const std::string& keep);  // some element may have been rewritten
    int object(const void* site, const std::string& path, Loc at, bool symbolic);
    Held* heldAt(const Place& p);
    bool heldElsewhere(int id, const Place& except) const;
    bool allocates(const Expr& e, std::string& deleter);
    Held valueOf(const Expr& e);
    void assignPlace(const Place& p, bool through, const Expr* value, Held h, Loc l);
    void forget(const Place& root);          // what the place's fields hold is no longer known
    void exposed(const Expr& target);        // `&x`: somebody may write it
    void readPlace(const Expr& e);           // the value of a variable, field or element is used
    void derefs(const Expr& pointer, Loc l);  // memory is reached through this value
    void release(const Expr& arg, Loc l, const std::string& by);
    void releaseHeld(Held& h, const std::string& name, Loc l, const std::string& by, bool maybe);
    void escapeHeap(const Expr& e);
    void escapeObjs(const std::set<int>& objs);
    void assume(const Expr& c, bool truth);  // what a condition says about NULL
    // ---- related conditions (guards.cpp) ----
    std::set<const VarInfo*> addressed_;  // locals whose address was taken: changed where we do not see
    bool condKey(const Expr& c, std::string& key, bool& pos) const;
    void refine(const Expr& c, bool truth);        // a condition came out `truth`: guarded objects get that side
    void link(Flow& r, const Flow& a, const Flow& b, const std::string& key, bool pos);  // after an `if`
    void unlink(const std::string& part);           // a guard or flag whose key has `part` no longer holds
    void setInt(const VarInfo* v, const Expr* value);
    void leaks(const std::vector<const VarInfo*>& vars, Loc exit);
    void atExit(Loc l);                      // what the caller is left with
    void calleeEffects(Expr& e, const Func& f, const Summary& s);
    void dangling(const Expr& lhs, const Origins& into, const Origins& value, Loc l);
    void dangleGone(const std::vector<const VarInfo*>& vars);

    // ---- sizes known while compiling (bounds.cpp) ----
    void collectConsts();
    bool constant(const Expr& e, long long& out) const;
    bool arrayLength(const Expr& base, long long& out) const;
    static long long sizeOfType(const Type& t);
    void indexBounds(const Expr& e);
    void libraryBounds(const Expr& call, const std::string& name);
    void countAlloc(const Expr& alloc, int id);
    bool loopRange(const Stmt& s, const VarInfo*& v, Range& r) const;

    // ---- expressions: check the uses, return what the value points into ----
    Origins eval(Expr& e);
    Origins place(Expr& e);
    Origins readFrom(const Origins& memory, const Type& type);
    Origins evalValue(Expr& e);
    Origins assign(Expr& e);
    Origins assignTo(Expr& e);
    void stashed(Expr& e, const Summary& s, const std::vector<Origins>& args);
    Origins call(Expr& e);
    bool disjoint(const Expr& a, const Expr& b) const;
    void exclusive(Expr& e, const Func& f, const std::vector<Origins>& args, const std::vector<const VarInfo*>& taken);
    Origins cCall(Expr& e);
    Origins temporary(const Expr& e, const Origins& held);  // `(T){..}` lives until its block ends
    bool closure(const Expr& e) const;  // the value is a lambda, or something holding one
    bool containerStore(Expr& e);       // C++ `v.push_back(x)`: the container keeps x
    void movedAlong(const Expr& target);
};

}  // namespace hn
