/* SPDX-License-Identifier: GPL-3.0-only
 * The notch filter (filter 1 type 15, filter 2 type 7): a saw on C4 through it at the saw's own pitch loses its fundamental,
 * the harmonics stay; with the filter off the fundamental is there. Build: cc -O2 -std=gnu99 -I../app notch_test.c
 * ../app/pl_engine.c ../app/pl_hort.c ../app/pl_lxr.c ../app/pl_data.c pl_plaits.o -lm -o /tmp/notch_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <math.h>
#include "pl_lxr.h"
#include "pl_app.h"
uint32_t plat_ticks(void) { return 0; }
void plat_midi_rt(uint8_t st) { (void)st; }
#define SR 44100
#define NS 16384
static sound_t kit[ENG_NBANK][ENG_NCH][ENG_NSND];
static float L[NS + 256], R[NS + 256];

static double level(const sound_t *s, double hz)           /* the amplitude at hz in the second half (Goertzel-like, one bin) */
{
    double re = 0, im = 0;
    int o;
    memcpy(&kit[0][0][0], s, sizeof *s);
    eng_init(SR);
    eng_set_kit_source(kit, sizeof(sound_t), (int)offsetof(sound_t, p));
    eng_set_mix(1.0f, 0.0f, 0.0f, 0.0f);
    eng_set_tempo(120.0f);
    eng_set_master(1.0f);
    eng_hit_len(12);
    eng_trigger(0, 0, eng_now() + 8, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f, 0);
    for (o = 0; o < NS; o += 128) eng_render(L + o, R + o, 128);
    for (o = NS / 2; o < NS; o++) { re += L[o] * cos(6.283185307 * hz * o / SR); im += L[o] * sin(6.283185307 * hz * o / SR); }
    return sqrt(re * re + im * im) / (NS / 2);
}
int main(void)
{
    sound_t s;
    int fails = 0, t;
    const double f0 = 261.63;
    memset(&s, 0, sizeof s);
    s.p[0] = 4.0f; s.p[1] = (float)HORT_WTAB; s.p[3] = 127; s.p[2] = 0; s.p[4] = 1; s.p[6] = 64; s.p[8] = 85; s.p[12] = 20;
    s.p[17] = 1.0f;
    s.x[X_SUS] = 127;
    {
        const double plain = level(&s, f0), h2 = level(&s, 2 * f0);
        for (t = 0; t < 2; t++) {
            sound_t n = s;
            if (t == 0) { n.x[X_FTYPE] = 15; n.x[X_CUT] = 83; n.x[X_RES] = 40; }                  /* filter 1 */
            else { n.x[X_F2TYPE] = 7; n.x[X_F2CUT] = 83; n.x[X_F2RES] = 40; }                     /* filter 2 */
            {
                const double a = level(&n, f0), b = level(&n, 2 * f0);
                printf("%s: fundamental %.4f -> %.4f (%.1f dB), 2nd harmonic %.4f -> %.4f (%.1f dB)\n", t ? "filter 2" : "filter 1", plain, a,
                       20 * log10(a / plain), h2, b, 20 * log10(b / h2));
                if (20 * log10(a / plain) > -12.0 || 20 * log10(b / h2) < -4.0) { printf("FAIL\n"); fails++; }
            }
        }
    }
    printf("%d problems\n", fails);
    return fails != 0;
}
