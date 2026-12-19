#include <stdio.h>
int f(int x) {
    [[maybe_unused]] int unused = 0;
    if (x > 0) [[clang::likely]] return 1;
    [[clang::unlikely]] return 0;
}
int main(void) { printf("%d %d\n", f(2), f(-1)); return 0; }
