// cc: -std=gnu2x
#include <complex.h>
#include <stdio.h>

enum Small : unsigned char { SMALL = 3 };

struct Checked {
    int a;
    _Static_assert(sizeof(int) >= 2, "int too small");
    int b;
};

[[maybe_unused]] static int quiet;

static int second_of(int a[static 2]) { return a[1]; }
static int copy_first(int dst[restrict], const int src[restrict 1]) { return dst[0] = src[0]; }

int main(void) {
    constexpr int COUNT = 4;
    int values<:4:> = <% 1, 2, 3, 4 %>;
    int slot[COUNT] = {0};
    auto ratio = 2.5;
    auto *where = &values[1];
    bool flag = true;
    void *nothing = nullptr;
    struct Checked checked = {1, 2};
    double _Complex z = 1.0 + 2.0 * I;
    [[maybe_unused]] int unused = 0;
    printf("%d %d %.1f %d\n", second_of(values), copy_first(slot, values), ratio, *where);
    printf("%d %d %d %d\n", flag, !nothing, checked.b, (int)sizeof(enum Small) + SMALL);
    printf("%.1f %.1f %d\n", creal(z), cimag(z), (int)(sizeof slot / sizeof slot[0]));
    return 0;
}
