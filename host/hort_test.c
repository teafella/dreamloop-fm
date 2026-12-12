/* The engine voices (Hortator's drum engines) through the sound engine: every preset and every model sounds,
 * ends and stays finite, random knobs and step modifiers break nothing, no Q24 result overflows; levels and
 * cost against the drums. `hort_test out.wav` also writes every preset, one after another.
 * Build: cc -O2 -std=gnu99 -DDM_QCHECK -I../app hort_test.c ../app/pl_engine.c ../app/pl_hort.c ../app/pl_lxr.c ../app/pl_data.c pl_plaits.o -lm -o /tmp/ht */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "pl_lxr.h"
#include "pl_app.h"
uint32_t plat_ticks(void) { return 0; }
void plat_midi_rt(uint8_t st) { (void)st; }
uint32_t hort_overflows(void);

#define SRATE 44100
static float kit[ENG_NBANK][ENG_NCH][ENG_NSND][ENG_NPARAM];
static float L[SRATE * 8], R[SRATE * 8];
static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

static void render(int n) { int o; for (o = 0; o < n; o += 128) eng_render(L + o, R + o, n - o < 128 ? n - o : 128); }
static void hit(int ch, int snd, float pit, float dec, float amt, float rate, float xfm, float tone, int to, float m)
{
    eng_trigger(ch, snd, eng_now() + 8, 1.0f, pit, dec, amt, rate, 0.0f, xfm, tone, to, m, 0);
}
static double peak(int from, int n)
{
    double pk = 0;
    int i;
    for (i = from; i < from + n; i++) {
        if (!isfinite(L[i]) || !isfinite(R[i])) return 1e9;
        if (fabs(L[i]) > pk) pk = fabs(L[i]);
    }
    return pk;
}
static double settle(void) { render(SRATE * 7); return peak(SRATE * 13 / 2, SRATE / 2); }   /* quiet after 6.5 s */
static void load(int ch, int snd, const float *p) { memcpy(kit[0][ch][snd], p, sizeof kit[0][ch][snd]); }

int main(int argc, char **argv)
{
    static const char FAM[] = "KSHPT";
    double fam_pk[2][5] = {{0}}, fam_n[2][5] = {{0}};
    int f, i, m, npre = 0, nmod = 0;
    FILE *wav = 0;
    uint32_t wav_n = 0;
    eng_init(SRATE);
    eng_set_kit_source(kit, sizeof(float) * ENG_NPARAM, 0);
    eng_set_mix(1.0f, 0.0f, 0.0f, 0.0f);
    eng_set_tempo(120.0f);
    eng_set_master(1.0f);
    if (argc > 1) { wav = fopen(argv[1], "wb"); if (wav) fseek(wav, 44, SEEK_SET); }

    for (f = 0; f < LAB_NF; f++) {
        const factory_t fy = lab_f(f);
        const float *p = fy.p;
        int fam = (int)(strchr(FAM, lab_f(f).fam) - FAM), eng = lab_engine(p);
        double pk;
        load(0, 0, p);
        hit(0, 0, 0, 1, 1, 1, 0, 0, 0, 0);
        render(SRATE);
        pk = peak(0, SRATE);
        fam_pk[eng][fam] += pk;
        fam_n[eng][fam]++;
        if (eng) {
            npre++;
            CHECK(pk > 0.03 && pk < 4.0, "preset %s peak %.3f", lab_f(f).name, pk);
            if (wav) {                             /* the first 0.6 s of every engine preset */
                for (i = 0; i < SRATE * 6 / 10; i++) {
                    float g = i > SRATE / 2 ? (float)(SRATE * 6 / 10 - i) / (SRATE / 10) : 1.0f;
                    int16_t s[2] = {(int16_t)(tanhf(L[i] * g) * 30000), (int16_t)(tanhf(R[i] * g) * 30000)};
                    fwrite(s, 2, 2, wav);
                }
                wav_n += SRATE * 6 / 10;
            }
        }
        CHECK(settle() < 0.001, "%s does not end", lab_f(f).name);
    }
    for (i = 0; i < 5; i++) {
        double d = fam_n[0][i] ? fam_pk[0][i] / fam_n[0][i] : 0, e = fam_n[1][i] ? fam_pk[1][i] / fam_n[1][i] : 0;
        printf("%c mean peak: drums/synths %.2f, engines %.2f\n", FAM[i], d, e);
    }

    srand(7);
    for (m = 0; m < HORT_NMODEL; m++) {
        float p[ENG_NPARAM] = {4};
        int r, k;
        if (!hort_usable(m)) continue;
        nmod++;
        p[1] = (float)m;
        p[17] = 1.0f;
        for (r = 0; r < 24; r++) {                 /* defaults, all low, all high, then random: with every modifier */
            double pk;
            for (k = 0; k < HORT_NKNOB; k++) {
                const hort_knob_t *d = hort_knob(m, k);
                p[2 + k] = (float)(r == 0 ? d->def : r == 1 ? d->min : r == 2 ? d->max : d->min + rand() % (d->max - d->min + 1));
            }
            load(1, 0, p);
            load(1, 1, p);
            kit[0][1][1][3] = 20;
            if (r < 3) hit(1, 0, 0, 1, 1, 1, 0, 0, 0, 0);
            else hit(1, 0, (float)(rand() % 97 - 48), 0.05f + rand() % 500 / 100.0f, rand() % 400 / 100.0f - 2.0f,
                     0.25f + rand() % 400 / 100.0f, rand() % 100 / 100.0f, rand() % 200 / 100.0f - 1.0f, 1, rand() % 100 / 100.0f);
            render(SRATE / 8);
            hit(1, 0, 0, 1, 1, 1, 0, 0, 0, 0);       /* a retrigger over the sounding voice (its tail) */
            render(SRATE / 8);
            pk = peak(0, SRATE / 8);
            CHECK(pk < 8.0, "%s run %d peak %.3f", hort_name(m), r, pk);
            if (r == 0) CHECK(pk > 0.02, "%s silent at its defaults (%.4f)", hort_name(m), pk);
        }
        if (m >= HORT_PLAITS) render(SRATE * 4);   /* (a Plaits voice may ring its 8.5 s) */
        CHECK(settle() < 0.001, "%s does not end", hort_name(m));
    }

    {   /* ACID slides when a note arrives while the last is held, and a held bass always lets go */
        float p[ENG_NPARAM] = {4, HORT_ACID, 0, 50, 40, 64, 64, 64, 0, 127, 0, 0, 0, 0, 0, 0, 0, 1};
        load(3, 0, p);
        hit(3, 0, 0, 1, 1, 1, 0, 0, 0, 0);
        render(SRATE / 8);
        CHECK(hort_slides(3, HORT_ACID), "ACID: no slide at a long GATE");
        for (i = 0; i < 40; i++) { hit(3, 0, (float)(i % 12), 1, 1, 1, 0, 0, 0, 0); render(SRATE / 8); }
        CHECK(settle() < 0.001, "ACID drones");
        kit[0][3][0][9] = 10;
        hit(3, 0, 0, 1, 1, 1, 0, 0, 0, 0);
        render(SRATE / 8);
        CHECK(!hort_slides(3, HORT_ACID), "ACID: a short GATE still held after a step");
        settle();
    }

    {   /* cost: four voices at a time, with the bus */
        clock_t t0, t1;
        double base, worst = 0;
        int worst_m = 0, c, rep, sets;
        for (c = 0; c < 4; c++) load(c, 0, lab_f(c * 12).p);
        t0 = clock();
        for (rep = 0; rep < 20; rep++) { for (c = 0; c < 4; c++) hit(c, 0, 0, 8, 1, 1, 0, 0, 0, 0); render(SRATE / 4); }
        base = (double)(clock() - t0);
        for (m = 0, sets = 0; m < HORT_NMODEL; m++) {
            float p[ENG_NPARAM] = {4};
            if (!hort_usable(m)) continue;
            p[1] = (float)m; p[17] = 1.0f;
            for (i = 0; i < HORT_NKNOB; i++) p[2 + i] = (float)hort_knob(m, i)->def;
            p[3] = (float)hort_knob(m, 1)->max;
            for (c = 0; c < 4; c++) load(c, 0, p);
            t1 = clock();
            for (rep = 0; rep < 20; rep++) { for (c = 0; c < 4; c++) hit(c, 0, 0, 8, 1, 1, 0, 0, 0, 0); render(SRATE / 4); }
            if ((double)(clock() - t1) / base > worst) { worst = (double)(clock() - t1) / base; worst_m = m; }
            render(SRATE * 7);
            sets++;
        }
        printf("cost: the heaviest engine (%s x4) / the drum kit x4 = %.2f\n", hort_name(worst_m), worst);
    }
    {   /* LXR: each type's starting sound and every kit voice, through the engine */
        double sum = 0, max = 0;
        int k, v, i2, n = 0, silent = 0, kits = lxr_kit_count();
        for (k = -1; k < kits; k++)
            for (v = 0; v < (k < 0 ? 4 : 6); v++) {
                static const int VT[4] = {0, 3, 4, 5};
                float p[ENG_NPARAM] = {PL_LXR};
                uint8_t set[LXR_NPARAM];
                int type = v;
                double pk;
                if (k < 0) lxr_defaults(type, set);
                else lxr_kit_voice(k, v, &type, set);
                (void)VT;
                p[1] = (float)type; p[17] = 1.0f;
                for (i2 = 0; i2 < LXR_NPARAM; i2++) lxr_put(p, i2, set[i2]);
                for (i2 = 0; i2 < LXR_NPARAM; i2++) CHECK(lxr_get(p, i2) == set[i2], "LXR packing %d: %d != %d", i2, lxr_get(p, i2), set[i2]);
                load(2, 0, p);
                hit(2, 0, 0, 1, 1, 1, 0, 0, 0, 0);
                render(SRATE);
                pk = peak(0, SRATE);
                CHECK(pk < 8.0, "LXR kit %d voice %d peak %.3f", k, v, pk);
                if (k < 0) CHECK(pk > 0.05, "LXR %s silent at its start (%.4f)", lxr_type_name(type), pk);
                if (pk < 0.02) silent++;
                sum += pk; n++;
                if (pk > max) max = pk;
                render(SRATE * 9);
                CHECK(peak(0, SRATE / 4) >= 0 && settle() < 0.001, "LXR kit %d voice %d does not end", k, v);
            }
        printf("LXR: %d voices (%d kits), mean peak %.2f, max %.2f, %d nearly silent\n", n, kits, n ? sum / n : 0.0, max, silent);
    }
    CHECK(hort_overflows() == 0, "%u Q24 overflows", (unsigned)hort_overflows());
    if (wav) {
        uint32_t h[11] = {0x46464952u, 36 + wav_n * 4, 0x45564157u, 0x20746d66u, 16, 0x00020001u, SRATE, SRATE * 4, 0x00100004u, 0x61746164u, wav_n * 4};
        fseek(wav, 0, SEEK_SET); fwrite(h, 4, 11, wav); fclose(wav);
    }
    printf("%d engine presets, %d models, %d problems\n", npre, nmod, fails);
    return fails != 0;
}
