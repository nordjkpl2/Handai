#include <stdio.h>
#ifdef _WIN32
#define OS 1
#else
#define OS 2
#endif
int main(void) { printf("%d\n", OS > 0); return 0; }
