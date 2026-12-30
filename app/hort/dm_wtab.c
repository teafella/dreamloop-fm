/* SPDX-License-Identifier: GPL-3.0-only
 * WAVE: a mono wavetable voice. The 62 designed waves (2..63) are InfeKt-FM1's (github.com/j0kerpack/InfeKt-FM1,
 * sy_waves.c, Copyright (C) 2026 J0KERPACK, GPL-3.0-only): octave-band energies and character flags per wave, the
 * harmonics 1..64 built from them (here by wt_harm, one builder for all waves: 0 a sine, 1 a saw, 64 a square).
 *
 * A table depends on its wave and its level only: level 0 holds the first 64 harmonics in 512 points, level 1 the
 * first 16 in 128, level 2 the first 4 in 32; a note reads the level its pitch allows (harmonics under 0.45 fs), with
 * a 4-point Hermite read. The tables live in a small shared cache (WT_NB blocks of 1 KB): a voice holds two, its wave
 * and the one MORPH crossfades to (saw <-> square, else the next wave), so MORPH can be moved while the note sounds.
 * Several voices on one wave share its table. Only the sequencer's thread writes the cache (hort_trigger claims a
 * block, hort_work builds, a few harmonics a block); the voices, which two cores render, only read: a voice is silent
 * until its table is built (a few ms, once a wave). The engine is for the three tonal tracks (B S M), never the drums:
 * three voices hold at most six blocks. Plus a sub octave and a ring modulator against a sine at RTUNE semitones;
 * cutoff, resonance and the envelope come from the sound's own filter and ADSR. No tails (like Plaits). */
#define WT_NW 65                                        /* waves 0..64 */
#define WT_NB 6                                         /* cache blocks: 3 voices x (wave, MORPH partner) */
#define WT_BLK 512                                      /* int16 a block: level 0 */
#define WT_RMS 8000.0f                                  /* every wave's RMS (the designed ones are within 1.3 dB) */
#define WT_BUDGET 16384                                 /* table points added a block (about a tenth of a ms) */
static const uint8_t WT_LBITS[3] = {9, 8, 6};           /* a level's points: 2^bits */
static const uint8_t WT_LTOP[3] = {64, 16, 4};          /* and its harmonics */
static const int8_t WT_BANDS[62 * 6] = {
    0,-9,-18,-18,-24,-15,-3,-6,-9,-9,-15,-27,
    -3,-6,-12,-15,-18,-24,-6,-9,-3,-12,-15,-21,
    -9,-3,-6,-9,-18,-18,-6,-3,-12,-12,-9,-30,
    0,-9,-27,-18,-27,-30,-3,-3,-15,-12,-18,-51,
    -3,-3,-15,-18,-24,-27,-3,-3,-18,-15,-27,-27,
    -6,-15,-3,-15,-9,-12,-3,-45,-3,-18,-36,-27,
    -51,-33,0,-9,-9,-24,-30,-6,-3,-6,-18,-30,
    -6,-15,-6,-9,-9,-12,-21,-3,-9,-9,-9,-18,
    -3,-6,-15,-6,-15,-42,-21,-9,-3,-9,-9,-18,
    -9,-6,-3,-12,-12,-15,-6,-6,-3,-9,-12,-24,
    -9,-3,-6,-12,-15,-24,-24,-15,-6,-6,-6,-6,
    -3,-6,-15,-15,-15,-12,-3,-6,-9,-18,-15,-27,
    -18,-6,-3,-9,-9,-9,-21,-9,-3,-9,-9,-12,
    -12,-6,-6,-6,-9,-18,-6,-3,-9,-9,-33,-66,
    -3,-12,-12,-6,-21,-39,0,-9,-12,-15,-36,-39,
    -3,-15,-6,-12,-21,-36,0,-9,-15,-12,-21,-36,
    0,-27,-12,-15,-18,-54,-9,-3,-15,-12,-15,-15,
    0,-12,-12,-21,-21,-27,-6,-6,-6,-6,-18,-36,
    -3,-6,-18,-18,-18,-33,-3,-6,-12,-12,-18,-33,
    -3,-9,-6,-12,-15,-18,-54,-3,-6,-6,-18,-39,
    -54,0,-15,-9,-27,-33,-54,-3,-9,-9,-3,-21,
    -39,-6,-3,-39,-30,-39,-66,-6,-9,-6,-3,-15,
    -72,-9,-6,-12,-3,-21,-9,-6,-3,-12,-12,-18,
    -60,-3,-12,-6,-6,-18,-3,-15,-9,-6,-9,-18,
    -3,-36,-6,-6,-12,-12,-66,-42,0,-21,-15,-9,
    -36,-3,-30,-3,-9,-33,-3,-9,-12,-6,-9,-15,
    -3,-9,-21,-12,-6,-6,-51,-9,-15,-3,-6,-6,
    -36,-18,-3,-9,-9,-15,-24,-12,-6,-9,-3,-18,
    -24,-3,-12,-6,-9,-9,-15,-3,-18,-3,-12,-15,
    0,-30,-27,-24,-18,-18,0,-30,-33,-27,-24,-15,
    -3,-21,-39,-33,-6,-6,-3,-24,-9,-9,-9,-21};
static const uint8_t WT_FLAGS[62] = {1,0,0,0,0,0,1,0,0,0,0,4,8,10,0,10,1,10,8,8,8,8,8,1,8,8,8,4,1,5,0,1,1,0,1,0,0,0,8,10,10,10,8,10,10,0,10,0,0,8,10,0,0,10,10,0,8,8,1,1,0,0};
static const int8_t WT_OE[62] = {9,6,6,6,0,0,9,3,0,3,3,0,-6,-18,3,-9,12,-9,0,-3,0,-3,3,9,-3,-6,0,3,12,12,3,9,9,0,12,3,6,3,3,-27,-39,-42,-3,-45,-42,-6,-12,0,0,-3,-27,0,0,-39,-18,-3,-3,-3,15,21,3,6};


/* the correlation (x 127) of each wave with the one MORPH goes to, from the harmonics (host/wtab_test.c rho): a plain
 * crossfade of two waves of one level dips (anti-correlated) or swells (alike) halfway; the mix is brought back to it */
static const int8_t WT_RHO[WT_NW] = {99,110,100,56,49,40,-30,65,85,111,49,45,24,-46,9,1,-2,-13,19,37,31,27,-8,22,75,-22,-31,-7,-9,41,77,79,87,101,47,52,43,79,92,40,-3,-13,55,26,-32,45,-14,44,21,31,5,-5,27,34,3,1,-26,-16,-33,20,120,82,77,84,110};

static float wt_hash(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}
static float wt_db(float db) { return pl_exp2f(db * 0.1660964f); }              /* 10^(db / 20) */
static float wt_sqrt(float x) { return x > 0.0f ? pl_exp2f(0.5f * pl_log2f(x)) : 0.0f; }

/* wave id's harmonics 1..64 into amp[] (relative levels) and phs[] (cycles) */
static void wt_harm(int id, float *amp, float *phs)
{
    int band, n;
    amp[0] = phs[0] = 0.0f;
    if (id < 2 || id == 64) {                         /* 0 a sine, 1 a saw, 64 a square */
        for (n = 1; n <= 64; n++) {
            amp[n] = id == 0 ? (float)(n == 1) : id == 64 && !(n & 1) ? 0.0f : 1.0f / (float)n;
            phs[n] = 0.0f;
        }
        return;
    }
    {
        const int8_t *bd = &WT_BANDS[(id - 2) * 6];
        const int fl = WT_FLAGS[id - 2];
        float eo = 0.0f, ee = 0.0f, r, so, se;
        for (band = 0; band < 6; band++) {
            const int lo = 1 << band, hi = band == 5 ? 64 : (2 << band) - 1;
            float e = wt_db((float)bd[band]), sum = 0.0f;
            e *= e;
            for (n = lo; n <= hi; n++) {
                float w = pl_exp2f(-((fl & 4) ? 2.0f : (fl & 8) ? 0.0f : 1.0f) * pl_log2f((float)n));
                if (fl & 8) w *= 0.5f + wt_hash((uint32_t)(id * 131 + n));
                if ((fl & 1) && !(n & 1)) w *= 0.1f;
                if ((fl & 2) && (n & 1)) w *= 0.1f;
                amp[n] = w;
                sum += w;
            }
            for (n = lo; n <= hi; n++) amp[n] = wt_sqrt(amp[n] / sum * e * 2.0f);
        }
        r = wt_db((float)WT_OE[id - 2]);              /* the odd / even energy ratio as measured */
        r *= r;
        for (n = 1; n <= 64; n++) { if (n & 1) eo += amp[n] * amp[n]; else ee += amp[n] * amp[n]; }
        so = eo > 0.0f ? wt_sqrt((eo + ee) * r / (1.0f + r) / eo) : 1.0f;
        se = ee > 0.0f ? wt_sqrt((eo + ee) / (1.0f + r) / ee) : 1.0f;
        for (n = 1; n <= 64; n++) {
            amp[n] *= (n & 1) ? so : se;
            phs[n] = n == 1 ? 0.0f : wt_hash((uint32_t)(id * 7919 + n * 104729));
        }
    }
}

/* ---- the cache. wave / level name a block's table; used > 0: the block is taken (the clock it was last asked for);
 * ord: the order they were asked in, which they are built in; nh: harmonics built so far, rdy: all of them */
typedef struct { int8_t wave; uint8_t level, nh, rdy; uint32_t used, ord; } wt_ent_t;
static wt_ent_t wt_ent[WT_NB] HORT_POOL;
static int16_t wt_blk[WT_NB][WT_BLK] HORT_POOL;
static uint8_t wt_hold[HORT_NCH][2] HORT_POOL;          /* the blocks a track's voice holds (255: none) */
static uint32_t wt_clk HORT_POOL;
static int16_t wt_amp[65] HORT_POOL;                    /* the table in the making: harmonic n's amplitude (RMS WT_RMS) */
static uint16_t wt_phs[65] HORT_POOL;                   /* .. and phase (1/1024 cycle) */
static int8_t wt_cur HORT_POOL;                         /* .. its block, -1: none */

static void wt_reset(void)
{
    int e;
    pl_memset(wt_ent, 0, sizeof wt_ent);
    for (e = 0; e < HORT_NCH * 2; e++) wt_hold[e >> 1][e & 1] = 255;
    wt_cur = -1;
    wt_clk = 0;
}

static int wt_next(int w) { return w == 1 ? 64 : w == 64 ? 1 : w + 1; }   /* what MORPH goes to */

/* the block of a wave at a level: the one that has it, or the least recently asked for that no other track's voice
 * holds (and not keep): three voices hold six at most, so there is one. The block is cleared, built by wt_work */
static int wt_get(int wave, int lv, int lane, int keep)
{
    int e, best = -1, i;
    for (e = 0; e < WT_NB; e++)
        if (wt_ent[e].used && wt_ent[e].wave == wave && wt_ent[e].level == lv) { wt_ent[e].used = ++wt_clk; return e; }
    for (e = 0; e < WT_NB; e++) {
        int k, held = e == keep;
        for (k = 0; k < HORT_NCH; k++)
            if (k != lane && (wt_hold[k][0] == e || wt_hold[k][1] == e)) held = 1;
        if (!held && (best < 0 || wt_ent[e].used < wt_ent[best].used)) best = e;
    }
    for (e = 0; best < 0 && e < WT_NB; e++)             /* (more than three tracks: the oldest, whoever holds it) */
        if (e != keep && (best < 0 || wt_ent[e].used < wt_ent[best].used)) best = e;
    if (best < 0) best = 0;
    wt_ent[best].wave = (int8_t)wave;
    wt_ent[best].level = (uint8_t)lv;
    wt_ent[best].nh = wt_ent[best].rdy = 0;
    wt_ent[best].used = wt_ent[best].ord = ++wt_clk;
    if (wt_cur == best) wt_cur = -1;
    for (i = 0; i < 1 << WT_LBITS[lv]; i++) wt_blk[best][i] = 0;
    return best;
}

volatile uint32_t eng_prof_wave;                        /* tables built so far (the load log) */
static void wt_start(int wave)                          /* wt_amp / wt_phs for a wave: every harmonic at the same RMS */
{
    float amp[65], phs[65], s = 0.0f, g;
    int n;
    eng_prof_wave++;
    wt_harm(wave, amp, phs);
    for (n = 1; n <= 64; n++) s += amp[n] * amp[n];
    g = s > 0.0f ? WT_RMS / wt_sqrt(s * 0.5f) : 0.0f;
    for (n = 1; n <= 64; n++) {
        wt_amp[n] = (int16_t)clamp((int32_t)(amp[n] * g), -32000, 32000);
        wt_phs[n] = (uint16_t)((uint32_t)(phs[n] * 1024.0f) & 1023u);
    }
}

/* the sequencer's thread, once a block before the voices: build the asked-for tables, a few harmonics at a time */
void wt_work(void)
{
    int budget = WT_BUDGET;
    while (budget > 0) {
        int e, pick = -1;
        for (e = 0; e < WT_NB; e++)
            if (wt_ent[e].used && !wt_ent[e].rdy && (pick < 0 || wt_ent[e].ord < wt_ent[pick].ord)) pick = e;
        if (pick < 0) return;
        {
            wt_ent_t *en = &wt_ent[pick];
            const int bits = WT_LBITS[en->level], npt = 1 << bits, top = WT_LTOP[en->level];
            int16_t *tab = wt_blk[pick];
            if (wt_cur != pick) { wt_start(en->wave); wt_cur = (int8_t)pick; }
            while (en->nh < top && budget > 0) {
                const int n = ++en->nh, i0 = n * (1024 >> bits);
                const int32_t a = wt_amp[n];
                int i;
                budget -= npt;
                if (!a) continue;
                for (i = 0; i < npt; i++) {
                    const int32_t y = tab[i] + ((a * PL_SINE[(uint32_t)(i0 * i + wt_phs[n]) & 1023u]) >> 15);
                    tab[i] = (int16_t)clamp(y, -32767, 32767);
                }
            }
            if (en->nh >= top) { en->rdy = 1; wt_cur = -1; }
        }
    }
}

/* 4-point Hermite through a table of 2^bits points; ph is a Q32 phase */
static inline int32_t wt_read(const int16_t *tab, uint32_t ph, int bits)
{
    const uint32_t mask = (1u << bits) - 1u, ix = ph >> (32 - bits);
    const int32_t ym = tab[(ix - 1u) & mask], y0 = tab[ix], y1 = tab[(ix + 1u) & mask], y2 = tab[(ix + 2u) & mask],
                  t = (int32_t)((ph >> (22 - bits)) & 0x3FFu);           /* the way on to the next point, Q10 (32 bit maths: no 64 bit multiplies) */
    int32_t c = (y2 - ym) + 3 * (y0 - y1);                               /* y0 + t (c1 + t (c2 + t c3)) / 2 */
    c = 2 * ym - 5 * y0 + 4 * y1 - y2 + (c * t >> 10);
    c = (y1 - ym) + (c * t >> 10);
    return y0 + (c * t >> 11);
}

/* the gain that holds a crossfade's RMS: mix (1 - mu) A + mu B has (1 - mu)^2 + mu^2 + 2 mu (1 - mu) rho of a wave's
 * power, so 1 / its root (at most x3); mu Q15, rho x 127; returns Q16 */
static int32_t wt_mixgain(int32_t mu15, int rho)
{
    const float mu = (float)mu15 * (1.0f / 32768.0f), s2 = (1.0f - mu) * (1.0f - mu) + mu * mu + 2.0f * mu * (1.0f - mu) * ((float)rho * (1.0f / 127.0f));
    return (int32_t)(65536.0f * pl_exp2f(-0.5f * pl_log2f(s2 > 0.111f ? s2 : 0.111f)));
}

/* ---- the second oscillator (analytic: sine, triangle, saw, pulse; band-limited by polyBLEP), unison, FM and sync */
/* the step of a band-limited edge at phase t (Q32) for a phase step dt: Q15, -1 .. 0 .. +1 across dt */
static inline int32_t wt_blep(uint32_t t, uint32_t dt)
{
    int32_t x;
    if (t < dt) { x = (int32_t)(((uint64_t)t << 15) / dt); return 2 * x - ((x * x) >> 15) - 32768; }
    if (t > (uint32_t)(0u - dt)) { x = -(int32_t)(((uint64_t)(0u - t) << 15) / dt); return ((x * x) >> 15) + 2 * x + 32768; }
    return 0;
}
/* one of the four shapes at phase ph, Q15 at about equal loudness */
static int32_t wt_shape(int kind, uint32_t ph, uint32_t inc, uint32_t pw)
{
    if (kind == 0) return PL_SINE[ph >> 22] * 11500 >> 15;
    if (kind == 1) { const int32_t x = (int32_t)(ph >> 16); return ((x < 32768 ? x : 65535 - x) * 2 - 32768) * 14000 >> 15; }
    if (kind == 2) return (((int32_t)(ph >> 16) - 32768) - wt_blep(ph, inc)) * 14000 >> 15;
    return ((ph < pw ? 32767 : -32767) + wt_blep(ph, inc) - wt_blep(ph - pw, inc)) * 8800 >> 15;
}
/* the shape knob 0 .. 127 sine, triangle, saw, pulse, blended between neighbours */
static int32_t wt_osc2(int sh, uint32_t ph, uint32_t inc, uint32_t pw)
{
    const int pos = clamp(sh, 0, 127) * 3, a = pos >= 254 ? 2 : pos / 127, fr = (pos - a * 127) * 258;
    int32_t y = wt_shape(a, ph, inc, pw);
    if (fr) y += ((wt_shape(a + 1, ph, inc, pw) - y) * fr) >> 15;      /* (the shapes are within +-2^15 and fr under 2^15: it fits 32 bits) */
    return y;
}
/* an increment moved by exactly c cents: x 2^(c / 1200), once a block */
static inline uint32_t wt_cents(uint32_t inc, int32_t cents)
{
    return cents ? (uint32_t)((float)inc * pl_exp2f((float)cents * (1.0f / 1200.0f)) + 0.5f) : inc;
}

#define WT_ATT ACID_ATT
#define WT_REL ACID_REL
#define WT_OUT 3                                        /* the output gain: x 3 / 2 (the wave's RMS is 8000 of 32768) */
/* WAVE: TUNE DECAY WAVE MORPH PW | O2 O2SHAPE SUB | XMOD O2TUNE DETUNE UNISON. Osc 1 is the table (WAVE, MORPH, and PW the width of
 * the pulse MORPH goes to from the saw), osc 2 an analytic one at O2TUNE and DETUNE, XMOD its FM into osc 1 (above 0) or its sync to
 * osc 1 (below), UNISON two more copies of osc 1 detuned either way, SUB a sine an octave down.
 * Voice: x[2] flags as ACID's (bit 0 gate open, 1 attack done), x[3] the blocks (A | B << 8) and level (<< 16), f[0] MORPH now
 * (Q15), f[1] the crossfade's gain (Q16), ph[0..2] osc 1, the sub and osc 2's phases, c[0].a1 / a2 the unison copies',
 * k[0] the pitch (1/16 semitone), env[0] the amp, env[1] the decay */
static void wt_trigger(track_t *t, dvoice_t *v)
{
    const int16_t *p = &t->p[P_E0];
    const int lane = t->slot % HORT_NCH, wave = clamp(p[2], 0, WT_NW - 1);
    int32_t pitch = clamp((60 + t->nt + p[0]) * 16, 0, 127 * 16);
    uint32_t top;
    int lv, ia, ib;
    v->k[0] = (uint32_t)pitch;
    v->inc[0] = wt_cents(acid_inc(pitch), t->fine);       /* (the note's cents past its semitone) */
    top = 1932735283u / (v->inc[0] | 1u);               /* 0.45 fs / f0 harmonics */
    lv = top >= 64u ? 0 : top >= 16u ? 1 : 2;
    wt_hold[lane][0] = wt_hold[lane][1] = 255;          /* (this track's last voice lets go) */
    ia = wt_get(wave, lv, lane, -1);
    wt_hold[lane][0] = (uint8_t)ia;
    ib = wt_get(wt_next(wave), lv, lane, ia);
    wt_hold[lane][1] = (uint8_t)ib;
    v->x[3] = ia | (ib << 8) | (lv << 16);
    v->x[2] = 1;
    v->f[0] = clamp(p[3], 0, 127) * 258;
    v->f[1] = wt_mixgain(v->f[0], WT_RHO[wave]);
    v->c[0].a1 = (int32_t)((uint32_t)v->rng * 2654435761u);      /* (the copies start apart) */
    v->c[0].a2 = (int32_t)((uint32_t)v->rng * 1597334677u + 0x55555555u);
    v->env[0] = 0;
    v->env[1] = ENV1;
    v->k[1] = p[1] >= 127 ? 65536u : dk(34 + clamp(p[1], 0, 126) * 87 / 127);
}
/* k^16 of a Q16 factor (65536 stays 1) */
static uint32_t wt_pow16(uint32_t k)
{
    uint64_t q;
    int r;
    if (k >= 65536u) return 65536u;
    q = (uint64_t)k << 14;                              /* Q30: four squarings lose nothing that shows */
    for (r = 0; r < 4; r++) q = (q * q) >> 30;
    return (uint32_t)((q + 8192u) >> 14);
}
/* the voice's gain from its two envelopes (Q24 each), Q22 with the output scale, velocity and voice level in gs */
static inline int32_t wt_gain22(int32_t amp, int32_t env, float gs)
{
    return (int32_t)((float)mulq16(amp, (uint32_t)env >> 8) * gs);
}
static void wt_render(track_t *t, dvoice_t *v, int32_t *out, uint32_t n)
{
    const int16_t *p = &t->p[P_E0];
    const uint32_t pk = (uint32_t)v->x[3];
    const int ia = (int)(pk & 255u), ib = (int)((pk >> 8) & 255u), lv = (int)((pk >> 16) & 3u), bits = WT_LBITS[lv];
    const int a_ok = wt_ent[ia].rdy, b_ok = wt_ent[ib].rdy;
    const int16_t *ta = wt_blk[ia], *tb = wt_blk[ib];
    const int32_t m1 = clamp(p[3], 0, 127) * 258, o2 = clamp(p[5], 0, 127) * 258, sub = clamp(p[7], 0, 127) * 258,
                  xm = clamp(p[8], -127, 127), uni = clamp(p[11], 0, 127) > 0,
                  mstep = n ? (int32_t)(((int64_t)(m1 - v->f[0]) << 8) / (int32_t)n) : 0;
    const int use_b = b_ok && (v->f[0] || m1);
    const int32_t g1 = use_b ? wt_mixgain(m1, WT_RHO[wt_ent[ia].wave]) : 65536;       /* (Q16) */
    const int32_t gstep = n ? (g1 - v->f[1]) / (int32_t)n : 0;
    /* PW: the saw's neighbour is a pulse made of two saws apart by its width (a table's saw less its copy shifted) */
    const int pwm = use_b && wt_ent[ia].wave == 1 && p[4] != 64;
    const uint32_t pwq = 3932u + (uint32_t)clamp(p[4], 0, 127) * 454u;                 /* the width, Q16: 0.06 .. 0.94 of a turn (64: a half) */
    const uint32_t pwd = pwq << 16;
    const float pwf = (float)pwq * (1.0f / 65536.0f);
    const int32_t pwg = pwm ? (int32_t)(1183.0f / wt_sqrt(pwf * (1.0f - pwf))) : 0;   /* (x 4096: the pulse at the table's RMS) */
    const int32_t dc = clamp(p[10], 0, 100), ucents = uni ? dc : 0;      /* DETUNE: cents, one a step */
    int32_t gq = v->f[1];
    uint32_t i, ph = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2], pc1 = (uint32_t)v->c[0].a1, pc2 = (uint32_t)v->c[0].a2;
    int32_t amp = v->env[0], mq = v->f[0] << 8, g22 = 0, ds = 0, a_last = 0;
    uint32_t inc2, ic1, ic2, left = 0;
    const float gs = 0.375f * (float)vel_gain(v) * (1.0f / 32768.0f) * (float)VOICE_FS * (1.0f / 32768.0f);   /* amp x env 2 (Q24) to Q22 x WT_OUT / 2 x velocity x the voice level */
    const uint32_t rel16 = wt_pow16(WT_REL), dec16 = wt_pow16(v->k[1]);
    v->inc[1] = v->inc[0] >> 1;
    inc2 = (o2 || xm) ? wt_cents(acid_inc((int32_t)v->k[0] + clamp(p[9], -24, 24) * 16), dc + t->fine) : 0u;   /* (what is turned down costs nothing) */
    v->inc[2] = inc2;
    ic1 = uni ? wt_cents(v->inc[0], ucents) : 0u;
    ic2 = uni ? wt_cents(v->inc[0], -ucents) : 0u;
    for (i = 0; i < n; i++) {
        int32_t w = 0, x, a, y2r = 0;
        uint32_t phr = ph;
        if (!left) {                                    /* every 16 samples: the gain at its two ends, a ramp between */
            const uint32_t m = n - i < 16u ? n - i : 16u;
            const int32_t g0 = wt_gain22(amp, v->env[1], gs);
            uint32_t j;
            if (m == 16u) {
                if (v->x[2] & 1) { if (!(v->x[2] & 2)) { amp += WT_ATT * 16; if (amp >= ENV1) { amp = ENV1; v->x[2] |= 2; } } }
                else amp = mulq16(amp, rel16);
                v->env[1] = mulq16(v->env[1], dec16);
            } else {
                for (j = 0; j < m; j++) {
                    if (v->x[2] & 1) { if (!(v->x[2] & 2)) { amp += WT_ATT; if (amp >= ENV1) { amp = ENV1; v->x[2] |= 2; } } }
                    else amp = mulq16(amp, WT_REL);
                    v->env[1] = mulq16(v->env[1], v->k[1]);
                }
            }
            g22 = g0;
            ds = (wt_gain22(amp, v->env[1], gs) - g0) / (int32_t)m;
            left = m;
        }
        left--;
        if (o2 || xm) {                                 /* osc 2: heard (o2) and, as FM, steering osc 1 */
            y2r = wt_osc2(p[6], ph2, inc2, 0x80000000u);
            if (xm > 0) phr = ph + (uint32_t)(y2r * xm) * 1032u;
        }
        if (a_ok) {
            w = wt_read(ta, phr, bits);
            if (use_b) {
                const int32_t wb = pwm ? ((w - wt_read(ta, phr + pwd, bits)) * pwg) >> 12
                                       : wt_read(tb, phr, bits);
                w += ((wb - w) * (mq >> 9)) >> 14;
                w = (w * (gq >> 3)) >> 13;
            }
            if (uni) w = ((w + wt_read(ta, pc1, bits) + wt_read(ta, pc2, bits)) * 591) >> 10;
        }
        mq += mstep;
        gq += gstep;
        x = w;
        if (o2) x += (y2r * o2) >> 15;
        if (sub) x += PL_SINE[ph1 >> 22] * sub >> 16;                       /* SUB, half a level */
        {
            const uint32_t nph = ph + v->inc[0];
            if (xm < 0 && nph < ph) ph2 = (uint32_t)(((uint64_t)nph * inc2) / (v->inc[0] | 1u));   /* sync: osc 2 restarts with osc 1 */
            else ph2 += inc2;
            ph = nph;
        }
        ph1 += v->inc[0] >> 1; pc1 += ic1; pc2 += ic2;
        g22 += ds;
        a = (x * (g22 >> 8)) >> 14;                     /* (x up to 2^16, the gain at most 2^14.2: 31 bits) */
        out[i] += a;
        a_last = a;
    }
    if (n) v->last = a_last;
    v->ph[0] = ph; v->ph[1] = ph1; v->ph[2] = ph2;
    v->c[0].a1 = (int32_t)pc1; v->c[0].a2 = (int32_t)pc2;
    v->env[0] = amp;
    v->f[0] = m1;
    v->f[1] = g1;
    v->t += n;
    if (v->t >= LIFE_A) v->x[2] &= ~1;
    if (!(v->x[2] & 1) && amp < ENV_END) dm_end(v);
    if (v->env[1] < ENV_END) dm_end(v);
}
#define DM_WTAB_DEF {"WAVE", 1, 0, {PD("TUNE", F_SEMI, -24, 24, 0), PD("DECAY", F_INT, 0, 127, 127), \
    PD("WAVE", F_INT, 0, WT_NW - 1, 1), PD("MORPH", F_INT, 0, 127, 0), PD("PW", F_INT, 0, 127, 64), \
    PD("O2", F_INT, 0, 127, 0), PD("O2 SHP", F_INT, 0, 127, 85), PD("SUB", F_INT, 0, 127, 0), \
    PD("XMOD", F_INT, -127, 127, 0), PD("O2 TUN", F_SEMI, -24, 24, 0), PD("DETUNE", F_INT, 0, 100, 20), \
    PD("UNISON", F_INT, 0, 127, 0)}, wt_trigger, wt_render, 1, 0, acid_gate}
