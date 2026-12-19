#include <stdio.h>
int main(void) { printf("%d %d %u %lu %llu %g %g\n", 0x1F, 017, 5u, 5ul, 5ull, 1e3, .5); printf("a\tb\\ \x41 \101 '%c'\n", '\''); return 0; }
