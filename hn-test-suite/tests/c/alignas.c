#include <stdio.h>
#include <stdalign.h>
int main(void) { _Alignas(64) char b[64]; printf("%d\n", (int)((unsigned long long)b % 64)); return 0; }
