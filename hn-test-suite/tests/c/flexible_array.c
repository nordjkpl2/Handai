#include <stdio.h>
#include <stdlib.h>
struct S { int n; int d[]; };
int main(void) { struct S *s = malloc(sizeof *s + 3 * sizeof(int)); s->n = 3; s->d[2] = 8; printf("%d %d\n", s->n, s->d[2]); free(s); return 0; }
