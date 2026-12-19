#include <stdio.h>
static int g = 3; extern int h; int h = 4; volatile int v = 5;
static int next(void) { static int n; return ++n; }
static int sum(const int *restrict a, int n) { int s = 0; while (n) s += a[--n]; return s; }
int main(void) { const int k = 2; int a[2] = {k, g}; next(); printf("%d %d %d %d\n", next(), h, v, sum(a, 2)); return 0; }
