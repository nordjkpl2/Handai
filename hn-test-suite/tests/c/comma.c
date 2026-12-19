#include <stdio.h>
int main(void) { int a, b; for (a = 0, b = 5; a < b; a++, b--) {} int c = (a, b); printf("%d %d %d\n", a, b, c); return 0; }
