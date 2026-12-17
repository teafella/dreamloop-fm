/* SPDX-License-Identifier: GPL-3.0-only
 * The per sound sends to the chorus and the phaser (a sound's values 15 and 16): with both at 0 the effects change nothing, with a send up and the
 * page's RETURN up the sum changes, the phaser's send does not feed the chorus and the other way.
 * Build: cc -O2 -std=gnu99 -I../app send_test.c ../app/pl_engine.c ../app/pl_hort.c ../app/pl_lxr.c ../app/pl_data.c pl_plaits.o -lm -o /tmp/send_test */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <math.h>
#include "pl_lxr.h"
#include "pl_app.h"
uint32_t plat_ticks(void) { return 0; }
void plat_midi_rt(uint8_t st) { (void)st; }
#define SR 44100
#define NS (SR / 2)
static sound_t kit[ENG_NBANK][ENG_NCH][ENG_NSND];
static float L[NS + 128], R[NS + 128];
static void run(float chs, float phs, int ch_ret, int ph_ret)
{
    uint8_t m[3][4] = {{0, 0, 0, 64}, {ch_ret, 64, 64, 64}, {ph_ret, 64, 64, 64}};
    int o;
    memset(&kit[0][0][0], 0, sizeof(sound_t));
    kit[0][0][0].p[0] = 4.0f; kit[0][0][0].p[1] = (float)HORT_WTAB; kit[0][0][0].p[3] = 127; kit[0][0][0].p[4] = 1; kit[0][0][0].p[6] = 64;
    kit[0][0][0].p[8] = 85; kit[0][0][0].p[12] = 20; kit[0][0][0].p[15] = chs; kit[0][0][0].p[16] = phs; kit[0][0][0].p[17] = 1.0f;
    kit[0][0][0].x[X_SUS] = 127; kit[0][0][0].x[X_REL] = 40;
    eng_init(SR);
    eng_set_kit_source(kit, sizeof(sound_t), (int)offsetof(sound_t, p));
    eng_set_mix(1.0f, 0.0f, 0.0f, 0.0f); eng_set_tempo(120.0f); eng_set_master(1.0f);
    eng_set_mfx(m);
    eng_hit_len(12 | 0x80);
    eng_trigger(0, 0, eng_now() + 8, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f, 0);
    for (o = 0; o < NS; o += 64) eng_render(L + o, R + o, 64);
}
static double diff(const float *a, const float *b) { double s = 0; int i; for (i = 0; i < NS; i++) s += (double)(a[i] - b[i]) * (a[i] - b[i]); return sqrt(s / NS); }
int main(void)
{
    static float base[NS], a[NS], b[NS];
    int fails = 0;
    run(0, 0, 0, 0);       memcpy(base, L, sizeof base);
    run(0, 0, 100, 100);   { const double d = diff(base, L); printf("returns up, no sends: %.6f from the dry\n", d); if (d > 1e-6) { printf("FAIL: no send must change nothing\n"); fails++; } }
    run(1, 0, 100, 0);     memcpy(a, L, sizeof a); { const double d = diff(base, a); printf("chorus send 1, return 100: %.4f from the dry\n", d); if (d < 0.01) { printf("FAIL: the chorus send did nothing\n"); fails++; } }
    run(1, 0, 0, 100);     { const double d = diff(base, L); printf("chorus send 1, chorus return 0, phaser return up: %.6f\n", d); if (d > 1e-6) { printf("FAIL: the send reached the wrong effect\n"); fails++; } }
    run(0, 1, 0, 100);     memcpy(b, L, sizeof b); { const double d = diff(base, b); printf("phaser send 1, return 100: %.4f from the dry\n", d); if (d < 0.01) { printf("FAIL: the phaser send did nothing\n"); fails++; } }
    run(0, 1, 100, 0);     { const double d = diff(base, L); printf("phaser send 1, chorus return up only: %.6f\n", d); if (d > 1e-6) { printf("FAIL: the send reached the wrong effect\n"); fails++; } }
    printf("%d problems\n", fails);
    return fails != 0;
}
