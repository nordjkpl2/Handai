#include <stdio.h>
#include <string.h>
int main(void) { int m[2][3] = {{1,2,3},{4,5,6}}; char s[] = "hello"; char t[8]; strcpy(t, s); int a[] = {[2] = 5, [0] = 1}; printf("%d %s %d %d %d\n", m[1][1], t, (int)sizeof s, (int)(sizeof a / sizeof a[0]), a[2] + a[1]); return 0; }
