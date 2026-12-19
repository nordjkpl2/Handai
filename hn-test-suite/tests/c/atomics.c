#include <stdio.h>
#include <stdatomic.h>
static _Atomic int counter;
static _Thread_local int per_thread;
int main(void) {
    atomic_int x = 0;
    atomic_fetch_add(&x, 2);
    atomic_fetch_add(&counter, 3);
    per_thread = 1;
    printf("%d %d %d\n", atomic_load(&x), (int)counter, per_thread);
    return 0;
}
