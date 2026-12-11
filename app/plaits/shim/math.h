/* PlayLoop: the two functions Plaits needs (no libm on the FM-1) */
#pragma once
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
static inline float fabsf(float x) { return __builtin_fabsf(x); }
static inline float sqrtf(float x)
{
    union { float f; unsigned u; } v;
    if (!(x > 0.0f)) return 0.0f;
    v.f = x; v.u = (v.u >> 1) + 0x1fbd1df5u;
    v.f = 0.5f * (v.f + x / v.f);
    v.f = 0.5f * (v.f + x / v.f);
    return 0.5f * (v.f + x / v.f);
}
static inline float sinf(float x)              /* to 4e-6: filter set-up */
{
    float x2;
    x -= 6.2831853f * (float)(int)(x * 0.15915494f + (x < 0.0f ? -0.5f : 0.5f));
    if (x > 1.5707963f) x = 3.1415927f - x;
    else if (x < -1.5707963f) x = -3.1415927f - x;
    x2 = x * x;
    return x * (1.0f + x2 * (-0.16666667f + x2 * (0.0083333333f + x2 * (-0.00019841270f + x2 * 0.0000027557319f))));
}
static inline float cosf(float x) { return sinf(x + 1.5707963f); }
static inline float tanf(float x) { return sinf(x) / cosf(x); }
