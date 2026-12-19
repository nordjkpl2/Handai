#include <stdio.h>
#include "lib.hn"
// same name as lib.hn's own `total`: it must stay inside lib.hn's object
int total(void) { return 0; }
int main(void) { int xs[] = {1,2,3,4}; struct Pt p = hdn_mid((struct Pt){0,0}, (struct Pt){4,6});
  printf("%d %lld %d %d\n", hdn_add(2,3), hdn_sum(xs,4), p.x, p.y); return total(); }
