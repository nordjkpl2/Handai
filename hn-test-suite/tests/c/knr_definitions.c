// cc: -std=gnu17 -Wno-implicit-int
// K&R definitions: arguments arrive promoted (float as double, char/short as int).
#include <stdio.h>

int add(a, b)
    int a;
    int b;
{
    return a + b;
}

static double half(x, c, s)
    float x;
    char c;
    unsigned short s;
{
    printf("%d %d %d %c\n", (int)sizeof x, (int)sizeof c, (int)sizeof s, c);
    return x / 2;
}

int implicit(a, p)
    char *p;
{
    return a + p[0];
}

static int sum(v, n)
    int v[];
    int n;
{
    int i, t = 0;
    for (i = 0; i < n; i++) t += v[i];
    return t;
}

int later();  /* arguments not declared here */

int main(void) {
    int v[3] = {1, 2, 3};
    printf("%d\n", add(2, 3));
    printf("%.2f\n", half(5.0f, 'x', 7));
    printf("%d\n", implicit(1, "a"));
    printf("%d %d\n", sum(v, 3), later(4, 5));
    return 0;
}

int later(int a, int b) { return a * b; }
