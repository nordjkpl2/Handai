#include <stdio.h>
_Static_assert(sizeof(int) == 4, "int");
int main(void) { _Static_assert(1, "ok"); printf("1\n"); return 0; }
