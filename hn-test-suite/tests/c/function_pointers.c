#include <stdio.h>
typedef int (*Op)(int, int);
static int add(int a, int b) { return a + b; }
static int mul(int a, int b) { return a * b; }
static int run(int (*f)(int, int)) { return f(3, 4); }
int main(void) { Op ops[2] = {add, mul}; printf("%d %d %d\n", ops[0](1, 2), run(ops[1]), (*add)(2, 2)); return 0; }
