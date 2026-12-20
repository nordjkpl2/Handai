int printf(const char *, ...);
int f(void);
int T[1];
int main(void) {
    T[0] = 12;  // with T left over from a.c as a type, hn reads this line as a declaration and stops
    printf("%d\n", T[0] + f());
    return 0;
}
