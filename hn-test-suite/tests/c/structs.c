#include <stdio.h>
struct P { int x, y; };
typedef struct { struct P a, b; } R;
static struct P mk(int x) { struct P p = {x, x + 1}; return p; }
int main(void) { R r = {mk(1), {.y = 9}}; struct P *q = &r.a; q->x += 10; struct P z = (struct P){.x = 3}; printf("%d %d %d %d\n", r.a.x, r.b.y, z.x, (int)sizeof(R)); return 0; }
