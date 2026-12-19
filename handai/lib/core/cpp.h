// core/cpp.h: only for programs with C++ in them.
// C spellings C++ writes differently, plus the scope guard used for `defer` and owned<T> so they
// also run when an exception unwinds. Templates only, guards inline away.
#define _Bool bool
#define _Static_assert static_assert
#define _Alignof alignof
#define _Alignas alignas
#define _Thread_local thread_local
#define _Noreturn [[noreturn]]
#define restrict __restrict

template <class F> struct hn_scope {
    F f;
    ~hn_scope() noexcept(false) { f(); }
};
template <class F> hn_scope(F) -> hn_scope<F>;
// Ownership leaves a variable (moved, returned): its guard finds nothing to release.
template <class T> inline T* hn_take(T*& p) {
    T* r = p;
    p = nullptr;
    return r;
}
