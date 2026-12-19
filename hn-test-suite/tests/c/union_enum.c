#include <stdio.h>
union U { int i; unsigned char b[4]; };
enum C { R, G = 5, B };
typedef enum { ON, OFF } S;
int main(void) { union U u; u.i = 0x01020304; enum C c = B; S s = OFF; printf("%d %d %d %d\n", u.b[0], c, s, R + G); return 0; }
