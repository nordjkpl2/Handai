#include <stdio.h>
struct F { unsigned a : 3; unsigned : 2; unsigned b : 5; };
int main(void) { struct F f = {7, 9}; f.a++; printf("%u %u %d\n", f.a, f.b, (int)sizeof f); return 0; }
