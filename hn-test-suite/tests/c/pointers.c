#include <stdio.h>
static void swap(int *a, int *b) { int t = *a; *a = *b; *b = t; }
int main(void) { int a[4] = {1, 2, 3, 4}; int *p = a, **pp = &p; swap(&a[0], a + 3); p++; printf("%d %d %d %d %d\n", a[0], *p, **pp, (int)(&a[3] - p), p[1]); const char *const names[] = {"x", "y"}; printf("%s\n", names[1]); return 0; }
