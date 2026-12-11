/* SPDX-License-Identifier: GPL-3.0-only
 * The common filter and envelope: what the stored values mean. Shared by the engine and the screens. */
#ifndef PL_ENV_H
#define PL_ENV_H
#include "pl_math.h"
#include "pl_engine.h"

static inline int env_byte(float t) { return t < 0.0f ? 0 : t > 127.0f ? 127 : (int)(t + 0.5f); }
static inline float vcf_hz(int c) { return 30.0f * pl_exp2f((float)c * (9.06f / 127.0f)); }       /* 30 Hz .. 16 kHz */
static inline int vcf_hz_i(float hz) { return env_byte(pl_log2f(hz / 30.0f) * (127.0f / 9.06f)); }
static inline float vcf_q(int r) { return 0.5f * pl_exp2f((float)r * (4.585f / 127.0f)); }        /* 0.5 .. 12 */
static inline int vcf_q_i(float q) { return env_byte(pl_log2f(q / 0.5f) * (127.0f / 4.585f)); }
static inline float vcf_oct(uint8_t e) { return (float)(int8_t)e * (6.0f / 127.0f); }             /* +-6 octaves */
static inline float env_s(int t) { return 0.005f * pl_exp2f((float)t * (9.64f / 127.0f)); }       /* 5 ms .. 4 s */
static inline int env_s_i(float s) { return env_byte(pl_log2f(s / 0.005f) * (127.0f / 9.64f)); }
static inline float atk_s(int a) { return a ? 0.002f * pl_exp2f((float)a * (9.97f / 127.0f)) : 0.0f; }   /* .. 2 s */
static inline int atk_s_i(float s) { return s < 0.002f ? 0 : env_byte(pl_log2f(s / 0.002f) * (127.0f / 9.97f)); }
/* the steps a note is held for, by its trigger length 1..12 */
static inline float len_steps(int len)
{
    static const float L[12] = {0.25f, 0.4f, 0.55f, 0.7f, 0.85f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f};
    return L[len < 1 ? 5 : len > 12 ? 11 : len - 1];
}
/* what an LXR filter type is here (0 off, 1 low, 2 band, 3 high), and its resonance as a Q */
static inline int lxr_ftype_kind(int t) { static const uint8_t K[8] = {1, 3, 2, 2, 2, 2, 1, 0}; return K[t & 7]; }
static inline float lxr_res_q(int r) { const float v = 1.0f - (float)r * (1.0f / 127.0f); return 0.5f / (v < 0.05f ? 0.05f : v); }
/* an LXR filter's cutoff in Hz (its valueShaper, times its 0.45 of the rate) */
static inline float lxr_cut_hz(int c, float sr)
{
    const float v = (float)c * (1.0f / 127.0f), k = -0.94732f;
    return (1.0f + k) * v / (1.0f + k * v) * 0.45f * sr;
}
#endif
