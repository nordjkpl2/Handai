#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <errno.h>
int main(void) { int m = INT_MAX; errno = 0; printf("%d %d %d\n", m > 0, errno, EOF); return EXIT_SUCCESS; }
