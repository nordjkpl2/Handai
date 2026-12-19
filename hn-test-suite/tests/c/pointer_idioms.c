#include <stdio.h>
static int global_value = 7;
static int *current;
static int *pick(int *a, int *b) { return *a > *b ? a : b; }
static const char *skip(const char *s) { while (*s == ' ') s++; return s; }
int main(void) {
    int x = 3, y = 4;
    current = &x;
    printf("%d\n", *current);
    current = &global_value;
    printf("%d %d\n", *pick(&x, &y), *current);
    int *p;
    { int tmp = 1; p = &tmp; printf("%d\n", *p); }
    p = &y;
    printf("%d %s\n", *p, skip("   hi"));
    return 0;
}
