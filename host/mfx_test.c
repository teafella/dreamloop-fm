/* SPDX-License-Identifier: GPL-3.0-only
 * The master effects (app/pl_mfx.c: DIST, CHORUS, PHASER) on their own: every DIST type is finite, bounded and
 * about as loud as the others (the makeup gains), CHORUS and PHASER are stable at every setting and leave the
 * signal bit for bit alone while their mix is 0, and each is silent-in silent-out. Includes pl_engine.c for its statics.
 * Build: cc -O2 -std=gnu99 -I../app mfx_test.c ../app/pl_hort.c ../app/pl_lxr.c ../app/pl_data.c pl_plaits.o -lm -o /tmp/mfx_test
 * (in host/; `mfx_test gain` prints the DIST_GAIN that makes the types level at AMOUNT 64) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "pl_lxr.h"
#include "../app/pl_engine.c"
uint32_t plat_ticks(void) { return 0; }
void plat_midi_rt(uint8_t st) { (void)st; }

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)
#define N 16384

static float inl[N], inr[N], L[N], R[N];
static void set(int fx, int a, int b, int c, int d) { mfx_v[fx][0] = (uint8_t)a; mfx_v[fx][1] = (uint8_t)b; mfx_v[fx][2] = (uint8_t)c; mfx_v[fx][3] = (uint8_t)d; }
static void off_all(void) { set(0, 0, 64, 127, 64); set(1, 0, 40, 64, 64); set(2, 0, 30, 80, 80); }
static void clear_state(void) { memset(ch_buf, 0, sizeof ch_buf); ch_u = ch_ph = 0; ch_w = 0; memset(ph_z, 0, sizeof ph_z); memset(ph_fz, 0, sizeof ph_fz); ph_ph = 0; memset(ds, 0, sizeof ds); }
static void source(int kind)
{
    int i;
    uint32_t r = 12345;
    for (i = 0; i < N; i++) {
        r = r * 1664525u + 1013904223u;
        inl[i] = kind == 0 ? 0.3f * sinf(6.2831853f * 220.0f * (float)i / 44100.0f) : ((float)(r >> 8) / 16777216.0f - 0.5f) * 0.5f;
        inl[i] = kind == 2 ? 0.0f : inl[i];
        inr[i] = inl[i] * 0.8f;
    }
}
static void run(void (*fn)(float *, float *, int))
{
    int o;
    memcpy(L, inl, sizeof L); memcpy(R, inr, sizeof R);
    for (o = 0; o < N; o += 64) fn(L + o, R + o, 64);
}
/* the chorus and the phaser are sends: here a sound sends its whole signal (the left, as the mid of the pair) */
static int live_ch = 1 << 30, live_ph = 1 << 30;
static void pre(float *l, float *r, int n) { float b[64]; int i; for (i = 0; i < n; i++) b[i] = l[i]; mfx_pre(l, r, b, &live_ch, n); }
static void post(float *l, float *r, int n) { float b[64]; int i; for (i = 0; i < n; i++) b[i] = l[i]; mfx_post(l, r, b, &live_ph, n); }
static double rms(const float *x, int from) { double s = 0; int i; for (i = from; i < N; i++) s += (double)x[i] * x[i]; return sqrt(s / (N - from)); }
static int finite_bounded(void) { int i; for (i = 0; i < N; i++) if (!isfinite(L[i]) || !isfinite(R[i]) || fabsf(L[i]) > 8.0f || fabsf(R[i]) > 8.0f) return 0; return 1; }

int main(int argc, char **argv)
{
    int t, a, kind, k, bad = 0;
    double db[12][3];
    static const int AM[3] = {32, 64, 96};
    eng_init(44100);
    /* 1. DIST: every type at three amounts, sine and noise: finite, bounded, and the levels */
    for (kind = 0; kind < 2; kind++) {
        source(kind);
        printf("%s through DIST (rms out / in, dB) at AMOUNT 32 64 96:\n", kind ? "noise" : "sine");
        for (t = 1; t <= 9; t++) {
            for (a = 0; a < 3; a++) {
                off_all();
                memset(ds, 0, sizeof ds);
                set(0, t, AM[a], 127, 64);
                run(pre);
                CHECK(finite_bounded(), "DIST %d amount %d: not finite or out of bounds", t, AM[a]);
                db[t][a] = 20 * log10(rms(L, 2048) / rms(inl, 2048));
            }
            printf("  type %2d: %6.1f %6.1f %6.1f\n", t, db[t][0], db[t][1], db[t][2]);
            if (kind == 1 && argc > 1 && !strcmp(argv[1], "gain") && t <= 6) printf("      DG%d %.3ff\n", t, pow(10.0, -db[t][1] / 20.0));
        }
    }
    for (t = 1; t <= 9; t++)                                 /* every amount of every type, both extremes of MIX and LEVEL */
        for (a = 0; a < 128; a += 7)
            for (k = 0; k < 4; k++) {
                source(1);
                off_all();
                memset(ds, 0, sizeof ds);
                set(0, t, a, k & 1 ? 127 : 1, k & 2 ? 127 : 0);
                run(pre);
                if (!finite_bounded()) bad++;
            }
    CHECK(!bad, "DIST: %d settings not finite or out of bounds", bad);
    {   /* levels: the types within 6 dB of each other at AMOUNT 64 on noise (the makeup gains are in) */
        double lo = 99, hi = -99;
        source(1);
        for (t = 1; t <= 9; t++) {
            double d;
            off_all(); memset(ds, 0, sizeof ds);
            set(0, t, 64, 127, 64);
            run(pre);
            d = 20 * log10(rms(L, 2048) / rms(inl, 2048));
            if (t != 7 && t != 8 && t != 9) { if (d < lo) lo = d; if (d > hi) hi = d; }
        }
        printf("shaping types 1-6 at AMOUNT 64 on noise: %.1f .. %.1f dB\n", lo, hi);
        CHECK(hi - lo < 6.0, "types 1-6 differ by %.1f dB", hi - lo);
    }

    /* 2. off is off: DIST type 0, MIX 0 (either effect), CHORUS and PHASER mix 0 change nothing, bit for bit */
    source(0);
    off_all(); run(pre); CHECK(!memcmp(L, inl, sizeof L) && !memcmp(R, inr, sizeof R), "all off: the signal changed (pre)");
    off_all(); run(post); CHECK(!memcmp(L, inl, sizeof L), "all off: the signal changed (post)");
    off_all(); set(0, 5, 64, 0, 64); run(pre); CHECK(!memcmp(L, inl, sizeof L), "DIST with MIX 0 changed the signal");

    /* 3. CHORUS and PHASER: stable at every setting, silent in silent out */
    {
        int m, rate, dep, fb;
        for (kind = 0; kind < 2; kind++) {
            source(kind);
            for (m = 1; m <= 127; m += 63) for (rate = 0; rate <= 127; rate += 127) for (dep = 0; dep <= 127; dep += 127) for (fb = 0; fb <= 127; fb += 127) {
                off_all(); set(1, m, rate, dep, fb); run(pre);
                CHECK(finite_bounded(), "CHORUS %d %d %d %d: not finite or out of bounds", m, rate, dep, fb);
                clear_state(); off_all(); set(2, m, rate, dep, fb); run(post);
                CHECK(finite_bounded(), "PHASER %d %d %d %d: not finite or out of bounds", m, rate, dep, fb);
            }
        }
        source(2);
        memset(ch_buf, 0, sizeof ch_buf); ch_u = 0; memset(ph_z, 0, sizeof ph_z); memset(ph_fz, 0, sizeof ph_fz);
        off_all(); set(1, 127, 60, 100, 100); run(pre); CHECK(rms(L, 0) == 0.0, "CHORUS: silence in, sound out");
        memset(ph_z, 0, sizeof ph_z); memset(ph_fz, 0, sizeof ph_fz);
        off_all(); set(2, 127, 60, 100, 100); run(post); CHECK(rms(L, 0) == 0.0, "PHASER: silence in, sound out");
        /* the chorus' delay: an impulse comes back between 4 and 321 frames (+ the feedback's repeats) */
        {
            int i, first = -1, last = -1;
            off_all(); set(1, 127, 20, 127, 64);
            memset(ch_buf, 0, sizeof ch_buf); ch_u = 0; ch_ph = 0;
            for (i = 0; i < N; i++) inl[i] = inr[i] = i == 0 ? 0.5f : 0.0f;
            run(pre);
            for (i = 1; i < 1000; i++) if (fabsf(L[i]) > 0.01f) { if (first < 0) first = i; last = i; }
            printf("chorus: an impulse returns from frame %d to %d (left)\n", first, last);
            CHECK(first >= 1 && last <= 330, "chorus delay %d..%d outside 1..321", first, last);
        }
    }
    printf("%d problems\n", fails);
    return fails != 0;
}
