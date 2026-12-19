#include <stdio.h>
int main(void) { int x = 0;
#ifdef NOT_DEFINED
 x = 1;
#endif
 printf("%d\n", x); return 0; }
