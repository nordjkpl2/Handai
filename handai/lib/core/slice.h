// core/slice.h: copied in when the program uses slices (T[], s[i], s[a:b], s.ptr).
// A slice is two words passed by value. Bounds check = one compare + a branch that's never taken.
// --unchecked (HN_UNCHECKED) drops the checks.
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>

// The C form of every `T[]`. `ptr` is the first element, `len` counts elements, not bytes.
// The element type is not stored: each generated access passes `sizeof(T)` and casts the result.
// A slice does not own its memory.
typedef struct { void* ptr; size_t len; } hn_slice;

// Upper bound left out, as in `s[a:]`: means "up to s.len".
#define HN_END ((size_t)-1)

// Reports a failed bounds check on stderr and aborts. `i` is the bad index, `n` the limit it broke.
// Declared first, apart from the body, to mark it as never returning (and cold) for each C compiler.
#if defined(_MSC_VER)
__declspec(noreturn) static void hn_oob(size_t i, size_t n);
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noreturn, cold)) static void hn_oob(size_t i, size_t n);
#else
static void hn_oob(size_t i, size_t n);
#endif
static void hn_oob(size_t i, size_t n) {
    fflush(stdout);  // what was printed before the error comes out first
    fprintf(stderr, "hn: index %llu out of range (length %llu)\n", (unsigned long long)i, (unsigned long long)n);
    abort();
}

// `s[i]`: address of element `i`, each element being `sz` bytes. The generated code casts it to `T*` and
// dereferences, so the result can be read or assigned.
static inline void* hn_at(hn_slice s, size_t i, size_t sz) {
#ifndef HN_UNCHECKED
    if (i >= s.len) hn_oob(i, s.len);
#endif
    return (char*)s.ptr + i * sz;
}

// `s[lo:hi]` on a slice or an array: a view of elements lo to hi-1 of the same memory, nothing is copied.
// Requires lo <= hi <= s.len.
static inline hn_slice hn_sub(hn_slice s, size_t lo, size_t hi, size_t sz) {
    if (hi == HN_END) hi = s.len;
#ifndef HN_UNCHECKED
    if (lo > hi || hi > s.len) hn_oob(lo > hi ? lo : hi, s.len);
#endif
    hn_slice r = {(char*)s.ptr + lo * sz, hi - lo};
    return r;
}

// `s.ptr += n`, `++s.ptr`: moves the view's start by `bytes`, gives the new start; hn_stepp gives the old (`s.ptr++`)
static inline void* hn_step(void** p, ptrdiff_t bytes) { return *p = (char*)*p + bytes; }
static inline void* hn_stepp(void** p, ptrdiff_t bytes) { void* o = *p; *p = (char*)o + bytes; return o; }

// `p[lo:hi]` on a plain C pointer: the same view. A pointer has no length, so only lo <= hi can be checked.
static inline hn_slice hn_subp(void* p, size_t lo, size_t hi, size_t sz) {
#ifndef HN_UNCHECKED
    if (lo > hi) hn_oob(lo, hi);
#endif
    hn_slice r = {(char*)p + lo * sz, hi - lo};
    return r;
}
