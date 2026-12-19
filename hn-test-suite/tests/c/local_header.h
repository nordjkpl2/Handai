#include <stdint.h>
typedef struct { float x, y; } Vec2;
typedef uint32_t u32;
static inline float vec_len2(Vec2 v) { return v.x * v.x + v.y * v.y; }
