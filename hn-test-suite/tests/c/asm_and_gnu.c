#include <stdio.h>
__extension__ typedef unsigned long long big_t;
static __inline__ int twice(int x) { return x * 2; }
static __thread int tls = 3;
_Noreturn static void die(void);
static void die(void) { for (;;) {} }
int unused_attr __attribute__((unused));
void trap(void) __attribute__((noreturn));
int main(void) {
    int x = 1;
    __asm__ volatile("" : : "r"(x) : "memory");
    asm("nop");
    big_t b = 5;
    int * __restrict q = &x;
    if (x > 100) die();
    printf("%d %d %llu\n", twice(*q), tls, b);
    return 0;
}
