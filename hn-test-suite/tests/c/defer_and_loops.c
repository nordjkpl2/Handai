// cc: -std=gnu2y -fdefer-ts
// C2y: defer and break/continue with a loop name. The C compiler is the reference.
#include <stdio.h>
#include <stddefer.h>

static int trace;
static void note(int n) { trace = trace * 10 + n; }

static int order(void) {
    defer note(1);
    defer note(2);
    {
        defer note(3);
        note(4);
    }
    note(5);
    return trace;  // the value is read before the deferred calls run
}

static int early(int stop) {
    int v = 10;
    defer v = 0;
    defer { printf("leaving with stop=%d\n", stop); }
    if (stop == 1) return v + 1;
    if (stop == 2) {
        defer puts("inner");
        return v + 2;
    }
    return v;
}

static void loops(void) {
    for (int i = 0; i < 4; i++) {
        defer printf("end of %d\n", i);
        if (i == 1) continue;
        if (i == 2) break;
        printf("body %d\n", i);
    }
}

static void named(void) {
    outer:
    for (int i = 0; i < 5; i++) {
        defer printf("outer %d\n", i);
        inner:
        for (int j = 0; j < 5; j++) {
            defer printf("  inner %d %d\n", i, j);
            if (j == 1) continue inner;
            if (j == 2) continue outer;
            if (i == 2) break outer;
        }
    }
    int n = 0;
    again:
    while (n < 10) {
        n++;
        pick:
        switch (n) {
            case 1: continue again;
            case 2: break pick;
            case 3: break;
            case 4: { defer puts("left case 4"); break again; }
        }
        printf("after switch %d\n", n);
    }
    int k = 0;
    spin:
    do {
        for (;;) {
            if (++k < 3) continue spin;
            break spin;
        }
    } while (k < 100);
    printf("k=%d\n", k);
}

int main(void) {
    const int seen = order();
    printf("%d %d\n", seen, trace);
    for (int s = 0; s < 3; s++) printf("%d\n", early(s));
    loops();
    named();
    return 0;
}
