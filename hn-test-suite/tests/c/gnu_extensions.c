#include <stdio.h>

typedef int v4 __attribute__((vector_size(16)));

static int classify(int x) {
    switch (x) {
    case 1 ... 5: return 1;
    case 10: return 2;
    default: return 0;
    }
}

static int interpret(const char *code) {
    static void *table[] = { &&inc, &&dbl, &&end };
    int acc = 0;
    goto *table[*code++ - '0'];
inc:
    acc++;
    goto *table[*code++ - '0'];
dbl:
    acc *= 2;
    goto *table[*code++ - '0'];
end:
    return acc;
}

int main(void) {
    int a = ({ int b = 2; b * 3; });
    __typeof__(a) c = a + 1;
    typeof(c) *pc = &c;
    int d = 0 ?: 5;
    int r[8] = { [2 ... 4] = 1 };
    v4 x = { 1, 2, 3, 4 };
    v4 y = x + x;
    unsigned __int128 big = 3;
    big = big * big;
    printf("%d %d %d %d %d\n", a, c, *pc, d, r[2] + r[4] + r[5]);
    printf("%d %d %d %d\n", classify(3), classify(10), classify(7), interpret("0102"));
    printf("%d %d %d\n", y[3], (int)big, 0b101);
    return 0;
}
