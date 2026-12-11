/* SPDX-License-Identifier: GPL-3.0-only
 * The LXR voices (app/pl_lxr.c): every type with its defaults, all minimum, all maximum and random settings, and
 * every voice of every kit stays finite and bounded, ends (or is an endless decay's drone), and the kits are
 * audible; any block size gives the same samples; hand over, reset and the pages. `lxr_test out.wav [kit]` also
 * writes a kit's six voices.
 * Build: clang -O2 -std=gnu99 -Wall -Wextra -Wshadow -Wdouble-promotion -Werror -I../app lxr_test.c ../app/pl_lxr.c -lm -o /tmp/lt */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "pl_lxr.h"

#define SRATE 44100
#define LEN (SRATE * 10)
static float buf[LEN], buf2[LEN];
static int fails;
#define CHECK(c, ...) do { if (!(c)) { if (fails < 40) { printf("FAIL: " __VA_ARGS__); printf("\n"); } fails++; } } while (0)

typedef struct { double peak, rms; int end; } res_t;     /* rms: the loudest 20 ms; end: samples, LEN: still going */
static res_t play(int slot, int type, const uint8_t *v, int semi, int vel, float dm, int open, int step, float *out)
{
    res_t r = {0, 0, LEN};
    double acc = 0;
    int i, o;
    lxr_trigger(slot, type, v, semi, vel, dm, open);
    for (o = 0; o < LEN;) {
        int n = step > 0 ? step : 1 + rand() % 300, on;
        if (n > LEN - o) n = LEN - o;
        on = lxr_render(slot, out + o, n);
        o += n;
        if (!on) { r.end = o; break; }
    }
    for (i = o; i < LEN; i++) out[i] = 0;
    for (i = 0; i < o; i++) {
        double a = fabs((double)out[i]);
        if (!isfinite(out[i])) { r.peak = 1e9; break; }
        if (a > r.peak) r.peak = a;
        acc += a * a;
        if (i % 882 == 881) {
            if (sqrt(acc / 882) > r.rms) r.rms = sqrt(acc / 882);
            acc = 0;
        }
    }
    return r;
}
/* an endless decay (127) is the only thing that may still sound after 10 s, but for long decays and repeats */
static int may_sustain(int type, const uint8_t *v, float dm)
{
    int d = v[LXR_P_DECAY];
    if (type == LXR_HAT && v[LXR_P_REPEAT] > d) d = v[LXR_P_REPEAT];
    if (d >= 100 || d * dm >= 100 || v[LXR_P_ATTACK] >= 100) return 1;
    if ((type == LXR_SNARE || type == LXR_CYM) && v[LXR_P_REPEAT] * (v[LXR_P_ATTACK] + 1) > 500) return 1;
    if (v[LXR_P_VAMOUNT]) return 1;          /* (a decay, attack or repeat may be moved) */
    return 0;
}
static res_t check(const char *what, int type, const uint8_t *v)
{
    res_t r = play(0, type, v, 0, 100, 1.0f, 0, 128, buf);
    CHECK(r.peak <= 2.0, "%s %s peak %g", what, lxr_type_name(type), r.peak);
    CHECK(r.end < LEN || may_sustain(type, v, 1.0f), "%s %s does not end (atk %d dec %d rep %d)", what,
          lxr_type_name(type), v[LXR_P_ATTACK], v[LXR_P_DECAY], v[LXR_P_REPEAT]);
    return r;
}

static void wav_header(FILE *f, uint32_t n)
{
    uint32_t h[11] = {0x46464952, 36 + n * 2, 0x45564157, 0x20746d66, 16, 0x00010001, SRATE, SRATE * 2, 0x00100002,
                      0x61746164, n * 2};
    fseek(f, 0, SEEK_SET);
    fwrite(h, 4, 11, f);
}

int main(int argc, char **argv)
{
    uint8_t v[LXR_NPARAM];
    int t, i, k, s, nsilent = 0, ndrone = 0, nlong = 0, total = 0;
    double sum_rms[4] = {0}, sum_pk[4] = {0};
    int cnt[4] = {0};
    srand(1);
    lxr_reset();

    /* the descriptions */
    for (t = 0; t < LXR_NTYPE; t++) {
        int seen[LXR_NPARAM] = {0}, pg;
        for (pg = 0; pg < lxr_npages(t); pg++)
            for (k = 0; k < 4; k++) {
                i = lxr_page_param(t, pg, k);
                if (i == 255) continue;
                CHECK(i < LXR_NPARAM && strcmp(lxr_param(t, i)->label, "-"), "%s page %d knob %d: %d", lxr_type_name(t), pg, k, i);
                if (i < LXR_NPARAM) seen[i]++;
            }
        for (i = 0; i < LXR_NPARAM; i++) {
            const lxr_param_t *p = lxr_param(t, i);
            int used = strcmp(p->label, "-") != 0 && i != LXR_P_ATTACK && i != LXR_P_DECAY &&   /* (the Filter and */
                       i != LXR_P_CUTOFF && i != LXR_P_RESO && i != LXR_P_FTYPE &&                    /* ADSR pages have these; */
                       i != LXR_P_FDRIVE && i != LXR_P_PDECAY && i != LXR_P_PAMOUNT && !(t == LXR_HAT && i == LXR_P_REPEAT);   /* ENV 2 has the pitch's) */
            CHECK(seen[i] == used, "%s setting %d (%s) on %d pages", lxr_type_name(t), i, p->label, seen[i]);
            CHECK(strlen(p->label) <= 6 && p->min <= p->def && p->def <= p->max && p->max <= 127, "%s setting %d", lxr_type_name(t), i);
            if (p->names)
                for (k = 0; k <= p->max; k++)
                    CHECK(p->names[k] && strlen(p->names[k]) <= 6, "%s %s name %d", lxr_type_name(t), p->label, k);
        }
        printf("%-6s %d pages:", lxr_type_name(t), lxr_npages(t));
        for (pg = 0; pg < lxr_npages(t); pg++) printf(" %s%s", lxr_page_name(t, pg), pg + 1 < lxr_npages(t) ? "," : "\n");
    }

    /* defaults, all min, all max, random */
    for (t = 0; t < LXR_NTYPE; t++) {
        res_t r;
        lxr_defaults(t, v);
        r = check("defaults", t, v);
        printf("%-6s defaults: peak %.2f rms %.3f ends %.2f s\n", lxr_type_name(t), r.peak, r.rms, (double)r.end / SRATE);
        CHECK(r.rms > 0.05 && r.end < LEN, "%s defaults", lxr_type_name(t));
        for (i = 0; i < LXR_NPARAM; i++) v[i] = lxr_param(t, i)->min;
        check("all min", t, v);
        for (i = 0; i < LXR_NPARAM; i++) v[i] = lxr_param(t, i)->max;
        check("all max", t, v);
        memset(v, 255, sizeof v);                 /* out of range: clamped */
        check("all 255", t, v);
    }
    for (k = 0; k < 4000; k++) {
        char what[32];
        t = k % 4;
        for (i = 0; i < LXR_NPARAM; i++) {
            const lxr_param_t *p = lxr_param(t, i);
            int x = rand() % 4;
            v[i] = (uint8_t)(x == 0 ? p->min : x == 1 ? p->max : p->min + rand() % (p->max - p->min + 1));
            if (k & 1) v[i] = (uint8_t)(p->min + rand() % (p->max - p->min + 1));
        }
        snprintf(what, sizeof what, "random %d", k);
        {
            int slot = rand() % LXR_NSLOT, semi = rand() % 97 - 48, vel = 1 + rand() % 127, open = rand() & 1;
            float dm = k % 5 ? 1.0f : 0.1f + (float)(rand() % 40) * 0.1f;
            res_t r = play(slot, t, v, semi, vel, dm, open, k % 50 ? 256 : 0, buf);
            CHECK(r.peak <= 2.0, "%s %s peak %g", what, lxr_type_name(t), r.peak);
            CHECK(r.end < LEN || may_sustain(t, v, dm), "%s %s does not end (atk %d dec %d rep %d dm %.1f)", what,
                  lxr_type_name(t), v[LXR_P_ATTACK], v[LXR_P_DECAY], v[LXR_P_REPEAT], (double)dm);
            /* now and then: hit again while sounding, and hand it over, changing types in a slot */
            if (!(k % 7)) {
                lxr_trigger(slot, rand() % 4, v, semi, vel, dm, open);
                lxr_render(slot, buf, 1000);
                lxr_hand_over(slot, (slot + 4) % LXR_NSLOT);
                CHECK(!lxr_render(slot, buf, 64), "handed over slot still sounds");
                lxr_render((slot + 4) % LXR_NSLOT, buf, 1000);
            }
        }
    }

    /* the same samples whatever the block size; a hand over carries the voice on unchanged */
    for (t = 0; t < LXR_NTYPE; t++) {
        lxr_defaults(t, v);
        v[LXR_P_SRATE] = 100;
        lxr_reset();
        play(0, t, v, 3, 90, 1.0f, 1, 64, buf);
        lxr_reset();
        play(0, t, v, 3, 90, 1.0f, 1, 0, buf2);
        CHECK(!memcmp(buf, buf2, sizeof buf), "%s: block size changes the sound", lxr_type_name(t));
        lxr_reset();
        lxr_trigger(0, t, v, 3, 90, 1.0f, 1);
        lxr_render(0, buf2, 333);
        lxr_hand_over(0, 5);
        lxr_render(5, buf2 + 333, 2000);
        CHECK(!memcmp(buf, buf2, 2333 * sizeof buf[0]), "%s: hand over changes the sound", lxr_type_name(t));
    }
    /* velocity: VOLMOD on, softer is quieter; decay_mul and the open hat make it longer */
    for (t = 0; t < LXR_NTYPE; t++) {
        res_t a, b, c;
        lxr_defaults(t, v);
        a = play(0, t, v, 0, 127, 1.0f, 0, 128, buf);
        b = play(1, t, v, 0, 30, 1.0f, 0, 128, buf);
        c = play(2, t, v, 0, 127, 3.0f, 0, 128, buf);
        CHECK(b.rms < a.rms * 0.6, "%s velocity", lxr_type_name(t));
        CHECK(c.end > a.end * 3 / 2, "%s decay_mul %d %d", lxr_type_name(t), c.end, a.end);
        if (t == LXR_HAT) {
            c = play(3, t, v, 0, 127, 1.0f, 1, 128, buf);
            CHECK(c.end > a.end * 3 / 2, "open hat");
        }
    }

    /* the presets: one name each, found again by it, in range */
    printf("presets: %d\n", lxr_preset_count());
    CHECK(lxr_preset_count() == 765 || lxr_preset_count() == 0, "preset count %d", lxr_preset_count());
    for (k = 0; k < lxr_preset_count(); k++) {
        char name[12], edited[14];
        int kind;
        lxr_preset_name(k, name, sizeof name);
        snprintf(edited, sizeof edited, "%s*", name);
        CHECK(lxr_preset_find(name) == k && lxr_preset_find(edited) == k, "preset %d \"%s\" finds %d", k, name, lxr_preset_find(name));
        lxr_preset(k, &kind, v);
        for (i = 0; i < LXR_NPARAM; i++) {
            const lxr_param_t *p = lxr_param(kind == LXR_OPENHAT ? LXR_HAT : kind, i);
            CHECK(v[i] >= p->min && v[i] <= p->max, "preset %s setting %d = %d", name, i, v[i]);
        }
    }

    /* the kits */
    printf("kits: %d\n", lxr_kit_count());
    CHECK(lxr_kit_count() == 117 || lxr_kit_count() == 0, "kit count %d", lxr_kit_count());
    lxr_reset();
    for (k = 0; k < lxr_kit_count(); k++) {
        CHECK(strlen(lxr_kit_name(k)) <= 8 && lxr_kit_name(k)[0], "kit %d name", k);
        for (s = 0; s < 6; s++) {
            res_t r;
            char what[32];
            lxr_kit_voice(k, s, &t, v);
            for (i = 0; i < LXR_NPARAM; i++)
                CHECK(v[i] >= lxr_param(t, i)->min && v[i] <= lxr_param(t, i)->max, "kit %d voice %d setting %d = %d", k, s, i, v[i]);
            snprintf(what, sizeof what, "kit %d %s v%d", k, lxr_kit_name(k), s);
            r = check(what, t, v);
            total++;
            sum_rms[t] += r.rms;
            sum_pk[t] += r.peak;
            cnt[t]++;
            if (r.end == LEN) {
                if (v[LXR_P_DECAY] == 127) ndrone++;
                else nlong++;
                printf("  still sounding at 10 s: %s (dec %d atk %d)\n", what, v[LXR_P_DECAY], v[LXR_P_ATTACK]);
            }
            if (r.peak < 0.01) {
                lxr_reset();
                nsilent++;
                printf("  silent: %s (volume %d srate %d click %d/%d mix %d cutoff %d type %d decay %d)\n", what,
                       v[LXR_P_VOLUME], v[LXR_P_SRATE], v[LXR_P_CWAVE], v[LXR_P_CLEVEL], v[LXR_P_FM2], v[LXR_P_CUTOFF],
                       v[LXR_P_FTYPE], v[LXR_P_DECAY]);
            }
        }
    }
    if (total) {
        printf("kit voices %d: silent %d, endless %d, other past 10 s %d\n", total, nsilent, ndrone, nlong);
        for (t = 0; t < 4; t++)
            printf("  %-6s mean peak %.2f, mean loudest 20 ms %.3f\n", lxr_type_name(t), sum_pk[t] / cnt[t], sum_rms[t] / cnt[t]);
        CHECK(nsilent < total / 50, "%d kit voices silent", nsilent);
    }

    /* cost: four voices */
    {
        clock_t c0;
        double sec;
        lxr_reset();
        for (t = 0; t < 4; t++) {
            lxr_defaults(t, v);
            v[LXR_P_DECAY] = 127;
            if (t == LXR_DRUM) v[LXR_P_FM1] = 60;
            lxr_trigger(t, t, v, 0, 100, 1.0f, 0);
        }
        c0 = clock();
        for (i = 0; i < SRATE * 60 / 64; i++)
            for (t = 0; t < 4; t++) lxr_render(t, buf, 64);
        sec = (double)(clock() - c0) / CLOCKS_PER_SEC;
        printf("four voices, 60 s of audio: %.2f s on this host\n", sec);
    }

    if (argc > 1) {
        FILE *f = fopen(argv[1], "wb");
        uint32_t n = 0;
        int kit = argc > 2 ? atoi(argv[2]) : 0;
        if (f) {
            fseek(f, 44, SEEK_SET);
            for (s = 0; s < 6; s++) {
                if (lxr_kit_count()) lxr_kit_voice(kit, s, &t, v);
                else lxr_defaults(t = s < 3 ? 0 : s - 2, v);
                lxr_reset();
                play(0, t, v, 0, 110, 1.0f, 0, 128, buf);
                for (i = 0; i < SRATE; i++) {
                    int16_t x = (int16_t)(buf[i] * 30000.0f);
                    fwrite(&x, 2, 1, f);
                }
                n += SRATE;
            }
            wav_header(f, n);
            fclose(f);
        }
    }
    printf(fails ? "lxr_test: %d FAILED\n" : "lxr_test: ok\n", fails);
    return fails != 0;
}
