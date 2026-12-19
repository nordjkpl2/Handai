#include <stdio.h>
typedef struct Node Node;
struct Node { int v; Node *next; };
int main(void) { Node b = {2, 0}, a = {1, &b}; for (Node *n = &a; n; n = n->next) printf("%d", n->v); printf("\n"); return 0; }
