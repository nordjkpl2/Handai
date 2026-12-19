#include <stdio.h>
int fact(int n);
static inline int twice(int x) { return 2 * x; }
void nothing(void) { return; }
int fact(int n) { return n <= 1 ? 1 : n * fact(n - 1); }
int main(void) { register int r = 5; nothing(); printf("%d %d\n", fact(r), twice(4)); return 0; }
