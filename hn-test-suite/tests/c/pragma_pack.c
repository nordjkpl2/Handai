#include <stdio.h>
#pragma pack(push, 1)
struct A { char c; int i; };
#pragma pack(pop)
struct B { char c; int i; };
int main(void) { printf("%d %d\n", (int)sizeof(struct A), (int)sizeof(struct B)); return 0; }
