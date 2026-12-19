// core/arena.h: copied in when the program declares an arena.
// `arena a(size)` -> hn_arena_make, freed on every way out of the block. `a.new(v)` copies v in.
// Alloc is align + compare + add. First chunk only on first `new`, chunks double, nothing ever moves
// (pointers stay valid until the arena dies).
#include <stdint.h>
#include <stdlib.h>

typedef struct hn_arena_chunk { struct hn_arena_chunk* next; } hn_arena_chunk;
typedef struct hn_arena { char* cur; char* end; hn_arena_chunk* chunks; size_t size; } hn_arena;

static inline hn_arena hn_arena_make(size_t size) {
    hn_arena a = {0, 0, 0, size ? size : 4096};
    return a;
}

static void* hn_arena_grow(hn_arena* a, size_t n, size_t align) {
    const size_t want = sizeof(hn_arena_chunk) + n + align;
    const size_t size = a->size > want ? a->size : want;
    hn_arena_chunk* c = (hn_arena_chunk*)malloc(size);
#ifndef HN_UNCHECKED
    if (!c) abort();  // out of memory
#endif
    c->next = a->chunks;
    a->chunks = c;
    a->cur = (char*)(c + 1);
    a->end = (char*)c + size;
    a->size = size * 2;
    const uintptr_t p = ((uintptr_t)a->cur + align - 1) & ~(uintptr_t)(align - 1);
    a->cur = (char*)(p + n);
    return (void*)p;
}

// `align` is a power of two (sizeof/alignof of a type).
static inline void* hn_arena_alloc(hn_arena* a, size_t n, size_t align) {
    const uintptr_t p = ((uintptr_t)a->cur + align - 1) & ~(uintptr_t)(align - 1);
    if (!a->cur || p + n > (uintptr_t)a->end) return hn_arena_grow(a, n, align);
    a->cur = (char*)(p + n);
    return (void*)p;
}

static inline void hn_arena_free(hn_arena* a) {
    while (a->chunks) {
        hn_arena_chunk* next = a->chunks->next;
        free(a->chunks);
        a->chunks = next;
    }
}

#ifdef __cplusplus
#include <new>
#include <type_traits>
#include <utility>
template <class T> inline T* hn_arena_new(hn_arena* a, T v) {
    static_assert(std::is_trivially_destructible<T>::value, "an arena never runs destructors: use owned<T>");
    return ::new (hn_arena_alloc(a, sizeof(T), alignof(T))) T(std::move(v));
}
#endif
