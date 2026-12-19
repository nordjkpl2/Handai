#include <stdio.h>
#include "local_header.h"
int main(void) {
    Vec2 v = {1.0f, 2.0f};
    Vec2 *pv = &v;
    void *raw = pv;
    Vec2 *back = (Vec2 *)raw;
    u32 n = (u32)3;
    printf("%.1f %.1f %u %d\n", back->x, vec_len2(v), n, (int)sizeof(Vec2));
    return 0;
}
