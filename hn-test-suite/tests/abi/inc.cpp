#include <cstdio>
#include "lib.hn"
static_assert(noexcept(hdn_add(1,2)), "exports are noexcept in C++");
int main() { int xs[] = {1,2,3,4}; Pt p = hdn_mid({0,0}, {4,6});
  std::printf("%d %lld %d %d\n", hdn_add(2,3), hdn_sum(xs,4), p.x, p.y); }
