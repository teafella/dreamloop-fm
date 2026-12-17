/* SPDX-License-Identifier: GPL-3.0-only
 * A held note (the keyboard: eng_hit_len with bit 7) sounds until eng_release; a note of one step does not. A WAVE voice with sustain.
 * Build: cc -O2 -std=gnu99 -I../app hold_test.c ../app/pl_engine.c ../app/pl_hort.c ../app/pl_lxr.c ../app/pl_data.c pl_plaits.o -lm -o /tmp/hold_test */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <math.h>
#include "pl_lxr.h"
#include "pl_app.h"
uint32_t plat_ticks(void) { return 0; }
void plat_midi_rt(uint8_t st) { (void)st; }
#define SR 44100
#define NS (4 * SR)
static sound_t kit[ENG_NBANK][ENG_NCH][ENG_NSND];
static float L[NS + 256], R[NS + 256];
static double rms(int a, int b) { double s = 0; int i; for (i = a; i < b; i++) s += (double)L[i] * L[i]; return sqrt(s / (b - a)); }
static void run(const sound_t *s, int len, int release_at)
{
    int o, rel = 0;
    memcpy(&kit[0][0][0], s, sizeof *s);
    eng_init(SR);
    eng_set_kit_source(kit, sizeof(sound_t), (int)offsetof(sound_t, p));
    eng_set_mix(1.0f, 0.0f, 0.0f, 0.0f); eng_set_tempo(120.0f); eng_set_master(1.0f);
    eng_hit_len(len);
    eng_trigger(0, 0, eng_now() + 8, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f, 0);
    for (o = 0; o < NS; o += 128) {
        if (release_at >= 0 && o >= release_at && !rel) { eng_release(0); rel = 1; }
        eng_render(L + o, R + o, 128);
    }
}
int main(void)
{
    sound_t s;
    int fails = 0;
    memset(&s, 0, sizeof s);
    s.p[0] = 4.0f; s.p[1] = (float)HORT_WTAB; s.p[3] = 127; s.p[4] = 1; s.p[6] = 64; s.p[8] = 85; s.p[12] = 20; s.p[17] = 1.0f;
    s.x[X_SUS] = 127; s.x[X_REL] = 40;
    run(&s, 1, -1);       { const double a = rms(SR / 2, SR); printf("one step, sustain up: rms after 0.5 s %.4f\n", a); if (a > 0.005) { printf("FAIL: a one step note rings on\n"); fails++; } }
    run(&s, 12 | 0x80, -1); { const double a = rms(0, SR / 10), b = rms(3 * SR, 4 * SR); printf("held, key down for 4 s: rms %.4f at the start, %.4f at 3 to 4 s\n", a, b); if (b < 0.5 * a) { printf("FAIL: the held note died\n"); fails++; } }
    run(&s, 12 | 0x80, 2 * SR); { const double a = rms(SR, 2 * SR), b = rms(3 * SR + SR / 2, 4 * SR); printf("held, released at 2 s: rms %.4f before, %.4f at 3.5 to 4 s\n", a, b); if (b > 0.1 * a) { printf("FAIL: the release did not let go\n"); fails++; } }
    {   /* the envelope picture's playhead: a held note's gate is open until the key lets go, then it is as long as the key was down */
        float secs = 0, gate = 0;
        int o;
        memcpy(&kit[0][0][0], &s, sizeof s);
        eng_init(SR);
        eng_set_kit_source(kit, sizeof(sound_t), (int)offsetof(sound_t, p));
        eng_set_mix(1.0f, 0.0f, 0.0f, 0.0f); eng_set_tempo(120.0f); eng_set_master(1.0f);
        eng_hit_len(12 | 0x80);
        eng_trigger(0, 0, eng_now() + 8, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f, 0);
        for (o = 0; o < SR; o += 128) eng_render(L + o, R + o, 128);
        if (!eng_voice_age(0, 0, &secs, &gate) || gate < 1e8f) { printf("FAIL: a held note has a closed gate (%.3f)\n", gate); fails++; }
        eng_release(0);
        for (o = 0; o < 128 * 8; o += 128) eng_render(L + o, R + o, 128);
        if (!eng_voice_age(0, 0, &secs, &gate) || gate < 0.9f || gate > 1.1f) { printf("FAIL: after the release its gate is %.3f s, not about 1\n", gate); fails++; }
        else printf("envelope playhead: gate open while held, %.2f s once let go\n", gate);
    }
    printf("%d problems\n", fails);
    return fails != 0;
}
