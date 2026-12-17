/* SPDX-License-Identifier: GPL-3.0-only
 * Fits a WAVE sound to a reference render: the converter (tools/infekt_presets.py) maps what maps one to one (wave, morph,
 * tune, sub, filter type) and leaves the envelope and filter values to this search, which renders the sound through the
 * engine and moves them until its spectrogram (1/3 octave bands, 16 time frames, 2 s) is as near as it gets to the
 * reference's. Reads a task file on stdin, one sound per line:
 *   NAME tune sub morph wave ftype f2type REFERENCE.wav   (f2type 0: no second filter; 1 low, 2 band, 3 high, after the first)
 * and prints per sound: NAME distance k1 sub atk sus rel cut res env e2dec e2dep f2cut f2res f2env level   (the values found; distance in dB)
 * The reference is a 24 bit stereo WAV from InfeKt's host renderer (46,875 Hz, a note held 1 s, released, 2 s in all).
 * Build: cc -O2 -std=gnu99 -I../app infekt_fit.c ../app/pl_engine.c ../app/pl_hort.c ../app/pl_lxr.c ../app/pl_data.c pl_plaits.o -lm -o /tmp/infekt_fit */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "pl_lxr.h"
#include "pl_app.h"
uint32_t plat_ticks(void) { return 0; }
void plat_midi_rt(uint8_t st) { (void)st; }

#define SR 44100
#define NS (2 * SR)
#define FR 16                    /* time frames */
#define NB 22                    /* bands: 1/3 octave from 100 Hz */
#define FL 4096
static sound_t kit[ENG_NBANK][ENG_NCH][ENG_NSND];
static float L[NS + 4096], R[NS + 4096];
static float ref[NS];

static void fft(double *re, double *im, int n)
{
    int i, j = 0, k, m;
    for (i = 1; i < n; i++) {
        int b = n >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j ^= b;
        if (i < j) { double t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (m = 2; m <= n; m <<= 1) {
        const double a = -6.283185307179586 / m;
        for (i = 0; i < n; i += m)
            for (k = 0; k < m / 2; k++) {
                const double wr = cos(a * k), wi = sin(a * k);
                const double xr = re[i + k + m / 2] * wr - im[i + k + m / 2] * wi, xi = re[i + k + m / 2] * wi + im[i + k + m / 2] * wr;
                re[i + k + m / 2] = re[i + k] - xr; im[i + k + m / 2] = im[i + k] - xi;
                re[i + k] += xr; im[i + k] += xi;
            }
    }
}
/* band levels in dB: FR frames of the 2 s, NB bands */
static void spectro(const float *x, float *out)
{
    static double re[FL], im[FL];
    int f, i, b;
    for (f = 0; f < FR; f++) {
        const int at = f * (NS - FL) / (FR - 1);
        double e[NB] = {0};
        for (i = 0; i < FL; i++) { const double w = 0.5 - 0.5 * cos(6.283185307179586 * i / FL); re[i] = x[at + i] * w; im[i] = 0; }
        fft(re, im, FL);
        for (i = 1; i < FL / 2; i++) {
            const double hz = (double)i * SR / FL;
            b = (int)floor(3.0 * log2(hz / 100.0));
            if (b >= 0 && b < NB) e[b] += re[i] * re[i] + im[i] * im[i];
        }
        for (b = 0; b < NB; b++) out[f * NB + b] = (float)(10.0 * log10(e[b] + 1e-3));
    }
}
static float refspec[FR * NB];

static void render(const sound_t *s)
{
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
    for (o = 0; o < NS; o++) L[o] = 0.5f * (L[o] + R[o]);
}
static double dist(const sound_t *s, double *lvl_db)
{
    static float sp[FR * NB];
    double d = 0, w = 0, m = 0, mr = 0;
    int i;
    render(s);
    for (i = 0; i < NS; i++) if (!isfinite(L[i])) return 1e9;
    spectro(L, sp);
    for (i = 0; i < FR * NB; i++) {
        const double r = refspec[i], a = sp[i], wt = r > -20.0 ? 1.0 : 0.3;     /* (bands with something in the reference count most) */
        d += wt * (a - r) * (a - r);
        w += wt;
    }
    for (i = 0; i < NS; i++) { m += (double)L[i] * L[i]; mr += (double)ref[i] * ref[i]; }
    if (lvl_db) *lvl_db = 10.0 * log10((m + 1e-12) / (mr + 1e-12));
    return sqrt(d / w);
}
static int readwav(const char *fn)
{
    FILE *f = fopen(fn, "rb");
    unsigned char h[44];
    static double tmp[200000];
    int n, i;
    long len;
    if (!f) return -1;
    if (fread(h, 1, 44, f) != 44) { fclose(f); return -1; }
    fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 44, SEEK_SET);
    n = (int)((len - 44) / 6);
    if (n > 200000) n = 200000;
    for (i = 0; i < n; i++) {
        unsigned char b[6];
        int l, r;
        if (fread(b, 1, 6, f) != 6) break;
        l = (b[0] | b[1] << 8 | b[2] << 16); if (l & 0x800000) l -= 0x1000000;
        r = (b[3] | b[4] << 8 | b[5] << 16); if (r & 0x800000) r -= 0x1000000;
        tmp[i] = 0.5 * ((double)l + (double)r) / 8388608.0;
    }
    fclose(f);
    for (i = 0; i < NS; i++) {       /* 46,875 Hz -> 44,100 Hz, linear */
        const double p = (double)i * 46875.0 / SR;
        const int k = (int)p;
        ref[i] = k + 1 < n ? (float)(tmp[k] + (tmp[k + 1] - tmp[k]) * (p - k)) : 0.0f;
    }
    return 0;
}

enum { P_K1, P_SUB, P_ATK, P_SUS, P_REL, P_CUT, P_RES, P_ENV, P_E2DEC, P_E2DEP, P_F2CUT, P_F2RES, P_F2ENV, P_PW, P_O2, P_XMOD, P_DET, P_LEV, P_N };
static int LO[P_N], HI[P_N];
static const int LO0[P_N] = {0, 0, 0, 0, 0, 0, 0, -127, 0, -127, 0, 0, -127, 0, 0, 0, 0, 5};
static const int HI0[P_N] = {127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 100, 400};
/* the sound's fixed part: p[2 + knob] of WAVE: TUNE DECAY WAVE MORPH PW O2 O2SHP SUB XMOD O2TUN DETUNE UNISON */
static void apply(sound_t *s, const int *v, int xmode)
{
    s->p[3] = (float)v[P_K1];
    s->p[6] = (float)v[P_PW];
    s->p[7] = (float)v[P_O2];
    s->p[9] = (float)v[P_SUB];
    s->p[10] = (float)(xmode == 2 ? -1 : xmode == 1 ? v[P_XMOD] : 0);
    s->p[12] = (float)v[P_DET];
    s->x[X_ATK] = (uint8_t)v[P_ATK]; s->x[X_SUS] = (uint8_t)v[P_SUS]; s->x[X_REL] = (uint8_t)v[P_REL];
    s->x[X_CUT] = (uint8_t)v[P_CUT]; s->x[X_RES] = (uint8_t)v[P_RES]; s->x[X_ENV] = (uint8_t)(int8_t)v[P_ENV];
    s->x[X_E2DEC] = (uint8_t)v[P_E2DEC]; s->x[X_E2DEP] = (uint8_t)(int8_t)v[P_E2DEP];
    s->x[X_E2DEST] = v[P_E2DEP] ? 2 : 0;                 /* envelope 2 on the cutoff of filter 1 */
    s->x[X_F2CUT] = (uint8_t)v[P_F2CUT]; s->x[X_F2RES] = (uint8_t)v[P_F2RES]; s->x[X_F2ENV] = (uint8_t)(int8_t)v[P_F2ENV];
    s->p[17] = (float)v[P_LEV] / 100.0f;
}
static int geti(const char *line, const char *key, int def)
{
    char pat[40];
    const char *at;
    snprintf(pat, sizeof pat, " %s=", key);
    at = strstr(line, pat);
    return at ? atoi(at + strlen(pat)) : def;
}

int main(void)
{
    char line[1024];
    eng_init(SR);
    while (fgets(line, sizeof line, stdin)) {
        char name[32], wav[400];
        int v[P_N], i, step, round, xmode, f2type, ftype;
        sound_t s;
        double best, lvl;
        if (sscanf(line, "%31s %399s", name, wav) != 2) continue;
        if (readwav(wav)) { printf("%s unreadable\n", name); continue; }
        spectro(ref, refspec);
        memset(&s, 0, sizeof s);
        ftype = geti(line, "ftype", 1);
        f2type = geti(line, "f2", 0);
        xmode = geti(line, "xmode", 0);
        s.p[0] = 4.0f; s.p[1] = (float)HORT_WTAB;
        s.p[2] = (float)geti(line, "tune", 0); s.p[4] = (float)geti(line, "wave", 1); s.p[5] = (float)geti(line, "morph", 0);
        s.p[8] = (float)geti(line, "o2shape", 85); s.p[11] = (float)geti(line, "o2tune", 0); s.p[13] = (float)geti(line, "uni", 0);
        s.x[X_FTYPE] = (uint8_t)ftype;
        s.x[X_F2TYPE] = (uint8_t)f2type;
        memcpy(LO, LO0, sizeof LO); memcpy(HI, HI0, sizeof HI);
        {
            const int init[P_N] = {127, geti(line, "sub", 0), 0, 127, 40, 30, 20, 0, 60, 0, 0, 0, 0, geti(line, "pw0", 64),
                                   geti(line, "o2", 0), xmode == 1 ? 40 : 0, 20, 100};
            memcpy(v, init, sizeof v);
            v[P_F2CUT] = f2type == 3 || f2type == 7 ? 127 : f2type == 2 ? 64 : 0;
        }
        if (xmode != 1) LO[P_XMOD] = HI[P_XMOD] = 0;
        if (!v[P_O2] && xmode == 0) LO[P_O2] = HI[P_O2] = 0;
        if (!geti(line, "uni", 0) && !geti(line, "o2", 0)) LO[P_DET] = HI[P_DET] = 0;
        if (!geti(line, "pwon", 0)) LO[P_PW] = HI[P_PW] = 64;
        apply(&s, v, xmode);
        best = dist(&s, &lvl);
        v[P_LEV] = (int)pl_clampf((float)v[P_LEV] * (float)pow(10.0, -lvl / 20.0), 5.0f, 400.0f);   /* level first */
        apply(&s, v, xmode);
        best = dist(&s, &lvl);
        for (round = 0; round < 4; round++)
            for (step = 32; step >= 1; step /= 2)
                for (i = 0; i < P_N; i++) {
                    int dir;
                    if (LO[i] == HI[i]) continue;
                    for (dir = -1; dir <= 1; dir += 2) {
                        int keep = v[i], again = 1;
                        while (again) {
                            int nv = v[i] + dir * (i == P_LEV ? step * 3 : step);
                            double d, l2;
                            if (nv < LO[i] || nv > HI[i]) break;
                            v[i] = nv; apply(&s, v, xmode);
                            d = dist(&s, &l2);
                            if (d < best - 0.01) { best = d; keep = nv; } else { again = 0; v[i] = keep; }
                        }
                        v[i] = keep;
                    }
                    apply(&s, v, xmode);
                }
        printf("%s %.2f", name, best);
        for (i = 0; i < P_N; i++) printf(" %d", v[i]);
        printf("\n");
        fflush(stdout);
    }
    return 0;
}
