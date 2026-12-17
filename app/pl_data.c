/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the constant tables, transcribed from PlayLoop's main.lua: the 48 factory sounds,
 * the sound lab's value specs, the punch-in effects and the randomizer's eight styles. */
#include "pl_app.h"
#include "pl_env.h"

/* family, name, then wave, freq, oAtk, oDec, mMode, mRate, mAmt, fMode, nFreq, nQ, nShape, nAtk,
 * nDec, mix, dist, eqFreq, eqGain, level. Stored small: each value as a whole number of its own unit
 * (1/100 hz, 1/1000 s ...), enough digits for every value here; lab_f divides it back, which gives the very float
 * the decimal in the source is. */
typedef struct {
    const char *name;
    int32_t freq, rate;                  /* 1/100 */
    int16_t oatk, odec, mamt, ndec, nfreq, eqf;     /* 1/1000, 1/1000, 1/100, 1/1000, 1, 1 */
    uint8_t wave, mmode, fmode, nq, nshape, natk, mix, dist, eqg, level;   /* 1, 1, 1, 1/10, 1/10, 1/1000, 1/100, 1/100, 1, 1/100 */
    char fam;
} lfac_t;
#define LF(fam, name, wave, freq, oatk, odec, mmode, mrate, mamt, fmode, nfreq, nq, nshape, natk, ndec, mix, dist, eqf, eqg, level) \
    {name, (int32_t)QN(freq, 100), (int32_t)QN(mrate, 100), (int16_t)QN(oatk, 1000), (int16_t)QN(odec, 1000), \
     (int16_t)QN(mamt, 100), (int16_t)QN(ndec, 1000), (int16_t)QN(nfreq, 1), (int16_t)QN(eqf, 1), \
     (uint8_t)QN(wave, 1), (uint8_t)QN(mmode, 1), (uint8_t)QN(fmode, 1), (uint8_t)QN(nq, 10), (uint8_t)QN(nshape, 10), \
     (uint8_t)QN(natk, 1000), (uint8_t)QN(mix, 100), (uint8_t)QN(dist, 100), (uint8_t)QN(eqg, 1), (uint8_t)QN(level, 100), fam}
static const lfac_t LAB_F[] = {
    LF('K', "kick", 0, 52, 0, 0.45f, 0, 0.1f, 30, 0, 3000, 0.7f, 0, 0, 0.03f, 0.08f, 0.35f, 90, 3, 1),
    LF('K', "long kick", 0, 46, 0, 1.4f, 0, 0.16f, 20, 0, 2000, 0.7f, 0, 0, 0.02f, 0.04f, 0.2f, 60, 3, 1),
    LF('K', "zap kick", 1, 55, 0, 0.5f, 0, 0.5f, 44, 0, 2000, 0.7f, 0, 0, 0.02f, 0, 0.5f, 100, 2, 0.9f),
    LF('K', "tom", 0, 95, 0, 0.6f, 0, 0.25f, 12, 0, 1500, 0.7f, 0, 0, 0.03f, 0.06f, 0.15f, 0, 0, 0.9f),
    LF('K', "punch", 0, 55, 0, 0.5f, 0, 0.06f, 36, 0, 4000, 0.7f, 0, 0, 0.015f, 0.12f, 0.45f, 100, 2, 1),
    LF('K', "sub", 0, 42, 0, 1, 0, 0.2f, 12, 0, 1000, 0.7f, 0, 0, 0.01f, 0, 0.1f, 50, 4, 1),
    LF('K', "hard kick", 0, 58, 0, 0.35f, 0, 0.04f, 48, 1, 2500, 1, 0, 0, 0.01f, 0.1f, 0.85f, 120, 3, 0.85f),
    LF('K', "click kick", 1, 70, 0, 0.18f, 0, 0.02f, 30, 2, 5000, 0.8f, 0, 0, 0.005f, 0.2f, 0.2f, 0, 0, 1),
    LF('K', "low tom", 0, 75, 0, 0.7f, 0, 0.3f, 10, 0, 1200, 0.7f, 0, 0, 0.03f, 0.05f, 0.1f, 0, 0, 0.95f),
    LF('K', "fm kick", 0, 50, 0, 0.4f, 1, 75, 0.6f, 0, 2000, 0.7f, 0, 0, 0.01f, 0, 0.3f, 0, 0, 0.95f),
    LF('K', "boom", 0, 38, 0, 2.5f, 0, 0.3f, 18, 0, 800, 0.7f, 0, 0, 0.05f, 0.03f, 0.25f, 60, 4, 1),
    LF('K', "grit kick", 2, 50, 0, 0.4f, 0, 0.08f, 30, 0, 3000, 0.7f, 0, 0, 0.02f, 0.05f, 0.9f, 200, 3, 0.8f),
    LF('S', "snare", 1, 185, 0, 0.22f, 0, 0.12f, 8, 2, 1800, 0.8f, 0, 0, 0.3f, 0.55f, 0.3f, 220, 3, 0.9f),
    LF('S', "clap", 0, 200, 0, 0.05f, 0, 0.1f, 0, 1, 1300, 1.8f, 2, 0, 0.35f, 1, 0.3f, 1200, 3, 1),
    LF('S', "rim", 0, 430, 0, 0.07f, 1, 1180, 0.2f, 2, 3000, 0.8f, 0, 0, 0.04f, 0.2f, 0.5f, 0, 0, 0.9f),
    LF('S', "dirty", 0, 165, 0, 0.3f, 2, 2500, 0.3f, 0, 6000, 0.9f, 1, 0, 0.28f, 0.5f, 0.55f, 200, 2, 0.85f),
    LF('S', "crisp", 1, 190, 0, 0.15f, 0, 0.05f, 6, 2, 2500, 0.7f, 0, 0, 0.25f, 0.65f, 0.25f, 6000, 3, 0.9f),
    LF('S', "brush", 0, 200, 0, 0.05f, 0, 0.05f, 0, 1, 4000, 0.6f, 1, 0.03f, 0.25f, 0.95f, 0.1f, 0, 0, 1.4f),
    LF('S', "snap", 0, 1200, 0, 0.02f, 0, 0.01f, 12, 1, 2200, 2.5f, 0, 0, 0.06f, 0.9f, 0.2f, 0, 0, 0.9f),
    LF('S', "big clap", 0, 200, 0, 0.05f, 0, 0.1f, 0, 1, 1100, 1.5f, 2, 0, 0.6f, 1, 0.35f, 1500, 3, 1),
    LF('S', "lofi", 1, 220, 0, 0.12f, 2, 1500, 0.4f, 0, 3000, 0.8f, 0, 0, 0.18f, 0.6f, 0.7f, 800, 4, 0.8f),
    LF('S', "tight", 1, 240, 0, 0.08f, 0, 0.03f, 10, 2, 3500, 0.9f, 0, 0, 0.09f, 0.55f, 0.4f, 0, 0, 0.9f),
    LF('S', "noise hit", 0, 200, 0, 0.02f, 0, 0.01f, 0, 0, 5000, 0.7f, 0, 0, 0.35f, 1, 0.6f, 0, 0, 0.75f),
    LF('S', "trap snare", 1, 210, 0, 0.18f, 0, 0.04f, 14, 1, 4500, 0.9f, 0, 0, 0.22f, 0.7f, 0.45f, 5000, 4, 0.85f),
    LF('H', "hat", 0, 5300, 0, 0.06f, 1, 7900, 0.5f, 2, 7500, 1.2f, 0, 0, 0.08f, 0.7f, 0, 9000, 3, 0.7f),
    LF('H', "open hat", 0, 5300, 0, 0.5f, 1, 7900, 0.5f, 2, 7500, 1.2f, 0, 0, 0.6f, 0.7f, 0, 9000, 3, 0.65f),
    LF('H', "shaker", 0, 1000, 0, 0.01f, 0, 0.1f, 0, 1, 5500, 1.6f, 1, 0.02f, 0.1f, 1, 0, 0, 0, 0.8f),
    LF('H', "ride", 0, 3100, 0, 1.2f, 1, 4770, 0.6f, 2, 6000, 1, 0, 0, 0.7f, 0.3f, 0, 8000, 2, 0.5f),
    LF('H', "fm hat", 0, 6000, 0, 0.04f, 1, 9200, 0.7f, 2, 8000, 1, 0, 0, 0.05f, 0.75f, 0, 10000, 3, 0.7f),
    LF('H', "tick", 0, 8000, 0, 0.015f, 0, 0.01f, 0, 2, 9000, 1, 0, 0, 0.02f, 0.9f, 0, 0, 0, 0.75f),
    LF('H', "pedal", 0, 5300, 0, 0.04f, 1, 7900, 0.5f, 1, 7000, 1.5f, 0, 0.005f, 0.12f, 0.75f, 0, 0, 0, 0.85f),
    LF('H', "crash", 0, 3700, 0, 1.8f, 1, 5900, 0.8f, 2, 5000, 0.8f, 0, 0.005f, 1.8f, 0.75f, 0.1f, 9000, 3, 0.45f),
    LF('H', "tambo", 0, 7000, 0, 0.02f, 1, 9500, 0.4f, 1, 9000, 2, 2, 0, 0.15f, 0.9f, 0, 0, 0, 0.7f),
    LF('H', "air hat", 0, 1000, 0, 0.01f, 0, 0.1f, 0, 2, 9500, 0.7f, 0, 0, 0.07f, 1, 0, 0, 0, 0.95f),
    LF('H', "metal", 2, 3200, 0, 0.3f, 1, 4510, 1.2f, 1, 6500, 3, 0, 0, 0.2f, 0.4f, 0.2f, 0, 0, 0.55f),
    LF('H', "dust hat", 0, 5000, 0, 0.05f, 2, 8000, 0.6f, 1, 6000, 1.2f, 0, 0, 0.07f, 0.8f, 0.5f, 0, 0, 0.6f),
    LF('P', "cowbell", 1, 540, 0, 0.35f, 1, 800, 0.25f, 1, 800, 1, 0, 0, 0.01f, 0, 0.35f, 800, 4, 0.7f),
    LF('P', "conga", 0, 220, 0, 0.35f, 0, 0.08f, 7, 0, 2500, 0.7f, 0, 0, 0.02f, 0.06f, 0.1f, 0, 0, 0.9f),
    LF('P', "zap", 2, 300, 0, 0.3f, 0, 0.35f, 40, 0, 2000, 0.7f, 0, 0, 0.01f, 0, 0.3f, 0, 0, 0.6f),
    LF('P', "clave", 0, 1800, 0, 0.09f, 0, 0.02f, 5, 0, 2000, 0.7f, 0, 0, 0.01f, 0, 0.2f, 0, 0, 0.8f),
    LF('P', "bongo", 0, 330, 0, 0.2f, 0, 0.05f, 5, 0, 2500, 0.7f, 0, 0, 0.01f, 0.05f, 0.1f, 0, 0, 0.9f),
    LF('P', "blip", 1, 880, 0, 0.08f, 0, 0.01f, 12, 0, 2000, 0.7f, 0, 0, 0.01f, 0, 0.2f, 0, 0, 0.7f),
    LF('P', "laser", 2, 1200, 0, 0.25f, 0, 0.25f, 48, 0, 2000, 0.7f, 0, 0, 0.01f, 0, 0.3f, 0, 0, 0.55f),
    LF('P', "bell", 0, 660, 0, 0.9f, 1, 1520, 0.8f, 0, 2000, 0.7f, 0, 0, 0.01f, 0, 0, 0, 0, 0.95f),
    LF('P', "wood", 1, 1050, 0, 0.06f, 0, 0.01f, 4, 1, 1500, 2, 0, 0, 0.01f, 0.05f, 0.2f, 0, 0, 0.85f),
    LF('P', "timbale", 1, 420, 0, 0.4f, 0, 0.05f, 5, 1, 3000, 1, 0, 0, 0.05f, 0.25f, 0.2f, 0, 0, 0.8f),
    LF('P', "rise", 0, 180, 0, 0.5f, 0, 0.4f, -24, 0, 2000, 0.7f, 0, 0, 0.01f, 0, 0.2f, 0, 0, 0.8f),
    LF('P', "glitch", 2, 2000, 0, 0.05f, 2, 6000, 1.5f, 1, 3000, 4, 0, 0, 0.04f, 0.5f, 0.8f, 0, 0, 0.6f),
    /* 2.2: synth voices (VOICE synth). wave 3, freq (a C), attack, decay, MACHINE (dual pulse tone bits), colour, sub,
     * filter, cutoff, reso, envelope (octaves), glide, filter decay, noise, drive, eq hz, eq db, level */
    LF('T', "rubber", 3, 65.41f, 0, 0.55f, 0, 0.32f, 0.45f, 0, 280, 2.4f, 3.2f, 0, 0.16f, 0, 0.35f, 90, 3, 0.85f),
    LF('T', "acid", 3, 65.41f, 0, 0.4f, 0, 0.12f, 0, 0, 230, 7.5f, 4.5f, 0.06f, 0.2f, 0, 0.55f, 0, 0, 0.8f),
    LF('T', "sync", 3, 130.81f, 0.004f, 1.1f, 0, 0.9f, 0.2f, 0, 3800, 1.3f, 1.2f, 0.03f, 0.45f, 0, 0.3f, 2500, 3, 0.8f),
    LF('T', "reese", 3, 65.41f, 0.01f, 1.6f, 0, 0.5f, 0.35f, 0, 700, 1.6f, 1.2f, 0.1f, 0.9f, 0, 0.5f, 0, 0, 0.85f),
    LF('T', "brass", 3, 130.81f, 0.025f, 1, 2, 0.62f, 0, 0, 5000, 0.8f, 1, 0, 0.35f, 0, 0.25f, 1800, 2, 0.85f),
    LF('T', "bell", 3, 523.25f, 0, 2.4f, 2, 0.9f, 0, 0, 9000, 0.7f, 0, 0, 1, 0, 0, 0, 0, 0.9f),
    LF('T', "fm bass", 3, 65.41f, 0, 0.45f, 2, 0.48f, 0.35f, 0, 1800, 1.2f, 1.5f, 0, 0.12f, 0, 0.45f, 0, 0, 0.9f),
    LF('T', "e.piano", 3, 261.63f, 0.002f, 1.6f, 2, 0.3f, 0, 0, 4500, 0.7f, 0.5f, 0, 0.7f, 0, 0.1f, 0, 0, 0.95f),
    LF('T', "pad", 3, 130.81f, 0.7f, 4, 1, 0.3f, 0.25f, 0, 1100, 1.4f, 1.2f, 0, 2.5f, 0.03f, 0.15f, 3000, 2, 0.9f),
    LF('T', "stab", 3, 130.81f, 0, 0.4f, 1, 0.55f, 0.2f, 0, 1500, 3.2f, 2.6f, 0, 0.16f, 0, 0.35f, 0, 0, 0.85f),
    LF('T', "chip", 3, 523.25f, 0, 0.3f, 3, 0.68f, 0.3f, 0, 12000, 0.7f, 0, 0, 0.2f, 0, 0, 0, 0, 0.7f),
    LF('T', "grit", 3, 65.41f, 0, 0.5f, 3, 0.95f, 0.5f, 0, 1900, 3, 2.2f, 0, 0.2f, 0, 0.6f, 0, 0, 0.85f),
};

/* Hortator's engines (VOICE engine) and their presets: last, saved songs name the sounds above by index.
 * An engine sound is its model, eight whole-numbered knobs and a level; the other values are 0. */
typedef struct { const char *name; char fam; uint8_t model; int8_t k[8]; uint8_t level; } hfac_t;   /* level in 1/100 */
static const hfac_t LAB_H[] = {
#include "pl_hort_presets.h"
};
/* WAVE sounds converted from another synth's patches (tools/infekt_presets.py), from app/hort_private/: a personal build's
 * own, never in git or the browser build (HORT_NO_PRIVATE). Rows {name, TUNE DECAY WAVE MORPH SUB RING RTUNE GATE, level,
 * the 16 filter and envelope bytes}; without the file there are none. */
#if defined(__has_include) && !defined(HORT_NO_PRIVATE)
#if __has_include("hort_private/pl_infekt_presets.h")
typedef struct { const char *name; int8_t k[12]; uint8_t level; uint8_t x[ENG_NX]; } ifac_t;
static const ifac_t LAB_I[] = {
#include "hort_private/pl_infekt_presets.h"
};
#define NINFEKT ((int)(sizeof LAB_I / sizeof LAB_I[0]))
#define HAVE_INFEKT 1
#endif
#endif
#ifndef HAVE_INFEKT
#define NINFEKT 0
#endif
#define NCLASSIC ((int)(sizeof LAB_F / sizeof LAB_F[0]))
#define NHORT ((int)(sizeof LAB_H / sizeof LAB_H[0]))
const int LAB_NF = (int)(sizeof LAB_F / sizeof LAB_F[0] + sizeof LAB_H / sizeof LAB_H[0]) + NINFEKT;

factory_t lab_f(int i)
{
    factory_t f;
    const hfac_t *h;
    int k;
    if (i < NCLASSIC) {
        const lfac_t *c = &LAB_F[i];
        f.fam = c->fam;
        f.name = c->name;
        f.p[0] = c->wave;       f.p[1] = (float)c->freq / 100.0f;   f.p[2] = (float)c->oatk / 1000.0f;
        f.p[3] = (float)c->odec / 1000.0f;                          f.p[4] = c->mmode;
        f.p[5] = (float)c->rate / 100.0f;                           f.p[6] = (float)c->mamt / 100.0f;
        f.p[7] = c->fmode;      f.p[8] = c->nfreq;                  f.p[9] = (float)c->nq / 10.0f;
        f.p[10] = (float)c->nshape / 10.0f;                         f.p[11] = (float)c->natk / 1000.0f;
        f.p[12] = (float)c->ndec / 1000.0f;                         f.p[13] = (float)c->mix / 100.0f;
        f.p[14] = (float)c->dist / 100.0f;                          f.p[15] = 0.0f;   /* (the eq: a bell in a filter now, lab_x) */
        f.p[16] = 0.0f;         f.p[17] = (float)c->level / 100.0f;
        return f;
    }
    for (k = 0; k < ENG_NPARAM; k++) f.p[k] = 0.0f;
    f.p[0] = 4.0f;                       /* VOICE: engine */
#ifdef HAVE_INFEKT
    if (i >= NCLASSIC + NHORT) {
        const ifac_t *w = &LAB_I[i - NCLASSIC - NHORT];
        f.fam = 'T';
        f.name = w->name;
        f.p[1] = (float)HORT_WTAB;
        for (k = 0; k < 12; k++) f.p[2 + k] = (float)w->k[k];
        f.p[17] = (float)w->level / 100.0f;
        return f;
    }
#endif
    h = &LAB_H[i - NCLASSIC];
    f.fam = h->fam;
    f.name = h->name;
    f.p[1] = (float)h->model;
    for (k = 0; k < 8; k++) f.p[2 + k] = (float)h->k[k];
    if (h->model == HORT_WTAB) { f.p[10] = 0; f.p[11] = 0; f.p[12] = 20; f.p[13] = 0; }   /* WAVE's last four: XMOD, O2 TUNE, DETUNE, UNISON */
    f.p[17] = (float)h->level / 100.0f;
    return f;
}

/* the filter and envelope bytes of preset i (the converted ones carry them; the others: none, as lab_factory zeroes them) */
int lab_x(int i, uint8_t *x)
{
#ifdef HAVE_INFEKT
    if (i >= NCLASSIC + NHORT && i < LAB_NF) { int k; for (k = 0; k < ENG_NX; k++) x[k] = LAB_I[i - NCLASSIC - NHORT].x[k]; return 1; }
#endif
    if (i < NCLASSIC && LAB_F[i].eqg) {          /* the eq of the table is a bell: a drum's in its filter 1, a synth's in its filter 2 */
        const lfac_t *c = &LAB_F[i];
        const uint8_t res = (uint8_t)((0.5f + (float)c->eqg / 36.0f) * 127.0f + 0.5f), cut = (uint8_t)(127 - vcf_hz_i((float)c->eqf));
        if (c->wave == 3) { x[X_F2TYPE] = 4; x[X_F2CUT] = cut; x[X_F2RES] = res; }
        else { x[X_FTYPE] = 5; x[X_CUT] = cut; x[X_RES] = res; }
        return 1;
    }
    (void)i; (void)x;
    return 0;
}

/* ------------------------------------------------------------ the sound lab's values */
static const char *const L_WAVE[] = {"sine", "tri", "saw", "synth", "engine"};   /* the voices of PL_SYNTH, PL_ENGINE */
static const char *const L_SWAVE[] = {"dual", "pulse", "tone", "bits"};
static const char *const L_MOD[] = {"sweep", "fm", "noise"};
static const char *const L_FILT[] = {"low", "band", "high"};
static const char *const L_SHAPE[] = {"exp", "linear", "clap"};
#define ST12 1.0594631f            /* 2^(1/12) */
#define ST6 1.1224620f             /* 2^(1/6) */
/* rate and amount: per mod mode (sweep, fm, noise) */
static const labp_t RATE_ALT[3] = {
    {5, "RATE", "speed of the mod", 0, 0, 0.005f, 1.5f, 1.15f, 0, 0, 1, 0},
    {5, "RATE", "speed of the mod", 0, 0, 20, 12000, ST6, 0, 0, 0, 0},
    {5, "RATE", "speed of the mod", 0, 0, 20, 12000, ST6, 0, 0, 0, 0},
};
static const labp_t AMT_ALT[3] = {
    {6, "AMOUNT", "depth of the mod", 0, 0, -48, 72, 0, 1, 0, 3, 0},
    {6, "AMOUNT", "depth of the mod", 0, 0, 0, 3, 0, 0.05f, 0, 2, 0},
    {6, "AMOUNT", "depth of the mod", 0, 0, 0, 3, 0, 0.05f, 0, 2, 0},
};
const labp_t LABP[ENG_NPARAM] = {
    {0, "WAVE", "sine, triangle, saw, a synth or an engine", L_WAVE, 5, 0, 4, 0, 0, 0, 6, 0},
    {1, "PITCH", "body frequency in hz", 0, 0, 20, 9000, ST12, 0, 0, 0, 0},
    {2, "ATTACK", "fade in of the body", 0, 0, 0.001f, 0.3f, 1.25f, 0, 1, 1, 0},
    {3, "DECAY", "length of the body", 0, 0, 0.01f, 4, 1.12f, 0, 0, 1, 0},
    {4, "MOD", "pitch sweep, fm or noise", L_MOD, 3, 0, 2, 0, 0, 0, 6, 0},
    {5, "RATE", "speed of the mod", 0, 0, 0, 0, 0, 0, 0, 0, RATE_ALT},
    {6, "AMOUNT", "depth of the mod", 0, 0, 0, 0, 0, 0, 0, 0, AMT_ALT},
    {7, "FILTER", "noise filter type", L_FILT, 3, 0, 2, 0, 0, 0, 6, 0},
    {8, "CUTOFF", "noise filter in hz", 0, 0, 60, 16000, ST6, 0, 0, 0, 0},
    {9, "RESO", "filter resonance", 0, 0, 0.3f, 6, 1.12f, 0, 0, 5, 0},
    {10, "SHAPE", "noise envelope", L_SHAPE, 3, 0, 2, 0, 0, 0, 6, 0},
    {11, "ATTACK", "fade in of the noise", 0, 0, 0.001f, 0.3f, 1.25f, 0, 1, 1, 0},
    {12, "DECAY", "length of the noise", 0, 0, 0.005f, 4, 1.12f, 0, 0, 1, 0},
    {13, "NOISE", "body to noise", 0, 0, 0, 1, 0, 0.05f, 0, 2, 0},
    {14, "DRIVE", "saturation", 0, 0, 0, 1, 0, 0.05f, 0, 2, 0},
    {15, "CHORUS", "send to the chorus", 0, 0, 0, 1, 0, 0.05f, 0, 2, 0},
    {16, "PHASER", "send to the phaser", 0, 0, 0, 1, 0, 0.05f, 0, 2, 0},
    {17, "LEVEL", "volume of the sound", 0, 0, 0, 1.5f, 0, 0.05f, 0, 2, 0},
};
/* the edit grid: columns along the signal path (indexes into LABP, 255 = empty). No filter and no envelope here:
 * those are the ENV pages' */
const uint8_t LAB_COLS[3][4] = {
    {0, 1, 4, 6}, {5, 13, 10, 255}, {14, 17, 15, 16},
};
const char *const LAB_COLNAME[3] = {"OSC", "MORE", "OUT"};

/* a synth voice's 18 values (2.2): the same places, read as a synth (VOICE back to saw: a drum again) */
const labp_t LABP_S[ENG_NPARAM] = {
    {0, "VOICE", "a drum, a synth or an engine", L_WAVE, 5, 0, 4, 0, 0, 0, 6, 0},
    {1, "NOTE", "the note it plays", 0, 0, 16, 4200, ST12, 0, 0, 7, 0},
    {2, "ATTACK", "fade in", 0, 0, 0.001f, 2, 1.25f, 0, 1, 1, 0},
    {3, "DECAY", "length of the note", 0, 0, 0.02f, 8, 1.12f, 0, 0, 1, 0},
    {4, "MACHINE", "dual saws, pulses, fm tone or bits", L_SWAVE, 4, 0, 3, 0, 0, 0, 6, 0},
    {5, "COLOR", "detune then sync, width, fm or crush", 0, 0, 0, 1, 0, 0.05f, 0, 2, 0},
    {6, "SUB", "an octave below", 0, 0, 0, 1, 0, 0.05f, 0, 2, 0},
    {7, "FILTER", "low, band or high pass", L_FILT, 3, 0, 2, 0, 0, 0, 6, 0},
    {8, "CUTOFF", "filter in hz", 0, 0, 40, 16000, ST6, 0, 0, 0, 0},
    {9, "RESO", "filter resonance", 0, 0, 0.5f, 12, 1.12f, 0, 0, 5, 0},
    {10, "ENV", "filter envelope, octaves", 0, 0, -4, 6, 0, 0.25f, 0, 8, 0},
    {11, "GLIDE", "slide into the next note", 0, 0, 0.005f, 1, 1.25f, 0, 1, 1, 0},
    {12, "F.DECAY", "length of the filter envelope", 0, 0, 0.01f, 4, 1.12f, 0, 0, 1, 0},
    {13, "NOISE", "noise into the filter", 0, 0, 0, 1, 0, 0.05f, 0, 2, 0},
    {14, "DRIVE", "saturation", 0, 0, 0, 1, 0, 0.05f, 0, 2, 0},
    {15, "CHORUS", "send to the chorus", 0, 0, 0, 1, 0, 0.05f, 0, 2, 0},
    {16, "PHASER", "send to the phaser", 0, 0, 0, 1, 0, 0.05f, 0, 2, 0},
    {17, "LEVEL", "volume of the sound", 0, 0, 0, 1.5f, 0, 0.05f, 0, 2, 0},
};
const uint8_t LAB_COLS_S[3][4] = {
    {0, 1, 4, 5}, {6, 13, 11, 255}, {14, 17, 15, 16},   /* (filter and envelope: their own pages) */
};
const char *const LAB_COLNAME_S[3] = {"OSC", "MORE", "OUT"};

/* ------------------------------------------------------------ punch-in effects */
static const float L_REP[] = {1, 2, 3, 4, 6, 8};
static const float L_ROLL[] = {1, 2, 3, 4, 6};
static const float L_REV[] = {1, 2, 4, 8, 16};
/* ECHO's amount is bipolar: from the middle up, these note values (in 16ths); from the middle down, free time */
static const float L_ECHO[] = {1, 4.0f / 3.0f, 1.5f, 2, 8.0f / 3.0f, 3, 4, 6};
static const char *const T_ECHO[] = {"1/16", "1/8T", "1/16.", "1/8", "1/4T", "1/8.", "1/4", "1/4."};
static const float L_SWEEP[] = {32, 16, 8, 4, 2};
static const char *const T_SWEEP[] = {"2 bar", "1 bar", "1/2", "1/4", "1/8"};
const fxdef_t FXDEF[NFX] = {
    /* name     label      kind lo   hi    list    n  txt      unit     bi sg d1  def  engine */
    {"REPEAT", "length",  0, 0, 0, L_REP, 6, 0, "/16", 0, 0, 0, 2, 0},
    {"ROLL", "ratchet",   0, 0, 0, L_ROLL, 5, 0, "x", 0, 0, 0, 1, 0},
    {"HALF", "tape",      1, -24, 0, 0, 0, 0, "st", 0, 0, 0, -12, 0},
    {"SKIP", "chance",    1, 10, 100, 0, 0, 0, "%", 0, 0, 0, 50, 0},
    {"REVERSE", "length", 0, 0, 0, L_REV, 5, 0, "/16", 0, 0, 0, 4, FXE_REV},
    {"TAPE", "brake",     1, 0.1f, 2.0f, 0, 0, 0, "s", 0, 0, 1, 0.6f, FXE_TAPE},
    {"ECHO", "time",      0, 0, 0, L_ECHO, ECHO_N, T_ECHO, "", 0, 0, 0, 3, FXE_ECHO},
    {"SPEW", "feedback",  1, 0, 125, 0, 0, 0, "%", 0, 0, 0, 90, FXE_SPEW},   /* 1.1: replaces GATE */
    {"FILTER", "cutoff",  1, -100, 100, 0, 0, 0, "", 1, 0, 0, -60, 0},
    {"SWEEP", "rate",     0, 0, 0, L_SWEEP, 5, T_SWEEP, "", 0, 0, 0, 8, FXE_SWEEP},
    {"CRUSH", "grit",     1, 0, 100, 0, 0, 0, "%", 0, 0, 0, 18, FXE_CRUSH},
    {"FUZZ", "gain",      1, 0, 100, 0, 0, 0, "%", 0, 0, 0, 50, FXE_FUZZ},
    {"RING", "pitch",     2, 30, 2000, 0, 0, 0, "hz", 0, 0, 0, 220, FXE_RING},
    {"FM", "amount",      1, 2, 100, 0, 0, 0, "%", 0, 0, 0, 25, 0},
    {"PITCH", "shift",    1, -24, 24, 0, 0, 0, "st", 0, 1, 0, 12, 0},
    {"MORPH", "depth",    1, 0, 100, 0, 0, 0, "%", 0, 0, 0, 100, 0},
};
