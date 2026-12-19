#include <stdio.h>
int main(void) {
#ifdef NOPE
    int a = 1;
#else
    int a = 2;
#endif
#if 0
    garbage '
#endif
    printf("%d\n", a);
    return 0;
}
