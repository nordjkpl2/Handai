#include <stdio.h>
static int add(int, int);
static int add(int a, int b) { return a + b; }
unsigned long int big(void) { return 1ul << 20; }
static void noargs() { puts("noargs"); }
int main(int argc, char *argv[]) {
    (void)argc; (void)argv;
    noargs();
    auto int local = 1;
    register unsigned r = 2;
    printf("%d %lu %d %u\n", add(1, 2), big(), local, r);
    return 0;
}
