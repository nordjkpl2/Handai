#include <stdio.h>
#include <stddef.h>
struct S { char c; double d; };
int main(void) { int x = 0; printf("%d %d %d %d\n", (int)sizeof(int), (int)sizeof x, (int)offsetof(struct S, d), (int)(double)7 / 2); void *p = &x; *(int *)p = 3; printf("%d\n", x); return 0; }
