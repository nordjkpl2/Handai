// cc: -std=gnu2x
#include <inttypes.h>
#include <stdio.h>

#define N 1
static int first = N;
static int get_first(void) { return N; }
#undef N
#define N 2
static int second = N;
static int get_second(void) { return N; }

#define T int
static T square_i(T v) { return v * v; }
#undef T
#define T double
static T square_d(T v) { return v * v; }
#undef T

#define COLORS X(red) X(green) X(blue)
enum Color {
#define X(name) name,
    COLORS
#undef X
    COLOR_COUNT
};

#define FUNCTION(name, value) static int name(void)
FUNCTION(seven, 7) { return 7; }

#define EACH(i, n) for (int i = 0; i < (n); i++)
#define VERSION "1.2"

#ifdef NOT_DEFINED_ANYWHERE
static int other_platform(void) { return missing_symbol + missing_call(); }
#endif

int main(void) {
    int sum = 0;
    EACH(i, 5) { sum += i; }
    uint64_t big = 1'000'000;
    printf("v" VERSION " %" PRIu64 " %d\n", big, sum);
    printf("%d %d %d %d\n", first, get_first(), second, get_second());
    printf("%d %.2f\n", square_i(3), square_d(1.5));
    printf("%d %d\n", (int)COLOR_COUNT, seven());
    return 0;
}
