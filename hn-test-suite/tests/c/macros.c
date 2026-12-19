#include <stdio.h>
#define N 4
#define SQ(x) ((x) * (x))
#define NAME "hn"
int main(void) { int a[N] = {0}; a[N - 1] = SQ(3); printf("%s %d\n", NAME, a[3]); return 0; }
