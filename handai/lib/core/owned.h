// core/owned.h: copied in when the program uses owned<T>.
// Just malloc/free; ownership was already checked at compile time, nothing is tracked here.
// No release function: the compiler writes `free(x)` (or `if (x) f(x)` for owned(ptr, f)) after the last use.
// In C++ the release is a scope guard (core/cpp.h) so exceptions free it too.
// --unchecked (HN_UNCHECKED) drops the out-of-memory check.
#include <stdlib.h>

// Allocates `n` bytes, not initialized (the caller stores the value). Aborts when there is no memory, so the
// result is never NULL unless HN_UNCHECKED is defined.
static inline void* hn_new(size_t n) {
    void* p = malloc(n);
#ifndef HN_UNCHECKED
    if (!p) abort();  // out of memory
#endif
    return p;
}

#ifdef __cplusplus
#include <new>
#include <utility>
template <class T> inline T* hn_own(T v) { return ::new (hn_new(sizeof(T))) T(std::move(v)); }
template <class T> inline void hn_delete(T* p) {
    if (!p) return;
    p->~T();
    free((void*)p);
}
#endif
