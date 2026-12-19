#include <stdio.h>
int main(void) { int a = 7, b = 3; a += 1; a -= 1; a *= 2; a /= 2; a %= 5; a <<= 2; a >>= 1; a &= 7; a |= 8; a ^= 1; printf("%d %d %d %d %d %d\n", a, ~b, !b, -b, a > b && b, a < b || !a); a++; ++a; b--; --b; printf("%d %d\n", a, b); return 0; }
