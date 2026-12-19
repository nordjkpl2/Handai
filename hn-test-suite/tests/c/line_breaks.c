// Expressions that go on over several lines, and pointers moved by `+=`.
#include <stdio.h>
#include <string.h>

typedef unsigned char BYTE;

static int both(const BYTE* p, const BYTE* q) {
    return (*(const BYTE*)p == *(const BYTE*)q)
        && (*(p + 1) == *(q + 1))
        || (p == q);
}

static unsigned wide(const BYTE* p) {
    return ((unsigned)p[0]) | ((unsigned)p[1] << 8)
        | ((unsigned)p[2] << 16);
}

static int pick(int n) {
    int x = (n)
        ? n * 2
        : 0;
    int y = (x + 1 - 2 * 3)
        / (1)
        % 4;
    int z
        = (y)
        < 100;
    return (x + y + z)
        << 0;
}

int main(void) {
    const char* s = "abcdefgh";
    const char* p = s;
    unsigned n = 3;
    size_t m = 2;
    p += n;
    p += m;
    p -= n;
    const char** pp = &p;
    *pp += strlen("a");
    const BYTE* a = (const BYTE*)"abc";
    printf("%s %d %u %d\n", p, both(a, a), wide(a), pick(4));
    return 0;
}
