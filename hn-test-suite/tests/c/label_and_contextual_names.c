#include <stdio.h>
int main(void) { int mut = 1, take = 2, owned = 3, string = 4, vec = 5, using = 6; if (owned < take) mut = 9; printf("%d\n", mut + take + owned + string + vec + using); return 0; }
