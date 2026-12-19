/* Test only, injected with `-include`: counts malloc/free. hn itself puts no such code in a program. */
#include <stdio.h>
#include <stdlib.h>
static long long leak_live;
static int leak_registered;
static void leak_report(void) { fprintf(stderr, "leak: %lld\n", leak_live); }
static inline void* leak_malloc(size_t n) {
    if (!leak_registered) { leak_registered = 1; atexit(leak_report); }
    leak_live++;
    return malloc(n);
}
static inline void leak_free(void* p) {
    if (p) leak_live--;
    free(p);
}
#define malloc(n) leak_malloc(n)
#define free(p) leak_free(p)
