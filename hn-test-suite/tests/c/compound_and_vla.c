#include <stdio.h>
struct P { int x, y; };
static int sum(const int *v, int n) { int s = 0; while (n--) s += *v++; return s; }
static void show(struct P p) { printf("%d,%d ", p.x, p.y); }
static void fill(int n, int m[n][n]) { for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) m[i][j] = i * j; }
int main(int argc, char **argv) {
    (void)argv;
    int n = argc + 3;
    int vla[n];
    for (int i = 0; i < n; i++) vla[i] = i;
    show((struct P){3, 4});
    show((struct P){ .y = 9 });
    printf("%d %d ", sum((int[]){1, 2, 3}, 3), sum(vla, n));
    int grid[n][n]; fill(n, grid);
    struct P *pp = &(struct P){5, 6};
    printf("%d %d %zu\n", grid[3][3], pp->y, sizeof vla / sizeof *vla);
    return 0;
}
