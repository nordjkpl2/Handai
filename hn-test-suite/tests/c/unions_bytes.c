#include <stdio.h>
#include <stdint.h>
#include <string.h>
union F { float f; uint32_t u; unsigned char b[4]; };
typedef struct { uint8_t tag; union { int i; float f; } as; } Value;
typedef enum { RED, GREEN = 5, BLUE } Color;
int main(void) {
    union F x = { .f = 1.0f };
    uint32_t u; memcpy(&u, &x.f, sizeof u);
    Value v = { .tag = 1, .as.i = 42 };
    Color c = BLUE;
    printf("%08x %08x %d %d %d %zu\n", x.u, u, v.as.i, c, (int)RED, sizeof(union F));
    return 0;
}
