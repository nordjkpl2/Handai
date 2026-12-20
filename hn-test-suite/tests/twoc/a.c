// T is a type here and a variable in b.c: the parser must forget a file's typedefs before reading the next one
typedef int T;
int f(void) { T x = 2; return x; }
