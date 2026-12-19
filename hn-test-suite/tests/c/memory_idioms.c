#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct Node { int v; struct Node *next; };
static struct Node *head;
static void push(int v) { struct Node *n = malloc(sizeof *n); if (!n) exit(1); n->v = v; n->next = head; head = n; }
static char *dup2x(const char *s) { char *r = malloc(strlen(s) * 2 + 1); if (r == NULL) return NULL; strcpy(r, s); strcat(r, s); return r; }
static void destroy(char *p) { free(p); }
static int *grow(int *v, int n) { int *w = realloc(v, n * sizeof *w); return w ? w : v; }
int main(void) {
    for (int i = 0; i < 5; i++) push(i);
    int sum = 0;
    while (head) { struct Node *n = head; head = n->next; sum += n->v; free(n); }
    char *d = dup2x("ab"); puts(d); destroy(d);
    int *v = NULL; int cap = 0;
    for (int i = 0; i < 10; i++) { if (i == cap) { cap = cap ? cap * 2 : 4; v = grow(v, cap); } v[i] = i; }
    printf("%d %d\n", sum, v[9]);
    free(v);
    char *p = malloc(8); free(p); p = NULL;
    p = malloc(4); if (p) { p[0] = 'x'; p[1] = 0; puts(p); } free(p);
    char *q = malloc(4); char *alias = q; free(alias);
    return 0;
}
