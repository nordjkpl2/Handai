#include <stdio.h>
#include <wchar.h>
#include <wctype.h>

#define API static
#define LOCAL

API int twice(int v) { return v * 2; }
LOCAL int thrice(int v) { return v * 3; }

int main(void) {
    wint_t w = (wint_t) 65;
    wint_t v = w + 1;
    wctype_t kind = wctype("alpha");
    wctype_t *where = &kind;
    switch (v) { case 66: puts("B"); break; default: puts("?"); break; }
    printf("%d %d %d %d\n", (int)v, iswctype(v, *where) != 0, twice(2), thrice(2));
    return 0;
}
