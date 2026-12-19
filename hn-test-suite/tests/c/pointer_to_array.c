#include <stdio.h>
int main(void) { int m[2][3] = {{1,2,3},{4,5,6}}; int (*row)[3] = m; printf("%d\n", row[1][2]); return 0; }
