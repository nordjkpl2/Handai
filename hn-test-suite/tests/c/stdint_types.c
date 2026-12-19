#include <stdio.h>
#include <stdint.h>
int main(void) { uint8_t a = 1, b = 2; int d = a - b; uint32_t u = 0xFFFFFFFFu; int64_t i = -5; size_t n = 3; printf("%d %u %lld %d\n", d, u, (long long)i, (int)n); return 0; }
