#include <stdio.h>
static int one(void) { return 1; }
static int (*get(void))(void) { return one; }
int main(void) { printf("%d\n", get()()); return 0; }
