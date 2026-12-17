/* SPDX-License-Identifier: GPL-3.0-only
 * WAVE (app/hort/dm_wtab.c) on its own: the voice against an analytic sum of its band-limited harmonics (the tables'
 * accuracy, interpolation and aliasing), the level of every wave (all within ~1.5 dB), MORPH as a crossfade (the same
 * as the sum of the two waves), a MORPH moved while the note sounds (no click), the cache (sharing, the blocks three
 * voices hold), and what the build costs. Includes pl_hort.c to reach its statics.
 * Build: cc -O2 -std=gnu99 -I../app wtab_test.c pl_plaits.o -lm -o /tmp/wtab_test   (run in host/) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <complex.h>
#include "../app/pl_sine.h"                  /* (PL_SINE: the engine defines it) */
#include "../app/pl_hort.c"

#define FSR 44100.0
#define NREN 16384
static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

static void settle(void) { int i; for (i = 0; i < 200; i++) wt_work(); }       /* every asked-for table built */
static void note(int slot, int wave, int morph, int semis, float *out, int n, int sub, int ring)
{
    int16_t k[12] = {0, 127, (int16_t)wave, (int16_t)morph, 64, 0, 85, (int16_t)sub, 0, 0, 20, 0};
    (void)ring;
    int o;
    hort_trigger(slot, HORT_WTAB, k, semis, 100, 1000000);
    settle();
    for (o = 0; o < n; o += 128) hort_render(slot, out + o, n - o < 128 ? n - o : 128);
}
/* the analytic wave: harmonics up to the level's, amplitudes as the table holds them (wt_start), at the voice's exact
 * increment and phase 0; mixed (1 - mu) A + mu B */
static void ref_wave(double *r, int n, int wave, int semis, double mu)
{
    const uint32_t inc = acid_inc((60 + semis) * 16);
    const uint32_t top0 = 1932735283u / (inc | 1u);
    const int lv = top0 >= 64u ? 0 : top0 >= 16u ? 1 : 2, top = WT_LTOP[lv];
    int w, i, h;
    for (i = 0; i < n; i++) r[i] = 0;
    for (w = 0; w < 2; w++) {
        const int id = w ? wt_next(wave) : wave;
        const double wt = w ? mu : 1.0 - mu;
        if (wt == 0.0) continue;
        wt_start(id);
        for (h = 1; h <= top; h++) {
            const double a = wt_amp[h] * wt, ph = wt_phs[h] / 1024.0, step = (double)inc / 4294967296.0 * h;
            if (!a) continue;
            for (i = 0; i < n; i++) r[i] += a * sin(2.0 * M_PI * (fmod(step * i, 1.0) + ph));
        }
    }
}
/* out = s ref + residual: the fit gain s, and the residual's level against out's (dB) */
static double fit(const float *out, const double *ref, int from, int n, double *gain, double *rms)
{
    double sxy = 0, sxx = 0, syy = 0, res = 0;
    int i;
    for (i = from; i < n; i++) { sxy += out[i] * ref[i]; sxx += ref[i] * ref[i]; syy += (double)out[i] * out[i]; }
    *gain = sxx > 0 ? sxy / sxx : 0;
    for (i = from; i < n; i++) { const double d = out[i] - *gain * ref[i]; res += d * d; }
    *rms = sqrt(syy / (n - from));
    return 10 * log10(res / syy + 1e-30);
}

/* in-place radix-2 FFT */
static void fft(double complex *a, int n)
{
    int i, j, len;
    for (i = 1, j = 0; i < n; i++) {
        int b = n >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j ^= b;
        if (i < j) { double complex t = a[i]; a[i] = a[j]; a[j] = t; }
    }
    for (len = 2; len <= n; len <<= 1) {
        const double ang = -2 * M_PI / len;
        for (i = 0; i < n; i += len)
            for (j = 0; j < len / 2; j++) {
                const double complex w = cexp(I * ang * j), u = a[i + j], v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
            }
    }
}
/* the energy not at a harmonic of the note (aliases and interpolation images), against the whole, dB */
static double nonharmonic(const float *x, int n, double f0)
{
    static double complex a[16384];
    double e = 0, eh = 0, bin = FSR / n;
    int i;
    for (i = 0; i < n; i++) {
        const double t = 2.0 * M_PI * i / n, w = 0.35875 - 0.48829 * cos(t) + 0.14128 * cos(2 * t) - 0.01168 * cos(3 * t);
        a[i] = x[i] * w;
    }
    fft(a, n);
    for (i = 1; i < n / 2; i++) {
        const double p = creal(a[i] * conj(a[i])), h = i * bin / f0, d = fabs(h - floor(h + 0.5));
        e += p;
        if (d * f0 / bin <= 4.0) eh += p;
    }
    return 10 * log10((e - eh) / e + 1e-20);
}

/* the correlation of a wave with the one MORPH goes to, x 127 (WT_RHO in dm_wtab.c is this table) */
static int rho_of(int w)
{
    float a[65], pa[65], b[65], pb[65];
    double sab = 0, saa = 0, sbb = 0;
    int n;
    wt_harm(w, a, pa);
    wt_harm(wt_next(w), b, pb);
    for (n = 1; n <= 64; n++) {
        sab += (double)a[n] * b[n] * cos(2.0 * M_PI * ((int)(pa[n] * 1024.0f) - (int)(pb[n] * 1024.0f)) / 1024.0);
        saa += (double)a[n] * a[n];
        sbb += (double)b[n] * b[n];
    }
    return (int)floor(127.0 * sab / sqrt(saa * sbb) + 0.5);
}

int main(int argc, char **argv)
{
    static float out[NREN], out2[NREN];
    static double ref[NREN], ref2[NREN];
    static const int NOTES[6] = {-24, -12, 0, 12, 24, 36};
    double byn[6] = {-999, -999, -999, -999, -999, -999};
    double worst = -999, lmin = 1e9, lmax = -1e9, gain, rms;
    int w, k, ww = 0, wn = 0;
    clock_t t0;

    if (argc > 1 && !strcmp(argv[1], "rho")) {                  /* the table for dm_wtab.c */
        for (w = 0; w < WT_NW; w++) printf("%d,%s", rho_of(w), w % 16 == 15 ? "\n" : "");
        printf("\n");
        return 0;
    }
    for (w = 0; w < WT_NW; w++) CHECK(abs(rho_of(w) - WT_RHO[w]) <= 1, "WT_RHO[%d] is %d, the waves say %d", w, WT_RHO[w], rho_of(w));
    hort_reset();
    /* 1. accuracy: every wave at six pitches, no MORPH */
    for (w = 0; w < WT_NW; w++)
        for (k = 0; k < 6; k++) {
            double db;
            note(0, w, 0, NOTES[k], out, NREN, 0, 0);
            ref_wave(ref, NREN, w, NOTES[k], 0.0);
            db = fit(out, ref, 2048, NREN, &gain, &rms);
            if (db > worst) { worst = db; ww = w; wn = NOTES[k]; }
            if (db > byn[k]) byn[k] = db;
            if (k == 2) { const double l = 20 * log10(rms); if (l < lmin) lmin = l; if (l > lmax) lmax = l; }
        }
    printf("accuracy: the voice against its band-limited harmonics, worst residual %.1f dB (wave %d, note %d)\n", worst, ww, wn);
    printf("          worst by note (C2 C3 C4 C5 C6 C7): %.1f %.1f %.1f %.1f %.1f %.1f dB\n", byn[0], byn[1], byn[2], byn[3], byn[4], byn[5]);
    CHECK(worst < -42.0, "residual %.1f dB", worst);
    printf("level: the 65 waves at C4 within %.2f dB of each other (%.1f .. %.1f dBFS rms)\n", lmax - lmin, lmin, lmax);
    CHECK(lmax - lmin < 3.0, "levels differ by %.2f dB", lmax - lmin);

    /* 1b. what is not a harmonic: aliases and the interpolation's images, every wave at the same six pitches */
    {
        double wn2 = -999, tot = 0;
        int cnt = 0, w2 = 0, n2 = 0;
        for (w = 0; w < WT_NW; w++)
            for (k = 0; k < 6; k++) {
                double db;
                note(0, w, 0, NOTES[k], out, 16384 + 2048, 0, 0);
                db = nonharmonic(out + 2048, 16384, 261.6256 * pow(2.0, NOTES[k] / 12.0));
                tot += db; cnt++;
                if (db > wn2) { wn2 = db; w2 = w; n2 = NOTES[k]; }
            }
        printf("aliasing: energy off the harmonics, worst %.1f dB (wave %d, note %d), mean %.1f dB\n", wn2, w2, n2, tot / cnt);
        CHECK(wn2 < -48.0, "non-harmonic energy %.1f dB", wn2);
    }

    /* 2. MORPH is a crossfade: the voice at MORPH m against (1 - mu) A + mu B */
    {
        static const int M[5] = {1, 32, 64, 96, 127};
        double wm = -999;
        for (w = 0; w < WT_NW; w += 3)
            for (k = 0; k < 5; k++) {
                const double mu = M[k] * 258 / 32768.0;
                double db;
                note(1, w, M[k], 0, out, NREN, 0, 0);
                ref_wave(ref, NREN, w, 0, mu);
                db = fit(out, ref, 2048, NREN, &gain, &rms);
                if (db > wm) wm = db;
            }
        printf("morph: crossfade against the sum of the two waves, worst residual %.1f dB\n", wm);
        CHECK(wm < -42.0, "morph residual %.1f dB", wm);
    }

    /* 3. the level through a MORPH sweep, every adjacent pair (and saw <-> square) */
    {
        double dip = 0, bulge = 0;
        int dw = 0, bw = 0, m;
        for (w = 0; w < WT_NW; w++) {
            double r0 = 0, rmin = 1e9, rmax = 0;
            for (m = 0; m <= 127; m += 8) {
                double s = 0;
                int i;
                note(2, w, m, 0, out, 8192, 0, 0);
                for (i = 2048; i < 8192; i++) s += out[i] * out[i];
                s = sqrt(s / (8192 - 2048));
                if (!m) r0 = s;
                if (s < rmin) rmin = s;
                if (s > rmax) rmax = s;
            }
            if (20 * log10(rmin / r0) < dip) { dip = 20 * log10(rmin / r0); dw = w; }
            if (20 * log10(rmax / r0) > bulge) { bulge = 20 * log10(rmax / r0); bw = w; }
        }
        printf("morph level: deepest dip %.2f dB (wave %d -> %d), highest %.2f dB (wave %d)\n", dip, dw, wt_next(dw), bulge, bw);
        CHECK(dip > -4.0 && bulge < 4.0, "morph level dip %.2f bulge %.2f", dip, bulge);
    }

    /* 4. MORPH moved while the note sounds: no click (the largest step of the output against the static one's) */
    {
        double still = 0, moved = 0;
        int16_t k2[8] = {0, 127, 1, 0, 0, 0, 12, 56};
        int o, i;
        hort_trigger(0, HORT_WTAB, k2, 0, 100, 1000000);
        settle();
        for (o = 0; o < NREN; o += 128) hort_render(0, out + o, 128);
        for (i = 4096; i < NREN; i++) if (fabs(out[i] - out[i - 1]) > still) still = fabs(out[i] - out[i - 1]);
        hort_trigger(0, HORT_WTAB, k2, 0, 100, 1000000);
        settle();
        for (o = 0; o < NREN; o += 128) {
            hort_mod(0, 3, 0, (float)((o / 128) % 2));          /* MORPH jumps 0 <-> 127 each block */
            hort_render(0, out2 + o, 128);
        }
        for (i = 4096; i < NREN; i++) if (fabs(out2[i] - out2[i - 1]) > moved) moved = fabs(out2[i] - out2[i - 1]);
        printf("live MORPH: largest step %.4f (still %.4f)\n", moved, still);
        CHECK(moved < still * 1.6, "live morph clicks: %.4f against %.4f", moved, still);
    }

    /* 5. the cache: one wave on three tracks shares one block; three different waves hold six at most */
    {
        int16_t kk[12] = {0, 127, 5, 0, 64, 0, 85, 0, 0, 0, 20, 0};
        int e, used = 0, held[WT_NB] = {0};
        hort_reset();
        hort_trigger(0, HORT_WTAB, kk, 0, 100, 1000000);
        hort_trigger(1, HORT_WTAB, kk, 0, 100, 1000000);
        hort_trigger(2, HORT_WTAB, kk, 0, 100, 1000000);
        for (e = 0; e < WT_NB; e++) used += wt_ent[e].used != 0;
        CHECK(used == 2, "three voices on one wave take %d blocks, not 2 (the wave and its MORPH partner)", used);
        kk[2] = 9; hort_trigger(1, HORT_WTAB, kk, 0, 100, 1000000);
        kk[2] = 30; hort_trigger(2, HORT_WTAB, kk, 0, 100, 1000000);
        for (e = 0; e < WT_NB; e++) if (wt_ent[e].used) used = e;
        for (w = 0; w < 3; w++) { held[wt_hold[w][0]] = 1; held[wt_hold[w][1]] = 1; }
        for (e = 0, used = 0; e < WT_NB; e++) used += held[e];
        CHECK(used == 6, "three different waves hold %d blocks, not 6", used);
        settle();
        for (e = 0; e < WT_NB; e++) CHECK(wt_ent[e].rdy, "block %d not built", e);
        printf("cache: three voices on one wave share 2 blocks; on three waves they hold 6, all built\n");
    }

    /* 6. cost: the work of a block, and the blocks a cold wave needs; the render against ACID's */
    {
        int16_t kk[12] = {0, 127, 20, 0, 64, 0, 85, 0, 0, 0, 20, 0}, ka[12] = {0, 50, 40, 64, 64, 64, 0, 64};
        int i, blocks, r;
        double tw = 0, ta = 0, tr = 0;
        for (i = 0, blocks = 0; i < 4; i++) {
            hort_reset();
            kk[2] = (int16_t)(2 + i * 11);
            hort_trigger(0, HORT_WTAB, kk, -24, 100, 1000000);        /* (a low note: level 0, 64 harmonics, two tables) */
            t0 = clock();
            while (!wt_ent[(int)((uint32_t)slots[0].v.x[3] & 255u)].rdy) { wt_work(); blocks++; }
            tw += (double)(clock() - t0) / CLOCKS_PER_SEC;
        }
        printf("build: a cold low note needs %.1f blocks of wt_work (%.1f ms of audio before it is heard), %.3f ms of cpu on the host\n",
               blocks / 4.0, blocks / 4.0 * 64.0 / FSR * 1e3, tw / 4 * 1e3);
        for (r = 0; r < 20; r++) {
            hort_trigger(0, HORT_WTAB, kk, 0, 100, 1000000);
            settle();
            t0 = clock(); for (i = 0; i < 1500; i++) hort_render(0, out, 128); tr += (double)(clock() - t0) / CLOCKS_PER_SEC;
            hort_trigger(1, HORT_ACID, ka, 0, 100, 1000000);
            t0 = clock(); for (i = 0; i < 1500; i++) hort_render(1, out, 128); ta += (double)(clock() - t0) / CLOCKS_PER_SEC;
        }
        printf("render per 128 samples: WAVE %.5f ms, ACID %.5f ms (host)\n", tr / (20 * 1500) * 1e3, ta / (20 * 1500) * 1e3);
        (void)tw;
    }
    /* 7. osc 2, PW, unison, FM and sync: finite, sounding, not louder than a few dB over the plain voice, off by default */
    {
        static float ref[8192], got[8192];
        int16_t kk[12];
        double rr, rg;
        int c, i;
        static const struct { const char *name; int k[12]; } C[] = {
            {"osc 2 sine", {0, 127, 1, 0, 64, 90, 0, 0, 0, 0, 20, 0}},
            {"osc 2 triangle", {0, 127, 1, 0, 64, 90, 42, 0, 0, 0, 20, 0}},
            {"osc 2 saw, 7 up", {0, 127, 1, 0, 64, 90, 85, 0, 0, 7, 20, 0}},
            {"osc 2 pulse, detuned", {0, 127, 1, 0, 64, 90, 127, 0, 0, 0, 127, 0}},
            {"PW 20", {0, 127, 1, 127, 20, 0, 85, 0, 0, 0, 20, 0}},
            {"PW 110", {0, 127, 1, 127, 110, 0, 85, 0, 0, 0, 20, 0}},
            {"PW 20, half morph", {0, 127, 1, 64, 20, 0, 85, 0, 0, 0, 20, 0}},
            {"unison", {0, 127, 1, 0, 64, 0, 85, 0, 0, 0, 60, 1}},
            {"unison, wave 20", {0, 127, 20, 30, 64, 0, 85, 0, 0, 0, 127, 127}},
            {"FM", {0, 127, 1, 0, 64, 0, 85, 0, 60, 12, 20, 0}},
            {"FM, sine, deep", {0, 127, 20, 0, 64, 0, 0, 0, 127, 7, 20, 0}},
            {"sync", {0, 127, 1, 0, 64, 90, 85, 0, -1, 9, 20, 0}},
            {"sync, pulse", {0, 127, 20, 0, 64, 90, 127, 0, -127, 19, 20, 0}},
            {"all", {0, 127, 5, 50, 30, 80, 100, 40, 70, 5, 90, 80}},
        };
        note(0, 1, 0, 0, ref, 8192, 0, 0);
        for (i = 0, rr = 0; i < 8192; i++) rr += ref[i] * ref[i];
        rr = sqrt(rr / 8192);
        for (c = 0; c < (int)(sizeof C / sizeof C[0]); c++) {
            double peak = 0;
            for (i = 0; i < 12; i++) kk[i] = (int16_t)C[c].k[i];
            hort_trigger(0, HORT_WTAB, kk, 0, 100, 1000000);
            settle();
            for (i = 0; i < 8192; i += 128) hort_render(0, got + i, 128);
            for (i = 0, rg = 0; i < 8192; i++) { rg += got[i] * got[i]; if (fabs(got[i]) > peak) peak = fabs(got[i]); if (!(fabs(got[i]) < 10)) { rg = 1e30; break; } }
            rg = sqrt(rg / 8192);
            printf("  %-22s rms %.3f (plain saw %.3f), peak %.2f\n", C[c].name, rg, rr, peak);
            CHECK(rg > 0.02 * rr && rg < 4.0 * rr + 0.05 && peak < 4.0, "%s: rms %.3f peak %.2f", C[c].name, rg, peak);
        }
        /* the pulse's duty: the share of the turn above zero follows PW (0.06 + 0.88 PW / 127) */
        for (c = 4; c < 6; c++) {
            int up = 0;
            for (i = 0; i < 12; i++) kk[i] = (int16_t)C[c].k[i];
            kk[11] = 0;
            hort_trigger(0, HORT_WTAB, kk, -12, 100, 1000000);
            settle();
            for (i = 0; i < 8192; i += 128) hort_render(0, got + i, 128);
            for (i = 2048; i < 8192; i++) up += got[i] > 0.0f;
            { const double d = up / 6144.0, w = 0.06 + 0.88 * C[c].k[4] / 127.0;     /* (the long side is the one above or below zero) */
                printf("  PW %d: %.2f of the turn above zero\n", C[c].k[4], d);
                CHECK(fabs(d - w) < 0.08 || fabs(d - (1.0 - w)) < 0.08, "PW %d duty %.2f", C[c].k[4], d); }
        }
    }
    /* 8. detune in even cents: the increment moved by c cents is c cents away, to a hundredth, for every c and a spread of notes */
    {
        double worst = 0;
        int c, n;
        for (n = 0; n < 8; n++) {
            const uint32_t inc = acid_inc((24 + n * 12) * 16);
            for (c = -100; c <= 100; c++) {
                const double got = 1200.0 * log2((double)wt_cents(inc, c) / (double)inc), err = fabs(got - c);
                if (err > worst) worst = err;
            }
        }
        printf("detune: every cent from -100 to +100 within %.4f cents of exact\n", worst);
        CHECK(worst < 0.02, "detune error %.4f cents", worst);
    }
    /* 9. tuning: the phase increment for every pitch (1/16 semitone, 0 .. 127) against 2^(n/12) at 440 Hz, in cents */
    {
        double worst = 0, worst_semi = 0;
        int p16;
        for (p16 = 0; p16 <= 127 * 16; p16++) {
            const double hz = 440.0 * pow(2.0, ((double)p16 / 16.0 - 69.0) / 12.0), want = hz / FSR * 4294967296.0,
                         err = 1200.0 * log2((double)acid_inc(p16) / want);
            if (fabs(err) > worst) worst = fabs(err);
            if (p16 % 16 == 0 && fabs(err) > worst_semi) worst_semi = fabs(err);
        }
        printf("tuning: acid_inc over all %d pitches: worst %.4f cents (whole semitones: %.4f)\n", 127 * 16 + 1, worst, worst_semi);
        CHECK(worst < 1.0, "pitch error %.3f cents", worst);
    }
    /* 10. a note's cents past its semitone reach the voice: C4 and 37 cents, on a played note (not rounded to the semitone) */
    {
        int16_t kk[12] = {0, 127, 1, 0, 64, 0, 85, 0, 0, 0, 20, 0};
        int fcents, bad = 0;
        double worst = 0;
        for (fcents = -50; fcents <= 50; fcents += 7) {
            const double want = 261.6255653 * pow(2.0, fcents / 1200.0) / FSR * 4294967296.0;
            double err;
            hort_reset();
            hort_fine(fcents);
            hort_trigger(0, HORT_WTAB, kk, 0, 100, 1000000);
            err = 1200.0 * log2((double)slots[0].v.inc[0] / want);
            if (fabs(err) > worst) worst = fabs(err);
            bad += fabs(err) > 0.05;
        }
        printf("fine pitch: -50 .. +50 cents past C4 within %.4f cents of exact\n", worst);
        CHECK(!bad, "fine pitch off by %.3f cents", worst);
    }
    printf("%d problems\n", fails);
    return fails != 0;
}
