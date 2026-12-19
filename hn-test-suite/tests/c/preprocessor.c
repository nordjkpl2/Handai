#include <stdio.h>
#include <assert.h>
#define SQ(x) ((x) * (x))
#define STR(x) #x
#define XSTR(x) STR(x)
#define LOG(fmt, ...) printf(fmt "\n", __VA_ARGS__)
#define SWAP(t, a, b) do { t tmp = (a); (a) = (b); (b) = tmp; } while (0)
#define FIELDS \
    int a; \
    int b;
#define MAX_N 4
struct S { FIELDS };
#define DECLARE(name) static int name(void) { return __LINE__ > 0; }
DECLARE(gen)
int main(void) {
    int value = 3, y = 4;
    struct S s = {1, 2};
    SWAP(int, value, y);
    assert(value == 4);
    LOG("%d %d %d", SQ(value), y, s.a + s.b);
    printf("%s %s %d %d\n", STR(hello), XSTR(MAX_N), gen(), MAX_N);
    return 0;
}
