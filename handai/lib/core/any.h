// core/any.h: copied in when `{}` gets a value whose type we couldn't figure out (macro, unreadable header).
// _Generic (or an overload in C++) picks the format. Costs one snprintf to a stack buffer;
// give the value a type and it goes away.
#include <stdio.h>

#define HN_ANY_FN(NAME, T, FMT, CAST)                                                                                  \
    static inline const char *NAME(char *b, T v) {                                                                     \
        snprintf(b, 48, FMT, (CAST)v);                                                                                 \
        return b;                                                                                                      \
    }
HN_ANY_FN(hn_any_c, char, "%c", int)
HN_ANY_FN(hn_any_i, long long, "%lld", long long)
HN_ANY_FN(hn_any_u, unsigned long long, "%llu", unsigned long long)
HN_ANY_FN(hn_any_d, double, "%g", double)
HN_ANY_FN(hn_any_l, long double, "%Lg", long double)
HN_ANY_FN(hn_any_p, const void *, "%p", const void *)
static inline const char *hn_any_s(char *b, const char *v) {
    (void)b;
    return v;
}

#ifdef __cplusplus
static inline const char *hn_any(char *b, char v) { return hn_any_c(b, v); }
static inline const char *hn_any(char *b, bool v) { return hn_any_i(b, v); }
static inline const char *hn_any(char *b, signed char v) { return hn_any_i(b, v); }
static inline const char *hn_any(char *b, short v) { return hn_any_i(b, v); }
static inline const char *hn_any(char *b, int v) { return hn_any_i(b, v); }
static inline const char *hn_any(char *b, long v) { return hn_any_i(b, v); }
static inline const char *hn_any(char *b, long long v) { return hn_any_i(b, v); }
static inline const char *hn_any(char *b, unsigned char v) { return hn_any_u(b, v); }
static inline const char *hn_any(char *b, unsigned short v) { return hn_any_u(b, v); }
static inline const char *hn_any(char *b, unsigned v) { return hn_any_u(b, v); }
static inline const char *hn_any(char *b, unsigned long v) { return hn_any_u(b, v); }
static inline const char *hn_any(char *b, unsigned long long v) { return hn_any_u(b, v); }
static inline const char *hn_any(char *b, float v) { return hn_any_d(b, v); }
static inline const char *hn_any(char *b, double v) { return hn_any_d(b, v); }
static inline const char *hn_any(char *b, long double v) { return hn_any_l(b, v); }
static inline const char *hn_any(char *b, const char *v) { return hn_any_s(b, v); }
static inline const char *hn_any(char *b, const void *v) { return hn_any_p(b, v); }
template <class T> static inline auto hn_any(char *b, const T &v) -> decltype(v.c_str()) {  // std::string
    (void)b;
    return v.c_str();
}
struct hn_any_buffer { char text[48]; };
#define HN_ANY(x) hn_any(hn_any_buffer().text, (x))
#else
#define HN_ANY(x)                                                                                                      \
    _Generic((x),                                                                                                      \
        char: hn_any_c,                                                                                                \
        _Bool: hn_any_i,                                                                                               \
        signed char: hn_any_i,                                                                                         \
        short: hn_any_i,                                                                                               \
        int: hn_any_i,                                                                                                 \
        long: hn_any_i,                                                                                                \
        long long: hn_any_i,                                                                                           \
        unsigned char: hn_any_u,                                                                                       \
        unsigned short: hn_any_u,                                                                                      \
        unsigned: hn_any_u,                                                                                            \
        unsigned long: hn_any_u,                                                                                       \
        unsigned long long: hn_any_u,                                                                                  \
        float: hn_any_d,                                                                                               \
        double: hn_any_d,                                                                                              \
        long double: hn_any_l,                                                                                         \
        char *: hn_any_s,                                                                                              \
        const char *: hn_any_s,                                                                                        \
        default: hn_any_p)((char[48]){0}, (x))
#endif
