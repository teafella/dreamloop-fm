/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the LXR-02's voices behind pl_lxr.h, in float. Ported from Elixir (GPL-3.0; firmware/src/dsp.c,
 * voices.c, sound.c), itself a port of the LXR-02 firmware's Core/Src/Soundengine (Oscillator.c,
 * transientGenerator.c, SlopeEg2.c, Decay.c, snapEg.c, ResonantFilter.c, distortion.c, DrumVoice.c, Snare.c,
 * CymbalVoice.c, HiHat.c, modulationNode.c, MidiParser.c), Copyright (C) 2012-2026 Erica Synths, GPL-3.0,
 * which builds on Julian Schmidt's Sonic Potions LXR. Elixir's additions are not here.
 *
 * As there: envelopes and pitches step once a block of 64 samples, the rest runs per sample, and the 16-bit
 * code's saturations are clamps at +-1. A slot counts the samples left of its block, so lxr_render takes any n.
 * No 64-bit arithmetic (the chip's multiply fault: firmware/bsp/docs/CPU.md), no unsigned<->float conversions. */
#include <stdint.h>
#include "pl_lxr.h"
#include "pl_port.h"
#include "pl_math.h"
#include "lxr/lxr_wave.h"
#include "pl_sine.h"
#include "lxr/lxr_dest.h"
#if defined(__has_include) && !defined(LXR_NO_PRIVATE)   /* (the browser build: never the kits) */
#if __has_include("lxr_private/lxr_clicks.h")
#include "lxr_private/lxr_clicks.h"
#define LXR_HAS_CLICKS 1
#endif
#if __has_include("lxr_private/lxr_kits.h")
#include "lxr_private/lxr_kits.h"
#define LXR_HAS_KITS 1
#endif
#endif

#define BLK 64                           /* the LXR's block: the control rate */
#define CHUNK 32                         /* samples rendered at a time (the stack's buffers) */
#define MOD_DEC_MAX 120                  /* a modulated decay: never to the endless 127 */

/* ------------------------------------------------------------------ the settings --- */
static const char *const N_WAVE[] = {"SINE", "TRI", "SAW", "SQUARE", "NOISE", "PWM"};
static const char *const N_CLICK[] = {"SNAP", "OFFSET", "CLICK", "CLICK2", "TICK", "KICK", "RIM", "DRIP",
                                      "HAT", "CLAP", "KICK2", "SNARE", "TOM", "SNAP2"};
static const char *const N_FILT[] = {"LP", "HP", "BP", "UBP", "NOTCH", "PEAK", "LP2", "OFF"};
static const char *const N_FM[] = {"FM", "MIX"};
static const char *const N_ONOFF[] = {"OFF", "ON"};

enum { W_SINE, W_TRI, W_SAW, W_REC, W_NOISE, W_PWM };
enum { TR_SNAP, TR_OFFSET };             /* 2..13: the samples */
enum { F_LP, F_HP, F_BP, F_UBP, F_NOTCH, F_PEAK, F_LP2, F_OFF };
enum { EG_STOP, EG_A, EG_D, EG_REPEAT };

#define N(l, d) {l, 0, 127, d, 0, 0}
#define B(l, d) {l, 0, 127, d, 0, 1}
#define E(l, names, d) {l, 0, (uint8_t)(sizeof(names) / sizeof(names[0]) - 1), d, names, 0}
#define DE(t) E("DEST", LXRD_##t##_NAMES, 0)
/* what every type has; the defaults that differ are arguments */
#define COMMON(co, wv, atk, dec, slp, cw, cl, cp, cut, res, ft, fdr, drv, vol, t) \
    [LXR_P_COARSE] = N("COARSE", co), [LXR_P_FINE] = B("FINE", 64), [LXR_P_WAVE] = E("WAVE", N_WAVE, wv), \
    [LXR_P_PWM] = N("PWM", 64), [LXR_P_ATTACK] = N("ATTACK", atk), [LXR_P_SLOPE] = N("AMPSLP", slp), \
    [LXR_P_CWAVE] = E("WAVE", N_CLICK, cw), [LXR_P_CLEVEL] = N("LEVEL", cl), [LXR_P_CPITCH] = N("PITCH", cp), \
    [LXR_P_CUTOFF] = N("CUTOFF", cut), [LXR_P_RESO] = N("RESO", res), [LXR_P_FTYPE] = E("TYPE", N_FILT, ft), \
    [LXR_P_FDRIVE] = N("DRIVE", fdr), [LXR_P_DRIVE] = N("DRIVE", drv), [LXR_P_SRATE] = N("SRATE", 127), \
    [LXR_P_VOLUME] = N("VOLUME", vol), [LXR_P_PAN] = B("PAN", 63), [LXR_P_VAMOUNT] = N("AMOUNT", 0), \
    [LXR_P_VDEST] = DE(t), [LXR_P_VOLMOD] = E("VOLMOD", N_ONOFF, 1)
#define METAL(f1, g1, w2, f2, g2, w3) \
    [LXR_P_FM1] = N("FREQ 1", f1), [LXR_P_FM2] = N("GAIN 1", g1), [LXR_P_FM3] = E("WAVE 2", N_WAVE, w2), \
    [LXR_P_FM4] = N("FREQ 2", f2), [LXR_P_FM5] = N("GAIN 2", g2), [LXR_P_FM6] = E("WAVE 3", N_WAVE, w3)

static const lxr_param_t PARAMS[LXR_NTYPE][LXR_NPARAM] = {
    [LXR_DRUM] = {
        COMMON(31, W_SINE, 0, 40, 30, 5, 50, 25, 127, 0, F_LP, 20, 20, 120, DRUM),
        [LXR_P_DECAY] = N("DECAY", 40),
        [LXR_P_FM1] = N("FM AMT", 0), [LXR_P_FM2] = N("FM FRQ", 55), [LXR_P_FM3] = E("FM WAV", N_WAVE, W_SINE),
        [LXR_P_FM4] = E("FM MOD", N_FM, 0),
        [LXR_P_PDECAY] = N("DECAY", 28), [LXR_P_PAMOUNT] = N("AMOUNT", 52), [LXR_P_PSLOPE] = N("PCHSLP", 40),
    },
    [LXR_SNARE] = {
        COMMON(55, W_TRI, 0, 24, 30, TR_SNAP, 30, 40, 80, 10, F_HP, 30, 20, 115, SNARE),
        [LXR_P_DECAY] = N("DECAY", 24),
        [LXR_P_FM1] = N("NOISE", 105), [LXR_P_FM2] = N("MIX", 75),
        [LXR_P_PDECAY] = N("DECAY", 22), [LXR_P_PAMOUNT] = N("AMOUNT", 22), [LXR_P_PSLOPE] = N("PCHSLP", 50),
        [LXR_P_REPEAT] = N("REPEAT", 0),
    },
    [LXR_CYM] = {
        COMMON(72, W_REC, 0, 55, 25, TR_SNAP, 0, 25, 100, 20, F_HP, 30, 15, 100, CYM),
        [LXR_P_DECAY] = N("DECAY", 55), [LXR_P_REPEAT] = N("REPEAT", 0),
        METAL(91, 90, W_REC, 98, 70, W_NOISE),
    },
    [LXR_HAT] = {
        COMMON(80, W_REC, 0, 14, 30, TR_SNAP, 0, 25, 108, 20, F_HP, 30, 15, 100, HAT),
        [LXR_P_DECAY] = N("CLOSED", 14), [LXR_P_REPEAT] = N("OPEN", 45),
        METAL(97, 100, W_REC, 103, 80, W_NOISE),
    },
};
static const lxr_param_t NO_PARAM = {"-", 0, 0, 0, 0, 0};

static int type_ok(int t) { return t >= 0 && t < LXR_NTYPE ? t : LXR_DRUM; }
const char *lxr_type_name(int t)
{
    static const char *const T[LXR_NTYPE] = {"DRUM", "SNARE", "CYMBAL", "HIHAT"};
    return T[type_ok(t)];
}
const lxr_param_t *lxr_param(int t, int i)
{
    const lxr_param_t *p;
    if (i < 0 || i >= LXR_NPARAM) return &NO_PARAM;
    p = &PARAMS[type_ok(t)][i];
    return p->label ? p : &NO_PARAM;
}
void lxr_defaults(int t, uint8_t *v)
{
    int i;
    for (i = 0; i < LXR_NPARAM; i++) v[i] = lxr_param(t, i)->def;
}

#define NPAGE 9
#define NO 255
static const char *const PAGE_NAMES[NPAGE] = {"VOICE", "OSC", "FM", "SLOPE", "AMP", "CLICK", "FILTER",
                                              "SHAPE", "VELOCITY"};
#define P_VOICE {NO, NO, LXR_P_WAVE, LXR_P_COARSE}
#define P_CLICK {LXR_P_CWAVE, LXR_P_CLEVEL, LXR_P_CPITCH, NO}
#define P_CLICKR {LXR_P_CWAVE, LXR_P_CLEVEL, LXR_P_CPITCH, LXR_P_REPEAT}   /* (the snare's and cymbal's bursts) */
/* (no filter and no envelope here: those are the ENV pages') */
#define P_TAIL P_NONE, \
    {LXR_P_DRIVE, LXR_P_SRATE, LXR_P_VOLUME, LXR_P_PAN}, {LXR_P_VAMOUNT, LXR_P_VDEST, LXR_P_VOLMOD, NO}
#define P_NONE {NO, NO, NO, NO}
#define P_PITCH {LXR_P_SLOPE, LXR_P_PSLOPE, NO, NO}   /* the amp's and the pitch envelope's (its decay, amount: ENV 2) */
#define P_SLOPE {LXR_P_SLOPE, NO, NO, NO}
#define P_METAL {LXR_P_FINE, LXR_P_PWM, LXR_P_FM3, LXR_P_FM6}, {LXR_P_FM1, LXR_P_FM2, LXR_P_FM4, LXR_P_FM5}
static const uint8_t PAGES[LXR_NTYPE][NPAGE][4] = {
    {P_VOICE, {LXR_P_FINE, LXR_P_PWM, NO, NO}, {LXR_P_FM1, LXR_P_FM2, LXR_P_FM3, LXR_P_FM4}, P_PITCH, P_NONE,
     P_CLICK, P_TAIL},
    {P_VOICE, {LXR_P_FINE, LXR_P_PWM, LXR_P_FM1, LXR_P_FM2}, P_NONE, P_PITCH, P_NONE, P_CLICKR, P_TAIL},
    {P_VOICE, P_METAL, P_SLOPE, P_NONE, P_CLICKR, P_TAIL},
    {P_VOICE, P_METAL, P_SLOPE, P_NONE, P_CLICK, P_TAIL},   /* (the hat's two decays: the ADSR page's) */
};
static int page_used(int t, int pg)
{
    int k;
    for (k = 0; k < 4; k++)
        if (PAGES[t][pg][k] != NO) return 1;
    return 0;
}
static int page_at(int t, int page)
{
    int pg;
    for (pg = 0; pg < NPAGE; pg++)
        if (page_used(t, pg) && !page--) return pg;
    return -1;
}
int lxr_npages(int t)
{
    int pg, n = 0;
    for (pg = 0; pg < NPAGE; pg++) n += page_used(type_ok(t), pg);
    return n;
}
const char *lxr_page_name(int t, int page)
{
    int pg = page_at(type_ok(t), page);
    return pg < 0 ? "-" : PAGE_NAMES[pg];
}
int lxr_page_param(int t, int page, int knob)
{
    int pg = page_at(type_ok(t), page);
    return pg < 0 || knob < 0 || knob > 3 ? NO : PAGES[type_ok(t)][pg][knob];
}

/* ------------------------------------------------------------------ the voice --- */
typedef struct {
    uint32_t phase, inc;                 /* 2^32 a cycle */
    float note_inc;                      /* the played note with its fine tune, before the pitch modulation */
    float held;                          /* noise: the value until the phase wraps */
    uint8_t wave, tab, coarse, fine;
} osc_t;

/* a click is read forward as it plays, from the codes tools/gen_lxr.py pack_clicks makes: this much of it is decoded */
typedef struct {
    uint16_t nib, pos, run;              /* the next code (in nibbles), samples decoded, zero changes still to come */
    int8_t val, w;                       /* the last sample, the click it is of (-1: none yet) */
} ck_t;

typedef struct {
    uint8_t v[LXR_NPARAM];               /* the sound's settings: what a modulation starts from */
    uint8_t type, active, left;          /* left: samples of the control block to render */
    uint8_t base_note, mix_oscs, vol_mod, ftype, dirty, trw;
    uint8_t eg_state, rcnt, repeat, vdest, pan;
    osc_t osc, mod, mod2;
    uint32_t rng;
    uint32_t tr_ph, tr_inc;              /* the transient, 2^20 a sample of it */
    ck_t ck;                             /* where the click's codes have been read to */
    float tr_vol, snap;
    float peg, peg_dec, peg_k;
    float eg, atk, dec, dec_closed, dec_open, eg_k, eg_ik, idm;   /* idm: 1 / decay_mul */
    float s1, s2, a, b;                  /* the filter's states */
    float cutoff, q, fdrive;
    float cx, cs1, cs2, g0, gg0, g2, r2, lp2f, lp2q;
    float fm1, fm2, fmq, peg_amt, mix, vol, velo, vamt, pwm, pmod;
    float dk, dks, vol_s, gain, last_gain;
    float rate, dec_cnt, dec_hold;       /* the sample rate reducer */
} voice_t;

#ifdef PL_FM1
_Static_assert(sizeof(voice_t) * LXR_NSLOT <= 5376, "LXR RAM");
#endif
static voice_t vc[LXR_NSLOT] PL_POOL;
static uint32_t hits PL_POOL;

static float sat1(float x) { return x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x; }
static uint32_t xs32(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}
/* a float in 0 .. 2^32 to the phase's units, through int32 */
static uint32_t f2ph(float x)
{
    if (!(x > 0.0f)) return 0u;
    if (x >= 4294967040.0f) return 0xFFFFFFFFu;
    if (x >= 2147483648.0f) return (uint32_t)(int32_t)(x - 2147483648.0f) + 0x80000000u;
    return (uint32_t)(int32_t)x;
}

/* valueShaper.h: (1 + k) v / (1 + k |v|), k = 2 a / (1 - a), a as k */
static float shape_k(float v, float k)
{
    float den = 1.0f + k * pl_absf(v);
    return den <= 1e-6f ? v : (1.0f + k) * v / den;
}
/* SlopeEg2.c slopeEg2_calcTime: the envelope's step a block; k 198 (attack, the pitch EG), 1998 (decay) */
static float eg_step(int d, float k)
{
    float r = (1.0f - shape_k((float)d * (1.0f / 127.0f), k)) * 2.0f;
    return r > 1.0f ? 1.0f : r < 3e-8f ? 0.0f : r;
}
static float slope_k(float a) { return 2.0f * a / (1.0f - a); }

static void osc_recalc(const voice_t *s, osc_t *o)
{
    int n = pl_clampi((int)o->coarse + (int)s->base_note - 60, 0, 127);
    float fine = 1.0f + (float)((int)o->fine * 2 - 127) * (0.059463094f / 254.0f);
    /* 8.1757989 Hz x 2^(n / 12) x 2^32 / 44100 */
    o->note_inc = 796254.0f * pl_exp2f((float)n * (1.0f / 12.0f)) * fine;
}
/* osc_setFreq: the block's increment, and the overtone table (freqToTableIndex, from its 4th) */
static void osc_set_freq(osc_t *o, float pmod)
{
    uint32_t lim = 42852281u;            /* 440 Hz */
    int t = 0;
    o->inc = f2ph(o->note_inc * pmod);
    while (t < LXR_NLEVEL - 1 && o->inc >= lim) {
        t++;
        lim <<= 1;
    }
    o->tab = (uint8_t)t;
}

/* ------------------------------------------------------------------ applying a setting --- */
static float vel_mod(float base, float amt, float src) { return pl_clampf(base + amt * (2.0f * src - 1.0f), 0.0f, 1.0f); }

/* midiParser_ccHandler: setting i at itg (0..127 or its index) and q (0..1); mod: a modulator's value */
static void apply(voice_t *s, int i, int itg, float q, int mod)
{
    int t = s->type, metal = t == LXR_CYM || t == LXR_HAT;
    if (mod) {                           /* a list picks along the value */
        const lxr_param_t *p = &PARAMS[t][i];
        if (p->names && i != LXR_P_VDEST) {
            int n = i == LXR_P_FTYPE ? F_LP2 + 1 : i == LXR_P_CWAVE ? 12 : p->max + 1;
            if (i == LXR_P_FM4 || i == LXR_P_VOLMOD) itg = itg != 0;
            else itg = pl_mini((int)(q * (float)n), n - 1);
        }
        if (i == LXR_P_DECAY || (i == LXR_P_REPEAT && t == LXR_HAT))
            if (itg > MOD_DEC_MAX)
                itg = s->v[i] > MOD_DEC_MAX ? pl_mini(itg, s->v[i]) : MOD_DEC_MAX;
    }
    switch (i) {
    case LXR_P_COARSE: s->osc.coarse = (uint8_t)itg; osc_recalc(s, &s->osc); break;
    case LXR_P_FINE: s->osc.fine = (uint8_t)itg; osc_recalc(s, &s->osc); break;
    case LXR_P_WAVE: s->osc.wave = (uint8_t)itg; break;
    case LXR_P_PWM: s->pwm = q; break;
    case LXR_P_FM1:
        if (t == LXR_DRUM) s->fm1 = q;
        else if (t == LXR_SNARE) s->mod.note_inc = q * (22000.0f * 97391.55f);
        else { s->mod.coarse = (uint8_t)itg; osc_recalc(s, &s->mod); }
        break;
    case LXR_P_FM2:
        if (t == LXR_DRUM) { s->mod.coarse = (uint8_t)itg; osc_recalc(s, &s->mod); }
        else if (t == LXR_SNARE) s->mix = q;
        else s->fm1 = q;
        break;
    case LXR_P_FM3: if (t == LXR_DRUM || metal) s->mod.wave = (uint8_t)itg; break;
    case LXR_P_FM4:
        if (t == LXR_DRUM) s->mix_oscs = itg != 0;
        else if (metal) { s->mod2.coarse = (uint8_t)itg; osc_recalc(s, &s->mod2); }
        break;
    case LXR_P_FM5: if (metal) s->fm2 = q; break;
    case LXR_P_FM6: if (metal) s->mod2.wave = (uint8_t)itg; break;
    case LXR_P_PDECAY: s->peg_dec = eg_step(itg, 198.0f); break;
    case LXR_P_PAMOUNT: { float d = (float)itg * (1.0f / 127.0f); s->peg_amt = d * d * 32.0f; break; }
    case LXR_P_PSLOPE: s->peg_k = slope_k(pl_minf(0.9995f, ((float)itg * (1.0f / 127.0f) - 0.5f) * 2.0f)); break;
    case LXR_P_ATTACK:                   /* 127 never rises on the LXR: here as slow as 126, so the voice ends */
        s->atk = eg_step(pl_mini(itg, 126), 198.0f);
        break;
    case LXR_P_DECAY:
        if (t == LXR_HAT) s->dec_closed = eg_step(itg, 1998.0f);
        else s->dec = eg_step(itg, 1998.0f);
        break;
    case LXR_P_SLOPE: {
        float a = ((float)itg * (1.0f / 127.0f) - 0.5f) * 1.999f;
        s->eg_k = slope_k(a);
        s->eg_ik = slope_k(-a);
        break;
    }
    case LXR_P_REPEAT:
        if (t == LXR_HAT) s->dec_open = eg_step(itg, 1998.0f);
        else s->repeat = (uint8_t)itg;
        break;
    case LXR_P_CWAVE: s->trw = (uint8_t)itg; break;
    case LXR_P_CLEVEL: s->tr_vol = q; break;
    case LXR_P_CPITCH: s->tr_inc = (uint32_t)(int32_t)(262144.0f + (float)itg * (10485760.0f / 339.0f)); break;
    case LXR_P_CUTOFF: s->cutoff = q; s->dirty = 1; break;
    case LXR_P_RESO: s->q = 1.0f - q < 0.1f ? 0.02f : 1.0f - q; s->dirty = 1; break;
    case LXR_P_FTYPE: s->ftype = (uint8_t)itg; s->dirty = 1; break;
    case LXR_P_FDRIVE: s->fdrive = 0.4f + q * q * 6.0f; break;
    case LXR_P_DRIVE: {                  /* distortion.c: k = 2 s / (1 - s), s = the drive - 1/128 */
        float sh = q - 1.0f / 128.0f;
        s->dk = 2.0f * sh / pl_maxf(1.0f - sh, 1.0f / 1024.0f);
        break;
    }
    case LXR_P_SRATE: s->rate = shape_k(q, -0.82349f); break;   /* valueShaperF2F(v, -0.7) */
    case LXR_P_VOLUME: s->vol = q; break;
    case LXR_P_PAN: s->pan = (uint8_t)itg; break;
    case LXR_P_VAMOUNT: s->vamt = q; break;
    case LXR_P_VOLMOD: s->vol_mod = itg != 0; break;
    default: break;                      /* VDEST: the destination, set at the hit */
    }
}
static void apply_base(voice_t *s, int i) { apply(s, i, s->v[i], (float)s->v[i] * (1.0f / 127.0f), 0); }
static void apply_to(voice_t *s, int i, float nv) { apply(s, i, (int)(nv * 127.0f + 0.001f), nv, 1); }

static const uint8_t *const DESTS[LXR_NTYPE] = {LXRD_DRUM, LXRD_SNARE, LXRD_CYM, LXRD_HAT};

/* ------------------------------------------------------------------ the control block --- */
static float eg_calc(voice_t *s)         /* slopeEg2_calc */
{
    float v = s->eg, dec;
    switch (s->eg_state) {
    case EG_REPEAT:
        if (v > 0.0f) {
            v -= s->atk;
        } else {
            if (--s->rcnt == 0) s->eg_state = EG_D;
            v = 1.0f;
        }
        s->eg = v;
        return shape_k(v, s->eg_k);
    case EG_A:
        v += s->atk;
        if (v >= 1.0f) {
            v = 1.0f;
            s->eg_state = EG_D;
        }
        s->eg = v;
        return shape_k(v, s->eg_ik);
    case EG_D:
        if (v > 0.0f) {
            dec = pl_minf(s->dec * s->idm, 1.0f);
            v -= dec;
            if (v < 1e-6f && v > -1e-6f) v = 0.0f;
            s->eg = v;
            return shape_k(v, s->eg_k);
        }
        s->eg = 0.0f;
        s->eg_state = EG_STOP;
        return 0.0f;
    default:
        return 0.0f;
    }
}

static void svf_coef(voice_t *s)         /* SVF_recalcFreq and the block's terms of SVF_calcBlockZDF */
{
    float f = shape_k(s->cutoff, -0.94732f) * 0.45f;          /* valueShaperF2F(v, -0.9) */
    float x = f * PL_PI, g = (-15.0f * x + x * x * x) / (3.0f * (-5.0f + 2.0f * x * x));
    float R = f >= 0.4499f ? 1.0f : s->q;
    float g0 = 1.0f / (1.0f + 2.0f * R * g), f1 = g * g * g0, d = 1.0f / (1.0f + f1);
    float fl = pl_minf(f * 2.21f, 0.9918f), oq = 1.0f - s->q;
    s->cx = f1 * d;
    s->cs2 = d;
    s->gg0 = g * g0;
    s->cs1 = s->gg0 * d;
    s->g0 = g0;
    s->g2 = 2.0f * g;
    s->r2 = 2.0f * R;
    s->lp2f = fl;
    s->lp2q = oq * 1.4f + oq / (1.0f - fl);
    s->dirty = 0;
}

/* once a block: the envelopes and the pitches (calcDrumVoiceAsync, Snare_calcAsync ..) */
static void control(voice_t *s)
{
    float snap = 0.0f;
    int t = s->type;
    if (s->trw == TR_SNAP && s->snap > 0.0f) {                    /* snapEg.c */
        snap = s->snap * s->snap * 24.0f * s->tr_vol;
        s->snap -= 0.2f / 1048576.0f * (float)(int32_t)s->tr_inc;
    }
    if (t == LXR_DRUM || t == LXR_SNARE) {
        float pe;
        s->peg = s->peg > 0.0f ? s->peg - s->peg_dec : 0.0f;
        pe = shape_k(s->peg, s->peg_k);
        s->pmod = 1.0f + pe * s->peg_amt + snap;
        if (t == LXR_DRUM) {
            s->fmq = s->fm1 * pe;
            if (s->atk >= 1.0f && (s->eg_state == EG_A || s->eg_state == EG_REPEAT)) {
                s->gain = eg_calc(s);                             /* attack 0: no ramp */
                s->last_gain = s->gain;
            } else {
                s->last_gain = s->gain;
                s->gain = eg_calc(s);
            }
        } else {
            s->gain = eg_calc(s);
        }
        osc_set_freq(&s->osc, s->pmod);
        osc_set_freq(&s->mod, 1.0f);
    } else {
        s->gain = eg_calc(s);
        if (s->trw == TR_SNAP) s->pmod = 1.0f + snap;
        osc_set_freq(&s->osc, s->pmod);
        osc_set_freq(&s->mod, 1.0f);
        osc_set_freq(&s->mod2, 1.0f);
    }
    if (s->dirty) svf_coef(s);
}
static int finished(const voice_t *s)
{
    return s->eg_state == EG_STOP && s->gain == 0.0f && (s->type != LXR_DRUM || s->last_gain == 0.0f);
}

/* ------------------------------------------------------------------ audio --- */
/* The three table reads interpolate in integers (a 15 bit fraction: the tables are 16 bit, so a step between two
 * points is under 2^16 and the product fits 32 bits) and make one float of the result */
static inline float wt_at(const int16_t *t, uint32_t ph)
{
    const uint32_t i = ph >> 23;
    const int32_t a = t[i], b = t[(i + 1u) & (LXR_WLEN - 1)];
    return (float)(a + (((b - a) * (int32_t)((ph >> 8) & 0x7FFFu)) >> 15)) * (1.0f / 32768.0f);
}
/* wt_at on a saw level, which holds entries 0..256: entry i past the middle is -entry (512 - i) */
static inline float saw_at(const int16_t *t, uint32_t ph)
{
    const uint32_t i = ph >> 23, j = (i + 1u) & (LXR_WLEN - 1);
    const int32_t a = i <= LXR_WLEN / 2 ? t[i] : -t[LXR_WLEN - i], b = j <= LXR_WLEN / 2 ? t[j] : -t[LXR_WLEN - j];
    return (float)(a + (((b - a) * (int32_t)((ph >> 8) & 0x7FFFu)) >> 15)) * (1.0f / 32768.0f);
}
/* wt_at on the LXR's sine, -cos in 512 steps: every other point of PL_SINE, three quarters on */
static inline float sine_at(uint32_t ph)
{
    const uint32_t j = (ph >> 23) * 2u + 768u;
    const int32_t a = PL_SINE[j & 1023u], b = PL_SINE[(j + 2u) & 1023u];
    return (float)(a + (((b - a) * (int32_t)((ph >> 8) & 0x7FFFu)) >> 15)) * (1.0f / 32768.0f);
}
/* the phase moved by the modulator's sample: a sine by m cycles, the tables by 4 m; a negative one not at all
 * (the LXR's float -> unsigned) */
static inline uint32_t fm_ph(uint32_t ph, float m, int sh)
{
    return m > 0.0f ? ph + ((uint32_t)(int32_t)(m * 1073741824.0f) << sh) : ph;
}
/* n samples of an oscillator x gain; fm: the modulator (0 none) x fmq */
static void osc_block(voice_t *s, osc_t *o, float *buf, int n, float gain, const float *fm, float fmq)
{
    uint32_t ph = o->phase, inc = o->inc;
    int i, sh = o->wave == W_SINE ? 2 : 4;
    const int16_t *t;
    switch (o->wave) {
    case W_SINE:
        if (fm) {
            for (i = 0; i < n; i++, ph += inc) buf[i] = sine_at(fm_ph(ph, fm[i] * fmq, sh)) * gain;
        } else {
            for (i = 0; i < n; i++, ph += inc) buf[i] = sine_at(ph) * gain;
        }
        break;
    case W_TRI:
    case W_REC:
        t = (o->wave == W_TRI ? LXRW_TRI : LXRW_REC) + o->tab * LXR_WLEN;
        if (fm) {
            for (i = 0; i < n; i++, ph += inc) buf[i] = wt_at(t, fm_ph(ph, fm[i] * fmq, sh)) * gain;
        } else {
            for (i = 0; i < n; i++, ph += inc) buf[i] = wt_at(t, ph) * gain;
        }
        break;
    case W_SAW:
        t = LXRW_SAW + o->tab * LXR_SAWLEN;
        if (fm) {
            for (i = 0; i < n; i++, ph += inc) buf[i] = saw_at(t, fm_ph(ph, fm[i] * fmq, sh)) * gain;
        } else {
            for (i = 0; i < n; i++, ph += inc) buf[i] = saw_at(t, ph) * gain;
        }
        break;
    case W_PWM: {                        /* calcPwmBlock: saw - saw shifted */
        uint32_t pw = f2ph(s->pwm * 2147483520.0f);
        t = LXRW_SAW + o->tab * LXR_SAWLEN;
        for (i = 0; i < n; i++, ph += inc) {
            uint32_t a = fm ? fm_ph(ph, fm[i] * fmq, sh) : ph, b = a + pw;
            if (b < a) b = 0xFFFFFFFFu;  /* (the LXR adds in float: past 2^32 saturates) */
            buf[i] = sat1(saw_at(t, a) - saw_at(t, b)) * gain;
        }
        break;
    }
    default: {                           /* noise: a new value each time the phase wraps */
        float x = o->held;
        for (i = 0; i < n; i++) {
            uint32_t last = ph;
            ph += inc;
            if (last > ph) x = (float)(int16_t)xs32(&s->rng) * (1.0f / 32768.0f);
            buf[i] = x * gain;
        }
        o->held = x;
        break;
    }
    }
    o->phase = ph;
}

#ifdef LXR_HAS_CLICKS
static inline unsigned ck_nib(uint16_t i) { return (LXRC_S[i >> 1] >> (i & 1u ? 0 : 4)) & 15u; }
/* one more sample of the click: each code is the change from the one before */
static void ck_adv(ck_t *c)
{
    int d = 0;
    if (c->run) {
        c->run--;
    } else {
        const unsigned n = ck_nib(c->nib++);
        if (n < 13) {
            d = (int)n - 6;
        } else if (n == 13) {
            c->run = (uint16_t)(ck_nib(c->nib++) + 1);
        } else {
            unsigned b = ck_nib(c->nib++) << 4;
            b |= ck_nib(c->nib++);
            if (n == 14) c->run = (uint16_t)(b + 17);
            else d = (int8_t)b;
        }
    }
    c->val = (int8_t)(c->val + d);
    c->pos++;
}
#endif
/* transient_calcBlock: add the sampled click to buf */
static void click_add(voice_t *s, float *buf, int n)
{
#ifdef LXR_HAS_CLICKS
    int w = s->trw - 2, i, end;
    float g = s->tr_vol * (1.0f / 128.0f);
    if (s->trw <= TR_OFFSET || w >= 12) return;
    end = LXRC_OFS[w + 1] - LXRC_OFS[w];
    if (s->ck.w != w) {                  /* (a click's start, or its wave changed: read from its beginning) */
        s->ck.w = (int8_t)w;
        s->ck.nib = LXRC_NIB[w];
        s->ck.pos = s->ck.run = 0;
        s->ck.val = 0;
    }
    for (i = 0; i < n; i++) {
        int k = (int)(s->tr_ph >> 20);
        if (k >= end) break;             /* (the LXR's tail past it is silence) */
        while (s->ck.pos <= k) ck_adv(&s->ck);
        buf[i] = sat1(buf[i] + (float)s->ck.val * g);
        s->tr_ph += s->tr_inc;
    }
#else
    (void)s; (void)buf; (void)n;
#endif
}

static inline float softclip(float x)    /* softClipTwo(x) = x tanhXdX(x / 2) */
{
    float a = 0.25f * x * x;
    return x * ((a + 105.0f) * a + 945.0f) / ((15.0f * a + 420.0f) * a + 945.0f);
}
static inline float fast_tanh(float x)
{
    if (x > 1.95f) return 1.0f;
    if (x < -1.95f) return -1.0f;
    return 4.15f * x / (4.29f + x * x);
}
static void svf_block(voice_t *s, float *buf, int n)     /* SVF_calcBlockZDF */
{
    float s1 = s->s1, s2 = s->s2, drive = s->fdrive;
    const float cx = s->cx, cs1 = s->cs1, cs2 = s->cs2, g0 = s->g0, gg0 = s->gg0, g2 = s->g2, r2 = s->r2;
    int i, type = s->ftype;
    if (type >= F_OFF) return;
    if (type == F_LP2) {
        float a = s->a, b = s->b;
        const float f = s->lp2f, q = s->lp2q;
        for (i = 0; i < n; i++) {
            float x = softclip(buf[i] * drive);
            a = sat1(a + f * ((x - a) + q * (a - b)));
            b = sat1(b + f * (a - b));
            buf[i] = b;
        }
        s->a = a;
        s->b = b;
        return;
    }
    for (i = 0; i < n; i++) {
        float x = softclip(buf[i] * drive);
        float y1 = cx * x + cs2 * s2 + cs1 * s1;
        float xx = x - y1, sc = softclip(s1);
        float y0 = g0 * sc + gg0 * xx;
        float ugb = r2 * y0, o;
        s1 = pl_clampf(sc + g2 * (xx - ugb), -128.0f, 128.0f);
        s2 = pl_clampf(s2 + g2 * y0, -128.0f, 128.0f);
        switch (type) {
        case F_LP: o = fast_tanh(y1); break;
        case F_HP: o = sat1(x - ugb - y1); break;
        case F_BP: o = sat1(y0); break;
        case F_UBP: o = sat1(ugb); break;
        case F_NOTCH: o = sat1(x - ugb); break;
        default: o = sat1(y1 - (x - ugb - y1)); break;
        }
        buf[i] = o;
    }
    /* (a silent input leaves the states shrinking: no denormals) */
    s->s1 = pl_absf(s1) < 1e-15f ? 0.0f : s1;
    s->s2 = pl_absf(s2) < 1e-15f ? 0.0f : s2;
}

static inline float dist(float x, float k)
{
    float den = 1.0f + k * pl_absf(x);
    return den <= 1e-6f ? x : sat1((1.0f + k) * x / den);
}

static void drum_block(voice_t *s, float *buf, int n, int pos)
{
    float mb[CHUNK], g, step, vel = s->vol_mod ? s->velo : 1.0f;
    int i;
    if (s->fm1 > 0.0f) {
        osc_block(s, &s->mod, mb, n, s->fm1, 0, 0.0f);
    } else {                             /* the modulator is silent: its phase runs on */
        s->mod.phase += s->mod.inc * (uint32_t)n;
        for (i = 0; i < n; i++) mb[i] = 0.0f;
    }
    if (s->mix_oscs) {
        osc_block(s, &s->osc, buf, n, 1.0f - s->fm1, 0, 0.0f);
        for (i = 0; i < n; i++) buf[i] = sat1(buf[i] + mb[i]);
    } else {
        osc_block(s, &s->osc, buf, n, 1.0f, mb, s->fmq);
    }
    click_add(s, buf, n);
    svf_block(s, buf, n);
    step = (s->gain - s->last_gain) * (1.0f / (float)(BLK - 1));
    for (i = 0; i < n; i++) {
        g = s->last_gain + step * (float)(pos + i);      /* (not summed: the same at any n) */
        s->dks += (s->dk - s->dks) * 0.01f;
        s->vol_s += (s->vol - s->vol_s) * 0.01f;
        buf[i] = dist(buf[i] * g * vel, s->dks) * s->vol_s;
    }
}
static void out_gain(voice_t *s, float *buf, int n)      /* volume x EG (x velocity), the shaper */
{
    float c = s->vol * s->gain * (s->vol_mod ? s->velo : 1.0f);
    int i;
    for (i = 0; i < n; i++) buf[i] = dist(sat1(buf[i] * c), s->dk);
}
static void snare_block(voice_t *s, float *buf, int n)
{
    float ob[CHUNK];
    int i;
    osc_block(s, &s->mod, buf, n, 0.9f, 0, 0.0f);              /* the noise */
    svf_block(s, buf, n);
    osc_block(s, &s->osc, ob, n, 1.0f - s->mix, 0, 0.0f);
    for (i = 0; i < n; i++) ob[i] += buf[i] * s->mix;
    /* noise, tone and click are summed unclipped (Snare_calcSyncBlock): the clip is after the gain */
    for (i = 0; i < n; i++) buf[i] = 0.0f;
    click_add(s, buf, n);
    for (i = 0; i < n; i++) buf[i] += ob[i];
    out_gain(s, buf, n);
}
static void metal_block(voice_t *s, float *buf, int n)   /* Cymbal / HiHat_calcSyncBlock */
{
    float m1[CHUNK], m2[CHUNK];
    int i;
    osc_block(s, &s->mod, m1, n, s->fm1, 0, 0.0f);
    osc_block(s, &s->mod2, m2, n, s->fm2, 0, 0.0f);
    for (i = 0; i < n; i++) m1[i] = sat1(m1[i] + m2[i]);
    osc_block(s, &s->osc, buf, n, s->type == LXR_CYM ? 1.0f : 0.5f, m1, 1.0f);
    svf_block(s, buf, n);
    click_add(s, buf, n);
    out_gain(s, buf, n);
}
static void decimate(voice_t *s, float *buf, int n)      /* mixer_decimateBlock */
{
    float cnt = s->dec_cnt, hold = s->dec_hold, rate = s->rate;
    int i;
    if (rate >= 1.0f && cnt == 0.0f) {
        s->dec_hold = buf[n - 1];
        return;
    }
    for (i = 0; i < n; i++) {
        cnt += rate;
        if (cnt >= 1.0f) {
            cnt -= 1.0f;
            hold = buf[i];
        }
        buf[i] = hold;
    }
    s->dec_cnt = cnt;
    s->dec_hold = hold;
}

void lxr_mod_live(int slot, int i, float add)   /* a setting while the note sounds: add -1..1 of the range */
{
    voice_t *s = &vc[slot];
    apply_to(s, i, pl_clampf((float)s->v[i] * (1.0f / 127.0f) + add, 0.0f, 1.0f));
}

float lxr_reso(int slot) { return 1.0f - vc[slot].q; }
void lxr_set_reso(int slot, float r)
{
    vc[slot].q = pl_clampf(1.0f - r, 0.02f, 1.0f);
    vc[slot].dirty = 1;
}

void lxr_set_cutoff(int slot, float f)
{
    voice_t *s = &vc[slot];
    const float k = -0.94732f, y = pl_clampf(f / 0.45f, 0.0f, 1.0f);   /* svf_coef's shaper, backwards */
    s->cutoff = y / (1.0f + k - k * y);
    s->dirty = 1;
}

int lxr_render(int slot, float *out, int n)
{
    voice_t *s = &vc[slot];
    while (n > 0) {
        int c, i;
        if (s->active && !s->left) {
            control(s);
            s->left = BLK;
            if (finished(s)) s->active = 0;
        }
        if (!s->active) {
            for (i = 0; i < n; i++) out[i] = 0.0f;
            return 0;
        }
        c = pl_mini(pl_mini(n, CHUNK), s->left);
        if (s->type == LXR_DRUM) drum_block(s, out, c, BLK - s->left);
        else if (s->type == LXR_SNARE) snare_block(s, out, c);
        else metal_block(s, out, c);
        decimate(s, out, c);
        s->left = (uint8_t)(s->left - c);
        out += c;
        n -= c;
    }
    return s->active;
}

/* ------------------------------------------------------------------ the hit --- */
/* osc_reset_phase: offset 0..1 moves the start from the waveform's beginning (0) to the zero crossing (1) */
static void osc_reset_phase(osc_t *o, float offset, int drum)
{
    if (o->wave == W_SINE)
        o->phase = (drum ? 1024u : 0u) + f2ph((1072693248.0f - (drum ? 1024.0f : 0.0f)) * offset);
    else if (o->wave <= W_REC)
        o->phase = f2ph(1069547520.0f * offset);                    /* (0xFF << 22) */
    else
        o->phase = 0;
}

void lxr_trigger(int slot, int type, const uint8_t *v, int semitones, int vel, float decay_mul, int hat_open)
{
    voice_t *s = &vc[slot];
    int i, was, newtype;
    float off, src;
    type = type_ok(type);
    newtype = s->type != type || !s->rng;
    was = s->active && !newtype;
    if (!was) {                          /* silent until now: from rest, but the noise runs on */
        uint32_t rng = s->rng;
        pl_memset(s, 0, sizeof *s);
        s->rng = rng ? rng : 0x9E3779B9u + 0x01000193u * (uint32_t)(slot + 1) + hits * 2654435761u;
        if (!s->rng) s->rng = 1u;
        s->pmod = 1.0f;
    }
    hits++;
    s->type = (uint8_t)type;
    s->active = 1;
    s->left = 0;
    s->base_note = (uint8_t)pl_clampi(60 + semitones, 0, 127);
    s->idm = 1.0f / pl_clampf(decay_mul, 0.02f, 50.0f);
    s->mod.fine = s->mod2.fine = 64;
    s->mod.coarse = s->mod2.coarse = 70;
    s->mod.wave = type == LXR_SNARE ? W_NOISE : W_SINE;
    s->mod2.wave = W_NOISE;
    for (i = 0; i < LXR_NPARAM; i++) {
        const lxr_param_t *p = &PARAMS[type][i];
        s->v[i] = p->label ? (uint8_t)pl_clampi(v[i], p->min, p->max) : 0;
    }
    for (i = 0; i < LXR_NPARAM; i++)
        if (PARAMS[type][i].label) apply_base(s, i);
    osc_recalc(s, &s->osc);
    if (type != LXR_SNARE) osc_recalc(s, &s->mod);
    if (type == LXR_CYM || type == LXR_HAT) osc_recalc(s, &s->mod2);
    s->vdest = DESTS[type][s->v[LXR_P_VDEST]];

    /* velocity's modulation, then the trigger as the settings stand */
    src = (float)pl_clampi(vel, 1, 127) * (1.0f / 127.0f);
    s->velo = src;
    if (s->vdest != NO && s->vamt > 0.0f)
        apply_to(s, s->vdest, vel_mod((float)s->v[s->vdest] * (1.0f / 127.0f), s->vamt, src));
    off = s->trw == TR_OFFSET ? 1.0f - s->tr_vol : 1.0f;
    osc_reset_phase(&s->osc, off, type == LXR_DRUM);
    if (type == LXR_DRUM) {
        osc_reset_phase(&s->mod, 1.0f, 1);
        s->s1 = s->s2 = s->a = s->b = 0.0f;
        s->peg = 1.0f;
    } else if (type == LXR_SNARE) {
        s->peg = 1.0f;
    } else {
        s->mod.phase = s->mod2.phase = 0;
        if (type == LXR_HAT) s->dec = hat_open ? s->dec_open : s->dec_closed;
    }
    if (!s->repeat) {
        s->eg_state = EG_A;
    } else {
        s->eg_state = EG_REPEAT;
        s->eg = 1.0f;
    }
    s->rcnt = s->repeat;
    s->tr_ph = 0;
    s->ck.w = -1;
    s->snap = 1.0f;
    if (!was) {                          /* the smoothers start where they are headed */
        s->dks = s->dk;
        s->vol_s = s->vol;
    }
}

void lxr_hand_over(int from, int to)
{
    if (from == to) return;
    pl_memcpy(&vc[to], &vc[from], sizeof vc[to]);
    vc[from].active = 0;
    vc[from].rng = (vc[from].rng * 2654435761u) | 1u;   /* (the next hit's noise is not the tail's) */
}
void lxr_reset(void)
{
    pl_memset(vc, 0, sizeof vc);
    hits = 0;
}
int lxr_slot_pan(int slot) { return vc[slot].pan; }

/* ------------------------------------------------------------------ kits --- */
static int voice_type(int voice) { return voice < 3 ? LXR_DRUM : voice == 3 ? LXR_SNARE : voice == 4 ? LXR_CYM : LXR_HAT; }
#ifdef LXR_HAS_KITS
int lxr_kit_count(void) { return LXRK_N; }
const char *lxr_kit_name(int k) { return k >= 0 && k < LXRK_N ? LXRK_NAME[k] : "-"; }
#else
int lxr_kit_count(void) { return 0; }
const char *lxr_kit_name(int k) { (void)k; return "-"; }
#endif
void lxr_kit_voice(int k, int voice, int *type, uint8_t *v)
{
    voice = pl_clampi(voice, 0, 5);
    *type = voice_type(voice);
    lxr_defaults(*type, v);
#ifdef LXR_HAS_KITS
    if (k >= 0 && k < LXRK_N) {
        const uint8_t *row = LXRK_ROW + k * LXRK_BYTES;
        int first = voice * LXR_NPARAM, i, bit = 0;
        for (i = 0; i < first; i++) bit += LXRK_W[i];
        for (i = 0; i < LXR_NPARAM; i++) {
            int w = LXRK_W[first + i], j, x = 0;
            for (j = 0; j < w; j++, bit++) x |= ((row[bit >> 3] >> (bit & 7)) & 1) << j;
            v[i] = (uint8_t)(LXRK_LO[first + i] + x);
        }
    }
#else
    (void)k;
#endif
}

/* ------------------------------------------------------------------ the kits' drums as presets --- */
#ifdef LXR_HAS_KITS
static const char GROUP_TAG[LXR_NGROUP][3] = {"bd", "sn", "ch", "oh", "cy", "d2", "d3"};
static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

int lxr_preset_count(void) { return LXRK_NPRESET; }
int lxr_preset_first(int group) { return LXRK_FIRST[pl_clampi(group, 0, LXR_NGROUP - 1)]; }
void lxr_preset(int i, int *kind, uint8_t *v)
{
    static const uint8_t VOICE[LXR_NGROUP] = {0, 3, 5, 5, 4, 1, 2};
    static const uint8_t KIND[LXR_NGROUP] = {LXR_DRUM, LXR_SNARE, LXR_HAT, LXR_OPENHAT, LXR_CYM, LXR_DRUM, LXR_DRUM};
    const int e = LXRK_PRESET[pl_clampi(i, 0, LXRK_NPRESET - 1)], g = e & 7;
    int type;
    lxr_kit_voice(e >> 3, VOICE[g], &type, v);
    *kind = KIND[g];
}
void lxr_preset_name(int i, char *buf, int cap)
{
    const int e = LXRK_PRESET[pl_clampi(i, 0, LXRK_NPRESET - 1)];
    const char *k = LXRK_NAME[e >> 3], *g = GROUP_TAG[e & 7];
    int n = 0;
    while (k[n] && n < 8 && n < cap - 4) { buf[n] = low(k[n]); n++; }
    if (cap >= 4) { buf[n++] = ' '; buf[n++] = g[0]; buf[n++] = g[1]; }
    if (cap > 0) buf[n < cap ? n : cap - 1] = 0;
}
int lxr_preset_find(const char *name)
{
    int len = 0, g, i;
    while (name[len] && name[len] != '*') len++;
    if (len < 4 || name[len - 3] != ' ') return -1;
    for (g = 0; g < LXR_NGROUP; g++)
        if (name[len - 2] == GROUP_TAG[g][0] && name[len - 1] == GROUP_TAG[g][1]) break;
    if (g == LXR_NGROUP) return -1;
    for (i = LXRK_FIRST[g]; i < LXRK_FIRST[g + 1]; i++) {
        const char *k = LXRK_NAME[LXRK_PRESET[i] >> 3];
        int n = 0;
        while (n < len - 3 && k[n] && low(k[n]) == name[n]) n++;
        if (n == len - 3 && (n == 8 || !k[n])) return i;
    }
    return -1;
}
#else
int lxr_preset_count(void) { return 0; }
int lxr_preset_first(int group) { (void)group; return 0; }
void lxr_preset(int i, int *kind, uint8_t *v) { (void)i; *kind = LXR_DRUM; lxr_defaults(LXR_DRUM, v); }
void lxr_preset_name(int i, char *buf, int cap) { (void)i; if (cap > 0) buf[0] = 0; }
int lxr_preset_find(const char *name) { (void)name; return -1; }
#endif
