#include <stdio.h>
#include <time.h>
#include <setjmp.h>
int main(void) { static time_t t = 0; time_t *pt = &t; clock_t c = 0; jmp_buf j; if (!setjmp(j)) { *pt = 5; longjmp(j, 1); } printf("%d %d\n", (int)t, (int)c); return 0; }
