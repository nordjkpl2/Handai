#include <stdio.h>
#include <stdbool.h>
static bool even(int x) { return x % 2 == 0; }
int main(void) { bool b = true; if (even(3)) b = false; printf("%d %d\n", b, even(4)); return 0; }
