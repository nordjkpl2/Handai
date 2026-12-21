// Raw C memory, the events: assignment, reads, free, escape, conditions that rule out NULL, leaks at the end of a
// scope, what the function leaves behind and what a call does to what the caller points at (see heap.cpp).
#include <algorithm>

#include "heap_util.hpp"

namespace hn {

// `p = value`. `through`: the place is memory somebody else can reach too.
void Borrow::assignPlace(const Place& p, bool through, const Expr* value, Held h, Loc l) {
    if (Held* old = heldAt(p)) {
        for (int id : old->objs) {
            Obj& o = s_.o[id];
            if (o.life != Life::Live || o.escaped || o.absent || o.told || info_[(size_t)id].symbolic || h.objs.contains(id) ||
                heldElsewhere(id, p) || (value && mentions(*value, {p.first})))
                continue;
            hwarn(l, "'" + named(p) + "' still holds the memory allocated at " + ln(info_[(size_t)id].at) +
                         ", which is lost here: " + info_[(size_t)id].deleter + "(" + named(p) + ") before assigning");
            if (report_) o.told = true;
        }
    }
    std::vector<std::pair<std::string, Held>> parts;  // a struct copy takes its fields along (a pointer copy does not)
    Place from;
    if (value && !value->type.ptrlike() && placeOf(*value, from))
        for (auto& [q, held] : s_.p)
            if (under(q, from) && q.second != from.second && q.second[from.second.size()] != '-' && q.second[from.second.size()] != '*')
                parts.push_back({q.second.substr(from.second.size()), held});
    if (value) {  // its address is kept: what it holds can be released through that
        const Expr& x = stripCasts(*value);
        if (x.k == EK::Unary && x.text == "&") escapeHeap(x);
    }
    forget(p);
    h.given = Given::Yes;
    h.unknown |= h.objs.empty() && !h.null && h.notHeap.empty();
    const bool element = p.second.contains('\1');  // only followed to catch uses after free
    const bool outside = through || isStaticVar(p.first) || element;
    if (!p.second.empty() && p.second.back() == ']') forgetElements(p.first, p.second);
    if (outside) escapeObjs(h.objs);
    if (h.objs.size() == 1) adopt(*h.objs.begin(), p);
    s_.p[p] = std::move(h);
    for (auto& [suffix, held] : parts) {
        if (outside) escapeObjs(held.objs);
        s_.p[{p.first, p.second + suffix}] = std::move(held);
    }
}

void Borrow::exposed(const Expr& target) {
    Place p;
    if (!placeOf(target, p)) return;
    for (auto& [q, h] : s_.p)
        if (under(q, p)) {
            h.given = Given::Yes;
            h.null = false;
        }
}

void Borrow::readPlace(const Expr& e) {
    Place p;
    if (!placeOf(e, p)) return;
    Held* h = heldAt(p);
    if (!h) return;
    if (h->given != Given::Yes && !cond_) {
        if (heapWarnings_) diag(h->given == Given::No && certain(), e.loc, "'" + named(p) + (h->given == Given::No ? "' is used" : "' may be used") +
                         " before it gets a value: give it one where it is declared");
        if (report_) h->given = Given::Yes;
    }
    const std::string name = written(e);
    int gone = 0, maybe = 0, total = 0, which = -1;
    for (int id : h->objs) {
        Obj& o = s_.o[id];
        o.lastLine = std::max(o.lastLine, e.loc.line);
        if (o.absent) continue;
        total++;
        if (o.life == Life::Live) continue;
        (o.life == Life::Freed ? gone : maybe)++;
        which = id;
    }
    if (which < 0 || s_.o[which].told || !heapWarnings_ || (h->unknown && !gone)) return;
    const Obj& o = s_.o[which];
    const bool surely = gone == total && !h->unknown;
    std::string after;
    if (o.freedBy == "realloc")
        after = "realloc moved the memory (" + ln(o.freedAt) + "): use the pointer it returned";
    else if (o.freedBy.starts_with("move:"))
        after = "'" + o.freedBy.substr(5) + "' (" + ln(o.freedAt) + ") may have freed or moved the memory: take the pointer again";
    else
        after = word(o.freedBy) + " (" + ln(o.freedAt) + "): move that " + word(o.freedBy) + "() below this line";
    diag(surely, e.loc, "'" + name + (surely ? "' is used after " : "' may be used after ") + after);
    if (report_)
        for (int id : h->objs) s_.o[id].told = true;
}

void Borrow::derefs(const Expr& pointer, Loc l) {
    if (pointer.type.k == TK::Array) return;
    if (isNullValue(pointer)) {
        if (heapWarnings_) diag(certain() && !cond_, l, "this reaches through NULL");
        return;
    }
    Place p;
    if (!placeOf(pointer, p)) return;
    Held* h = heldAt(p);
    if (!h || !h->null || cond_) return;
    if (heapWarnings_) diag(certain(), l, "'" + named(p) + "' is NULL here: reaching through it crashes (check it, or give it memory first)");
    if (report_) h->null = false;
}

void Borrow::releaseHeld(Held& h, const std::string& name, Loc l, const std::string& by, bool maybe) {
    if (h.null) return;
    const std::string call = word(by);
    if (!h.notHeap.empty()) {
        herr(l, call + "() of '" + name + "', which " + h.notHeap + ": only allocated memory can be released");
        return;
    }
    bool ours = false;  // from outside, it may well sit past a header the caller knows about
    for (int id : h.objs) ours |= !info_[(size_t)id].symbolic;
    if (h.interior && ours) hwarn(l, "'" + name + "' does not point at the start of its memory: " + call + "() needs the pointer that was returned");
    if (h.given == Given::No) herr(l, "'" + name + "' is released before it gets a value");
    for (int id : h.objs) {
        Obj& o = s_.o[id];
        if (o.absent) continue;
        const ObjInfo& info = info_[(size_t)id];
        if (o.life == Life::Freed) {
            if (heapWarnings_) diag(h.objs.size() == 1 && !h.unknown, l, "double " + call + ": '" + name + "' was already freed at " + ln(o.freedAt) +
                         ": remove one of the two, or set " + name + " = NULL after the first");
        } else if (o.life == Life::Maybe && !maybe && !h.unknown)
            hwarn(l, "'" + name + "' may be freed twice: " + ln(o.freedAt) + " already frees it on some paths");
        if (!info.symbolic && by != "realloc" && !by.starts_with("move:") && info.deleter != by)
            hwarn(l, "'" + name + "' was made at " + ln(info.at) + " and needs " + info.deleter + "(), not " + call + "()");
        o.life = maybe && o.life != Life::Freed ? Life::Maybe : Life::Freed;
        o.guard.clear();
        o.freedAt = l;
        o.freedBy = by;
        o.told = false;
    }
}

// free(arg), fclose(arg), realloc(arg, n)
void Borrow::release(const Expr& arg, Loc l, const std::string& by) {
    const Expr& x = stripCasts(arg);
    if (isNullValue(x)) return;
    Place p;
    if (!placeOf(x, p) || (x.k == EK::Ident && x.var->type.k == TK::Array)) {
        Held v = valueOf(x);
        releaseHeld(v, "this pointer", l, by, false);
        return;
    }
    if (p.first->param >= 0 && !p.second.empty()) summary().moves.insert({p.first->param, p.second});
    Held* h = heldAt(p);
    if (!h) {  // memory we did not see being made: from now on we know it is gone
        const int id = object(p.first, p.second + "!", l, true);
        h = &s_.p[p];
        h->objs = {id};
        adopt(id, p);
    }
    releaseHeld(*h, written(x), x.loc, by, false);
}

void Borrow::escapeObjs(const std::set<int>& objs) {
    for (int id : objs) s_.o[id].escaped = true;
}

// The value of `e` is passed along: from here on somebody else may free it.
void Borrow::escapeHeap(const Expr& e) {
    switch (e.k) {
        case EK::Ident:
        case EK::Member:
        case EK::Index: {
            Place p;
            if (!placeOf(e, p)) break;
            for (auto it = s_.p.lower_bound(p); it != s_.p.end() && it->first.first == p.first; ++it)
                if (under(it->first, p)) escapeObjs(it->second.objs);
            break;
        }
        case EK::Cast: escapeHeap(*e.kids[0]); break;
        case EK::Assign: escapeHeap(*e.kids[1]); break;
        case EK::Binary:
            if (e.type.ptrlike() || !e.type.known() || e.text == ",") {
                escapeHeap(*e.kids[0]);
                escapeHeap(*e.kids[1]);
            }
            break;
        case EK::Ternary: escapeHeap(*e.kids[1]); escapeHeap(*e.kids[2]); break;
        case EK::Unary:
            if (e.text == "&") {
                const Expr* base = e.kids[0].get();
                while (base->k == EK::Index || base->k == EK::Member || (base->k == EK::Unary && base->text == "*"))
                    base = base->kids[0].get();
                escapeHeap(*base);
            } else if (e.text == "*") {
                Place p;
                if (placeOf(e, p))
                    if (const Held* h = heldAt(p)) escapeObjs(h->objs);
            }
            break;
        case EK::SliceOp: escapeHeap(*e.kids[0]); break;
        case EK::Call: escapeObjs(valueOf(e).objs); break;
        case EK::Compound:
        case EK::InitList:
        case EK::Designated:
            for (auto& k : e.kids) escapeHeap(*k);
            break;
        default: break;
    }
}

// What a condition that came out `truth` says about NULL.
void Borrow::assume(const Expr& c, bool truth) {
    if (c.k == EK::Unary && c.text == "!") return assume(*c.kids[0], !truth);
    if (c.k == EK::Binary && (c.text == "&&" || c.text == "||")) {
        if (truth == (c.text == "&&")) {
            assume(*c.kids[0], truth);
            assume(*c.kids[1], truth);
        } else {
            // `a || (p = f()) == NULL`: whichever side decided, nothing was made
            const Expr& r = *c.kids[1];
            if (r.k == EK::Binary && (r.text == "==" || r.text == "!=") &&
                (stripCasts(*r.kids[0]).k == EK::Assign || stripCasts(*r.kids[1]).k == EK::Assign))
                assume(r, truth);
        }
        return;
    }
    const Expr* target = &c;
    bool isNull = !truth;
    if (c.k == EK::Binary && (c.text == "==" || c.text == "!=")) {
        for (int side : {0, 1}) {  // `if (s != buf) free(s)`: where they are equal there is nothing to free
            const Expr& array = stripCasts(*c.kids[(size_t)side]);
            Place other;
            if (array.type.k != TK::Array || !placeOf(*c.kids[(size_t)(1 - side)], other)) continue;
            if (Held* h = heldAt(other)) {
                if ((c.text == "==") == truth)
                    for (int id : h->objs) s_.o[id].absent = true;
                else h->notHeap.clear();
            }
            return;
        }
        for (int side : {0, 1}) {  // `while ((s = next()) == sentinel)`: equal to a global, it is not new memory
            const Expr& global = stripCasts(*c.kids[(size_t)side]);
            const Expr* value = c.kids[(size_t)(1 - side)].get();
            if (global.k != EK::Ident || !global.var || !isStaticVar(global.var) || !global.type.ptrlike()) continue;
            while (value->k == EK::Assign && value->text == "=") value = value->kids[0].get();
            Place other;
            if (!placeOf(*value, other)) continue;
            if ((c.text == "==") == truth)
                if (Held* h = heldAt(other))
                    for (int id : h->objs) s_.o[id].absent = true;
            return;
        }
        if (isNullValue(*c.kids[1])) target = c.kids[0].get();
        else if (isNullValue(*c.kids[0])) target = c.kids[1].get();
        else return;
        isNull = (c.text == "==") == truth;
    }
    while (target->k == EK::Assign && target->text == "=") target = target->kids[0].get();  // `(p = f()) == NULL`
    Place p;
    if (!placeOf(*target, p)) return;
    Held* h = heldAt(p);
    if (!isNull) {
        if (h) h->null = false;
        return;
    }
    if (!h) h = &s_.p[p];
    h->null = true;
    for (int id : h->objs) {  // nothing to free; failed realloc keeps the old block
        s_.o[id].absent = true;
        for (int old : info_[(size_t)id].replaces) {
            Obj& o = s_.o[old];
            if (o.freedBy != "realloc") continue;
            o.life = Life::Live;
            o.freedBy.clear();
            o.freedAt = {};
        }
    }
}

// The variables of `vars` are about to die: what only they point at is lost.
void Borrow::leaks(const std::vector<const VarInfo*>& vars, Loc exit) {
    if (!heapWarnings_) return;
    const std::set<const VarInfo*> leaving(vars.begin(), vars.end());
    std::set<int> kept;
    for (auto& [q, h] : s_.p)
        if (!leaving.contains(q.first)) kept.insert(h.objs.begin(), h.objs.end());
    for (const VarInfo* v : vars) {
        if (isStaticVar(v)) continue;
        for (auto it = s_.p.lower_bound({v, ""}); it != s_.p.end() && it->first.first == v; ++it) {
            for (int id : it->second.objs) {
                Obj& o = s_.o[id];
                const ObjInfo& info = info_[(size_t)id];
                if (kept.contains(id) || o.escaped || o.absent || o.told || o.life == Life::Freed || info.symbolic) continue;
                const std::string name = named(it->first), del = info.deleter;
                const bool file = del != "free";
                const std::string where = o.lastLine > info.at.line ? " after its last use (line " + std::to_string(o.lastLine) + ")" : "";
                const std::string path = exit.line ? " on the way out at line " + std::to_string(exit.line) : "";
                if (o.life == Life::Maybe)
                    warn(info.at, std::string(file ? "what is open in '" : "the memory in '") + name + "' is not " +
                                      (file ? "closed" : "freed") + " on every path: add " + del + "(" + name + ") where it is missing");
                else
                    warn(info.at, std::string(file ? "what is opened here is never closed" : "the memory allocated here is never freed") +
                                      path + ": add " + del + "(" + name + ")" + where);
                o.escaped = true;  // said once
            }
        }
    }
}

// Something that outlives the function is given the address of a local.
void Borrow::dangling(const Expr& lhs, const Origins& into, const Origins& value, Loc l) {
    if (lhs.type.k == TK::Slice) return;  // already an error
    const Expr* base = &lhs;
    while (base->k == EK::Member || base->k == EK::Index || (base->k == EK::Unary && base->text == "*")) base = base->kids[0].get();
    if (base->k != EK::Ident || !base->var) return;
    bool outlives = isStaticVar(base->var);
    for (const Origin& t : into) outlives |= t.ext || isStaticVar(t.root);
    if (!outlives) return;
    for (const Origin& o : value) {
        if (o.ext || isStaticVar(o.root) || owner(o.root) || o.root == base->var) continue;
        Place p;
        if (!placeOf(lhs, p)) p = {base->var, "[?]"};
        s_.dangles[p] = {o.root, l};
    }
}

void Borrow::dangleGone(const std::vector<const VarInfo*>& vars) {
    const std::set<const VarInfo*> gone(vars.begin(), vars.end());
    for (auto it = s_.dangles.begin(); it != s_.dangles.end();) {
        if (!gone.contains(it->second.first)) {
            ++it;
            continue;
        }
        hwarn(it->second.second, "'" + named(it->first) + "' keeps the address of '" + it->second.first->name +
                                     "' after it is gone: allocate it, or reset '" + named(it->first) + "' before that");
        it = s_.dangles.erase(it);
    }
}

// A way out of the function: what the caller is left with.
void Borrow::atExit(Loc) {
    for (auto& [place, d] : s_.dangles)
        hwarn(d.second, "'" + named(place) + "' keeps the address of '" + d.first->name + "' after '" + fn_->name +
                            "' returns: allocate it, or reset '" + named(place) + "' before that");
    s_.dangles.clear();
    for (size_t i = 0; i < fn_->params.size(); i++) {
        const VarInfo* v = fn_->params[i].var;
        if (!v) continue;
        bool freed = false, maybe = false, absent = false;
        for (const char* key : {"", "#"}) {
            auto id = ids_.find({v, key});
            if (id == ids_.end()) continue;
            auto o = s_.o.find(id->second);
            if (o == s_.o.end()) continue;
            freed |= o->second.life == Life::Freed;
            maybe |= o->second.life == Life::Maybe;
            absent |= o->second.absent;
        }
        // bits: 1 = freed on a way out, 2 = still there on a way out
        if (!absent || freed || maybe) summary().frees[i] |= (char)(freed ? 1 : maybe ? 3 : 2);
        if (!absent) summary().exits[i]++;
    }
    for (size_t i = 0; i < fn_->params.size(); i++) {  // still held by a global when the function returns
        const VarInfo* v = fn_->params[i].var;
        auto id = v ? ids_.find({v, ""}) : ids_.end();
        if (id == ids_.end()) continue;
        for (auto& [place, h] : s_.p)
            if (isStaticVar(place.first) && h.objs.contains(id->second)) summary().stashes.insert({(int)i, place});
    }
    for (auto& [place, h] : s_.p) {
        const int i = place.first->param;
        if (i < 0 || place.second.empty() || h.null) continue;
        bool all = !h.objs.empty();
        for (int id : h.objs) all &= info_[(size_t)id].symbolic && s_.o[id].life == Life::Freed;
        if (all) summary().freesPath[{i, place.second}]++;
    }
}

// What a call to one of our functions does to what the caller points at.
void Borrow::calleeEffects(Expr& e, const Func& f, const Summary& s) {
    const size_t n = std::min(e.kids.size() - 1, f.params.size());
    // the caller's name for `path` of parameter i: `&b` + "->d" is `b.d`
    auto target = [&](size_t i, const std::string& path, Place& t) {
        const Expr& a = stripCasts(*e.kids[i + 1]);
        if (a.k == EK::Unary && a.text == "&") {
            if (path == "*") return placeOf(*a.kids[0], t);  // `destroy(&p)` that does `free(*pp)`
            if (!path.starts_with("->") || !placeOf(*a.kids[0], t)) return false;
            t.second += "." + path.substr(2);
            return true;
        }
        if (!placeOf(a, t)) return false;
        t = home(t);
        t.second += path;
        return true;
    };

    std::set<Place> freed;
    for (auto& [key, ways] : s.freesPath) {
        const int i = key.first;
        const std::string& path = key.second;
        Place t;
        if ((size_t)i >= n || !target((size_t)i, path, t)) continue;
        Held* h = heldAt(t);
        if (!h) {
            const int id = object(t.first, t.second + "!", e.loc, true);
            h = &s_.p[t];
            h->objs = {id};
        }
        releaseHeld(*h, named(t), e.loc, "free", (size_t)i < s.exits.size() && ways < s.exits[(size_t)i]);
        freed.insert(t);
    }
    for (auto& [i, path] : s.moves) {
        Place t;
        if ((size_t)i >= n || !target((size_t)i, path, t)) continue;
        if (t.first->param >= 0) summary().moves.insert({t.first->param, t.second});
        if (freed.contains(t)) continue;
        if (Held* h = heldAt(t))
            for (int id : h->objs)
                if (heldElsewhere(id, t)) {  // someone else still points into it
                    Obj& o = s_.o[id];
                    o.life = Life::Maybe;
                    o.guard.clear();
                    o.freedBy = "move:" + (f.method.empty() ? f.name : f.method);
                    o.freedAt = e.loc;
                    o.told = false;
                }
        forget(t);
    }

    // callee may write through it: forget its contents
    for (size_t i = 0; i < n; i++) {
        const Expr& a = stripCasts(*e.kids[i + 1]);
        Place root;
        const bool address = a.k == EK::Unary && a.text == "&";
        if (address ? !placeOf(*a.kids[0], root) : (!a.type.ptrlike() || !placeOf(a, root))) continue;
        if (f.params[i].type.c.starts_with("const ")) continue;
        for (const Place& r : {root, address ? root : home(root)})
            for (auto it = s_.p.lower_bound(r); it != s_.p.end() && it->first.first == r.first;) {
                const bool inside = under(it->first, r) && (address || it->first.second != r.second) && !freed.contains(it->first);
                it = inside ? s_.p.erase(it) : std::next(it);
            }
    }
    for (auto it = s_.p.begin(); it != s_.p.end();)
        it = it->first.first->isGlobal && !freed.contains(it->first) ? s_.p.erase(it) : std::next(it);
    for (const VarInfo* g : s.writes) {  // what it assigned no longer holds what we gave it before
        summary().writes.insert(g);
        for (auto it = s_.dangles.lower_bound({g, ""}); it != s_.dangles.end() && it->first.first == g;)
            it = s_.dangles.erase(it);
    }

    for (size_t i = 0; i < n; i++) {
        if (!(s.frees[i] & 1)) continue;
        Expr& a = *e.kids[i + 1];
        const Expr& x = stripCasts(a);
        Place p;
        if (!placeOf(x, p) || isStaticVar(p.first)) continue;
        if (Held* h = heldAt(p)) releaseHeld(*h, named(p), x.loc, "free", s.frees[i] != 1);
        else if (x.type.ptrlike()) {
            const int id = object(p.first, p.second + "!", x.loc, true);
            Held& nh = s_.p[p];
            nh.objs = {id};
            releaseHeld(nh, named(p), x.loc, "free", s.frees[i] != 1);
        }
    }
}

}  // namespace hn
