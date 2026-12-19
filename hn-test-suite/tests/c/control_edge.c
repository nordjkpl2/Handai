#include <stdio.h>
static void duff(char *to, const char *from, int count) {
    int n = (count + 7) / 8;
    switch (count % 8) {
    case 0: do { *to++ = *from++;
    case 7:      *to++ = *from++;
    case 6:      *to++ = *from++;
    case 5:      *to++ = *from++;
    case 4:      *to++ = *from++;
    case 3:      *to++ = *from++;
    case 2:      *to++ = *from++;
    case 1:      *to++ = *from++;
            } while (--n > 0);
    }
}
int main(void) {
    char out[32] = {0};
    duff(out, "abcdefghijklm", 13);
    int i = 0;
    while (1) { if (++i > 3) break; if (i == 2) continue; else if (i == 3) { printf("three "); } }
    for (;;) break;
    if (i) if (i > 10) puts("no"); else puts("dangling else");
    int x = i > 0 ? i > 2 ? 3 : 2 : 1;
    printf("%s %d %d\n", out, x, (i += 2, i));
    return 0;
}
