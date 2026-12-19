#include <stdio.h>
#define LEVEL 2
#ifdef _WIN32
static const char *os(void) { return "win"; }
#else
static const char *os(void) { return "unix"; }
#endif
#if LEVEL > 1
struct Cfg { int a; int b; };
static int sum(struct Cfg c) { return c.a + c.b; }
# ifdef NOPE
int never_here(void) { return 0; }
# endif
#elif LEVEL == 1
struct Cfg { int a; };
static int sum(struct Cfg c) { return c.a; }
#endif
#ifndef VALUE
#define VALUE 10
int global_v = VALUE;
#endif
#if 0
this is not C at all ' " {
#endif
int main(void) { struct Cfg c = {1, 2}; printf("%d %d %d\n", sum(c), global_v, os()[0] != 0); return 0; }
