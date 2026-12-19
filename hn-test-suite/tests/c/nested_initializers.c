#include <stdio.h>
struct P { int x, y; };
int main(void) { struct P a[2] = {{1, 2}, {.y = 4}}; struct P b[] = {[1].x = 3}; printf("%d %d %d\n", a[1].y, a[0].x, b[1].x); return 0; }
