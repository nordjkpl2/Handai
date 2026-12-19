#include <stdio.h>
typedef unsigned int u32; typedef int Vec3[3]; typedef int *IP; typedef struct P { int x; } *PP;
int main(void) { u32 a = 4; Vec3 v = {1,2,3}; int n = 5; IP p = &n; struct P s = {6}; PP q = &s; int m = *p; int k = q->x; printf("%u %d %d %d\n", a, v[2], m, k); return 0; }
