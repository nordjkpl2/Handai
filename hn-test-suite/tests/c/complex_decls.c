#include <stdio.h>
static int one(void) { return 1; }
static int (*arr_of_fn[3])(void) = { one, one, one };
static void apply(int (*fns[])(void), int n) { for (int i = 0; i < n; i++) printf("%d", fns[i]()); puts(""); }
typedef struct Node Node;
struct Node { Node *left, *right; int key; };
typedef unsigned char byte, *byte_ptr;
static void walk(const Node *n) { if (!n) return; walk(n->left); printf("%d ", n->key); walk(n->right); }
int main(void) {
    apply(arr_of_fn, 3);
    Node a = {0, 0, 1}, c = {0, 0, 3}, b = {&a, &c, 2};
    walk(&b); puts("");
    byte x = 200; byte_ptr px = &x;
    int matrix[2][3] = {{1, 2, 3}, {4, 5, 6}};
    int (*row)[3] = matrix + 1;
    long unsigned int lu = 5; unsigned u = 7; signed char sc = -1; short int si = 2; long double ld = 1.5L;
    printf("%d %d %lu %u %d %d %.1Lf\n", *px, (*row)[2], lu, u, sc, si, ld);
    return 0;
}
