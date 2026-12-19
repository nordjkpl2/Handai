#include <stdio.h>
int main(void) { int s = 0, i = 0; if (s) s = 1; else if (!s) s = 2; while (i < 5) { i++; if (i == 2) continue; if (i == 4) break; s += i; } do s++; while (s < 10); for (;;) break; for (i = 0; i < 3; i++) ; printf("%d %d\n", s, i); return 0; }
