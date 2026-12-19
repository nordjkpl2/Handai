#include <stdio.h>
struct V { int tag; union { int i; float f; }; struct { int a, b; }; };
int main(void) { struct V v = {1}; v.i = 5; v.b = 7; printf("%d %d %d\n", v.tag, v.i, v.b); return 0; }
