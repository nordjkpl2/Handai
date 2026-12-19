#pragma once
// helpers for heap.cpp / heap_events.cpp: place names, what places hold
#include <string>

#include "borrow_impl.hpp"

namespace hn {

inline int segments(const std::string& path) {
    int n = 0;
    for (char c : path) n += c == '.' || c == '>' || c == '[' || c == '*';
    return n;
}

// `p` is `root` itself, or reached from it.
inline bool under(const Place& p, const Place& root) {
    if (p.first != root.first || p.second.compare(0, root.second.size(), root.second) != 0) return false;
    if (p.second.size() == root.second.size()) return true;
    const char next = p.second[root.second.size()];
    return next == '.' || next == '-' || next == '[' || next == '*';
}

inline void merge(Held& into, const Held& other) {
    into.objs.insert(other.objs.begin(), other.objs.end());
    into.unknown |= other.unknown;
    into.interior |= other.interior;
    into.null &= other.null;
    if (into.notHeap != other.notHeap) into.notHeap.clear();
    if (into.maybeNew.empty()) into.maybeNew = other.maybeNew;
    if (into.releases != other.releases) into.releases.clear();
}

// "free", "fclose": what the message calls the release.
inline std::string word(const std::string& by) { return by == "fclose" || by == "pclose" || by == "_pclose" ? by : "free"; }

}  // namespace hn
