#include <stdio.h>
static int f(int x) { int r = 0; switch (x) { case 0: r += 1; case 1: r += 10; break; case 'a': { int y = 5; r = y; break; } default: r = -1; } return r; }
int main(void) { printf("%d %d %d %d\n", f(0), f(1), f('a'), f(9)); return 0; }
