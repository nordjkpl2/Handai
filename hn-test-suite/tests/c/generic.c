#include <stdio.h>
int main(void) { printf("%d\n", _Generic(1.0, double: 2, default: 3)); return 0; }
