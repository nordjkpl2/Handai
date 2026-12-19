#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <wchar.h>
int main(void) {
    void *p = malloc(64);
    wchar_t *w = (wchar_t *)p;
    struct tm *t = (struct tm *)p;
    w[0] = 0; (void)t;
    time_t now = (time_t)5;
    printf("%d %d\n", (int)now, (int)sizeof(wchar_t) > 0);
    free(p);
    return 0;
}
