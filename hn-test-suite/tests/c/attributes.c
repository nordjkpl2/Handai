#include <stdio.h>
__attribute__((noinline)) static int f(void) { return 1; }
struct __attribute__((packed)) S { char c; int i; };
int main(void) { printf("%d %d\n", f(), (int)sizeof(struct S)); return 0; }
