// std/sort.h: backs sort / sort_by. HN_SORT(name, T, less) writes `name(T* v, size_t n)`.
// `less` is inline, so no call through a pointer like qsort. In place, O(n log n), not stable.
// Quicksort, branch-free partition, median of 3 (9 when big), skips runs of equal keys, insertion sort
// for small ranges, heapsort if recursion gets too deep, fast path for already sorted/reversed input.
// A broken comparator gives a wrong order, never an out-of-bounds access.
#define HN_SORT(NAME, T, LESS)                                                                                         \
    static inline void NAME##_swap(T *a, T *b) {                                                                       \
        T t = *a;                                                                                                      \
        *a = *b;                                                                                                       \
        *b = t;                                                                                                        \
    }                                                                                                                  \
    static inline void NAME##_three(T *a, T *b, T *c) { /* leaves the median in b */                                   \
        if (LESS(b, a)) NAME##_swap(a, b);                                                                             \
        if (LESS(c, b)) {                                                                                              \
            NAME##_swap(b, c);                                                                                         \
            if (LESS(b, a)) NAME##_swap(a, b);                                                                         \
        }                                                                                                              \
    }                                                                                                                  \
    static void NAME##_heap(T *v, size_t n) {                                                                          \
        for (size_t start = n / 2, end = n; end > 1;) {                                                                \
            if (start) start--;                                                                                        \
            else NAME##_swap(&v[0], &v[--end]);                                                                        \
            for (size_t root = start, child; (child = 2 * root + 1) < end; root = child) {                             \
                if (child + 1 < end && LESS(&v[child], &v[child + 1])) child++;                                        \
                if (!LESS(&v[root], &v[child])) break;                                                                 \
                NAME##_swap(&v[root], &v[child]);                                                                      \
            }                                                                                                          \
        }                                                                                                              \
    }                                                                                                                  \
    /* `before`: the pivot just left of this range, or NULL. Nothing here is smaller than it. */                       \
    static void NAME##_range(T *v, size_t n, int depth, T *before) {                                                   \
        while (n > 24) {                                                                                               \
            if (!depth--) {                                                                                            \
                NAME##_heap(v, n);                                                                                     \
                return;                                                                                                \
            }                                                                                                          \
            const size_t half = n / 2;                                                                                 \
            if (n > 128) {                                                                                             \
                NAME##_three(&v[1], &v[half - 1], &v[n - 3]);                                                          \
                NAME##_three(&v[2], &v[half], &v[n - 2]);                                                              \
                NAME##_three(&v[3], &v[half + 1], &v[n - 1]);                                                          \
                NAME##_three(&v[half - 1], &v[half], &v[half + 1]);                                                    \
            } else {                                                                                                   \
                NAME##_three(&v[0], &v[half], &v[n - 1]);                                                              \
            }                                                                                                          \
            NAME##_swap(&v[0], &v[half]);                                                                              \
            T pivot = v[0];                                                                                            \
            size_t j = 1;                                                                                              \
            const int equal = before && !LESS(before, &pivot); /* the smallest of the range: gather its copies */      \
            if (equal) {                                                                                               \
                for (size_t i = 1; i < n; i++) {                                                                       \
                    T x = v[i];                                                                                        \
                    v[i] = v[j];                                                                                       \
                    v[j] = x;                                                                                          \
                    j += !LESS(&pivot, &x);                                                                            \
                }                                                                                                      \
            } else {                                                                                                   \
                for (size_t i = 1; i < n; i++) {                                                                       \
                    T x = v[i];                                                                                        \
                    v[i] = v[j];                                                                                       \
                    v[j] = x;                                                                                          \
                    j += !!LESS(&x, &pivot);                                                                           \
                }                                                                                                      \
            }                                                                                                          \
            v[0] = v[j - 1];                                                                                           \
            v[j - 1] = pivot;                                                                                          \
            if (equal) {                                                                                               \
                before = &v[j - 1];                                                                                    \
                v += j;                                                                                                \
                n -= j;                                                                                                \
            } else if (j - 1 < n - j) { /* recurse into the smaller side */                                            \
                NAME##_range(v, j - 1, depth, before);                                                                 \
                before = &v[j - 1];                                                                                    \
                v += j;                                                                                                \
                n -= j;                                                                                                \
            } else {                                                                                                   \
                NAME##_range(v + j, n - j, depth, &v[j - 1]);                                                          \
                n = j - 1;                                                                                             \
            }                                                                                                          \
        }                                                                                                              \
        for (size_t i = 1; i < n; i++) {                                                                               \
            T x = v[i];                                                                                                \
            size_t k = i;                                                                                              \
            for (; k && LESS(&x, &v[k - 1]); k--) v[k] = v[k - 1];                                                     \
            v[k] = x;                                                                                                  \
        }                                                                                                              \
    }                                                                                                                  \
    static void NAME(T *v, size_t n) {                                                                                 \
        size_t i = 1;                                                                                                  \
        while (i < n && !LESS(&v[i], &v[i - 1])) i++;                                                                  \
        if (i >= n) return;                                                                                            \
        for (i = 1; i < n && !LESS(&v[i - 1], &v[i]);) i++;                                                            \
        if (i >= n) { /* the whole input goes down: turn it around */                                                  \
            for (size_t a = 0, b = n - 1; a < b; a++, b--) NAME##_swap(&v[a], &v[b]);                                  \
            return;                                                                                                    \
        }                                                                                                              \
        int depth = 0;                                                                                                 \
        for (size_t k = n; k; k >>= 1) depth += 2;                                                                     \
        NAME##_range(v, n, depth, 0);                                                                                  \
    }
