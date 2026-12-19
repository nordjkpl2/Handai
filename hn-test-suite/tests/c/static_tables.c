#include <stdio.h>
static int add(int a, int b) { return a + b; }
static int sub(int a, int b) { return a - b; }
static const struct { const char *name; int (*fn)(int, int); } ops[] = { {"add", add}, {"sub", sub} };
typedef int (*binop)(int, int);
static binop table[2] = { add, sub };
static const char *const names[] = { "a", "b" };
int main(void) {
    for (unsigned i = 0; i < sizeof ops / sizeof *ops; i++) printf("%s %d %d %s\n", ops[i].name, ops[i].fn(5, 3), table[i](1, 1), names[i]);
    printf("%d\n", ((int (*)(int, int))table[0])(4, 4));
    return 0;
}
