// cc: -std=gnu2x
#include <stdio.h>

#define A 1
#ifdef B
static int first = 1;
#elifdef A
static int first = 2;
#else
static int first = 3;
#endif

#ifndef A
static int second = 1;
#elifndef B
static int second = 2;
#endif

#if 0
this is not C (
#elifdef A
static int third = 3;
#endif

static const unsigned char blob[] = {
#embed "local_header.h" limit(3)
};

static const int table[] = {
    1,
#ifdef NOT_DEFINED
    2,
#endif
    3
};

int main(void) {
    const int fixed = 4;
    typeof_unqual(fixed) free_copy = fixed;
    typeof_unqual(const int) other = 5;
    free_copy += 1;
    other += 1;
    _BitInt(37) wide = 5wb;
    unsigned _BitInt(3) narrow = 7uwb;
    unsigned _BitInt(8) byte = 200;
    wide += 1;
    narrow += 1;
    int sum = byte + 100;
    printf("%d %d %d\n", first, second, third);
    printf("%d %d\n", free_copy, other);
    printf("%d %d %d\n", (int)wide, (int)narrow, sum);
    printf("%d %d %d\n", (int)sizeof blob, (int)(sizeof table / sizeof table[0]), table[1]);
    printf("%d %d %d\n", _Generic(int, int: 1, default: 0), 0b101, 0o17);
    return 0;
}
