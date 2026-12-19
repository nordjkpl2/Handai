#include <stdio.h>
static int f(int x) { int r = 0; switch (x) { case 1: if (x) { r += 1; case 2: r += 10; } break; } return r; }
int main(void) { printf("%d %d\n", f(1), f(2)); return 0; }
