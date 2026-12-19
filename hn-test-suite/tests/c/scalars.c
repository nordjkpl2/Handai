#include <stdio.h>
int main(void) { char c = 'a'; signed char sc = -3; unsigned char uc = 200; short sh = 7; unsigned short us = 9; long l = 5; long int li = 6; unsigned long ul = 7; long long ll = 1LL << 40; unsigned u = 3; float f = 1.5f; double d = 2.25; long double ld = 1.0L; _Bool b = 2;
 printf("%c %d %d %d %d %ld %ld %lu %lld %u %g %g %d %d\n", c, sc, uc, sh, us, l, li, ul, ll, u, f, d, (int)ld, b); return 0; }
