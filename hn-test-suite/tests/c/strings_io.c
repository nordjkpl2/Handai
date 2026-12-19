#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
int cmp(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
int main(void) {
    char s[32] = "hello";
    strcat(s, " world");
    for (char *p = s; *p; ++p) *p = (char)toupper((unsigned char)*p);
    int v[] = {5, 2, 9, 1};
    qsort(v, 4, sizeof v[0], cmp);
    char buf[16]; snprintf(buf, sizeof buf, "%03d|%-4s|", v[0], "x");
    printf("%s %d %d %s %zu\n", s, v[0], v[3], buf, strlen(s));
    return 0;
}
