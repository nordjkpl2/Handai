#include <stdio.h>
typedef int *IP; typedef struct P { int x; } *PP;
int main(void) { int n = 5; IP p = &n; struct P s = {6}; PP q = &s; printf("%d %d\n", *p + 1, q->x * 2); return 0; }
