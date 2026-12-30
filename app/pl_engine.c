/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the sound engine. A port of PlayLoop's tonic engine (Playdate C) to the FM-1,
 * with these changes for the hardware and for the sound:
 *  - every voice runs at the full rate (the Playdate ran kick, snare and perc at half rate and
 *    interpolated: audible imaging on bright sounds);
 *  - the saw is band-limited (PolyBLEP);
 *  - a voice that is retriggered while it still sounds hands its tail to a fade-out slot (3 ms),
 *    so rolls, ratchets and quick repeats no longer click;
 *  - the reverb is a stereo feedback delay network (4 lines, Householder matrix, damping, input
 *    diffusion and a low cut) instead of three combs and an allpass in mono at 11 kHz;
 *  - the echo ping-pongs left / right from one line;
 *  - tape stop reads the capture with Hermite (4-point) interpolation;
 *  - no libm, no double: the AC79's FPU is single precision. */
#include "pl_engine.h"
uint32_t plat_ticks(void);             /* a free-running clock (the platform's), for the meter */
#include "pl_hort.h"
#include "pl_plaits.h"
#include "pl_lxr.h"
#include "pl_math.h"
#include "pl_env.h"
#include "pl_port.h"

#define BLK 64                       /* the bus is built in blocks; events split them */
#define QSIZE 128
#define PEND 64
#define VOICE_OFF 0.0006f            /* -64 dB: a voice part is finished */
#ifndef FADE_S
#define FADE_S 0.0015f               /* retrigger fade of the old tail (LXR and the other voices that keep one: it renders as long as it fades) */
#endif

/* ------------------------------------------------------------ patches */

typedef struct {
    uint8_t wave, mmode, fmode, nshape;
    float freq, oatk, odec, mrate, mamt, nfreq, nq, natk, ndec, mix, dist, level, chs, phs;   /* chs, phs: the sends to the chorus and the phaser */
    float ngain;                     /* noise level match to the Playdate build (see put_patch) */
    float fenv;                      /* a synth voice: the filter envelope, octaves */
    uint8_t model;                   /* an engine voice: Hortator's model number and its eight knobs */
    int16_t k[HORT_NKNOB];
    uint8_t open, lx[LXR_NPARAM];    /* an LXR voice: model is its type */
    uint8_t vtype;                   /* the common filter (0 off, 1 low, 2 band, 3 high, 5 bell, 6 comb, 7..11 formant U O A E I) */
    float vhz, vq, voct, vatk, vdec, vsus, vrel;   /* and envelope. A synth has its low / band / high in fmode .. */
    uint8_t f2t;                     /* filter 2, after the first (X_F2TYPE) */
    float f2hz, f2q, f2oct;
    uint8_t e2dest, e2knob;          /* envelope 2 (E2_*): attack, decay, depth -1..1 */
    float e2atk, e2dec, e2dep;
} patch_t;
/* A synth voice (2.2, wave 3, PL_SYNTH) reads the same 18 values another way: mmode its machine (DUAL two
 * saws that turn into a sync sweep, PULSE two drifting pulses, TONE phase-modulated sines, BITS a chip that
 * crumbles), mrate the colour (what moves within the machine), mamt the sub, nfreq / nq / fmode the filter,
 * fenv its envelope, natk the glide, ndec the filter decay, mix the noise. */
#define PL_SYNTH 3
/* An engine voice (wave 4, PL_ENGINE: Hortator's drum engines, pl_hort.c) holds a model number in value 1 and
 * the model's knobs in 2..9; drive, eq and level stay where they are. */
#define PL_ENGINE 4
#define ENGINE_GAIN 1.6f             /* an engine's full voice against the drums' (host/hort_test.c) */
/* An LXR voice (wave 6, PL_LXR: pl_lxr.c) packs its settings into values 1..14 (pl_lxr.h). */
#define LXR_GAIN 0.9f                /* against the drums' (host/hort_test.c) */
#define LXR_RING_S 8                 /* a decay at the top never ends: faded out after this */

/* the factory kit (the same sounds as the Playdate build): wave, freq, oAtk, oDec, mMode, mRate,
 * mAmt, fMode, nFreq, nQ, nShape, nAtk, nDec, mix, dist, eqFreq, eqGain, level */
#ifndef PL_FM1                            /* (the device always has the app's kits: not stored twice) */
const float ENG_FACTORY_KIT[ENG_NTRK][ENG_NSND][ENG_NPARAM] = {
    {   /* K: kick, long kick, zap kick, tom */
        {0,   52, 0, 0.45f, 0, 0.10f, 30, 0, 3000, 0.7f, 0, 0, 0.03f, 0.08f, 0.35f,  90, 3, 1.00f},
        {0,   46, 0, 1.40f, 0, 0.16f, 20, 0, 2000, 0.7f, 0, 0, 0.02f, 0.04f, 0.20f,  60, 3, 1.00f},
        {1,   55, 0, 0.50f, 0, 0.50f, 44, 0, 2000, 0.7f, 0, 0, 0.02f, 0.00f, 0.50f, 100, 2, 0.90f},
        {0,   95, 0, 0.60f, 0, 0.25f, 12, 0, 1500, 0.7f, 0, 0, 0.03f, 0.06f, 0.15f,   0, 0, 0.90f},
    },
    {   /* S: snare, clap, rim, dirty */
        {1,  185, 0, 0.22f, 0, 0.12f,  8, 2, 1800, 0.8f, 0, 0, 0.30f, 0.55f, 0.30f, 220, 3, 0.90f},
        {0,  200, 0, 0.05f, 0, 0.10f,  0, 1, 1300, 1.8f, 2, 0, 0.35f, 1.00f, 0.30f, 1200, 3, 1.00f},
        {0,  430, 0, 0.07f, 1, 1180, 0.20f, 2, 3000, 0.8f, 0, 0, 0.04f, 0.20f, 0.50f,   0, 0, 0.90f},
        {0,  165, 0, 0.30f, 2, 2500, 0.30f, 0, 6000, 0.9f, 1, 0, 0.28f, 0.50f, 0.55f, 200, 2, 0.85f},
    },
    {   /* H: hat, open hat, shaker, ride */
        {0, 5300, 0, 0.06f, 1, 7900, 0.50f, 2, 7500, 1.2f, 0, 0,     0.08f, 0.70f, 0, 9000, 3, 0.70f},
        {0, 5300, 0, 0.50f, 1, 7900, 0.50f, 2, 7500, 1.2f, 0, 0,     0.60f, 0.70f, 0, 9000, 3, 0.65f},
        {0, 1000, 0, 0.01f, 0, 0.10f, 0,    1, 5500, 1.6f, 1, 0.02f, 0.10f, 1.00f, 0,    0, 0, 0.80f},
        {0, 3100, 0, 1.20f, 1, 4770, 0.60f, 2, 6000, 1.0f, 0, 0,     0.70f, 0.30f, 0, 8000, 2, 0.50f},
    },
    {   /* P: cowbell, conga, zap, clave */
        {1,  540, 0, 0.35f, 1,  800, 0.25f, 1,  800, 1.0f, 0, 0, 0.01f, 0.00f, 0.35f, 800, 4, 0.70f},
        {0,  220, 0, 0.35f, 0, 0.08f, 7,    0, 2500, 0.7f, 0, 0, 0.02f, 0.06f, 0.10f,   0, 0, 0.90f},
        {2,  300, 0, 0.30f, 0, 0.35f, 40,   0, 2000, 0.7f, 0, 0, 0.01f, 0.00f, 0.30f,   0, 0, 0.60f},
        {0, 1800, 0, 0.09f, 0, 0.02f, 5,    0, 2000, 0.7f, 0, 0, 0.01f, 0.00f, 0.20f,   0, 0, 0.80f},
    },
};
#endif

/* one kit per pattern (1.1): every note names its bank, so a pattern change sounds right from its first
 * hit. The 18 values are read where the app keeps them (eng_set_kit_source: no copy, 17 KB of RAM saved)
 * and turned into a patch when the note fires. A value is one 32-bit word: an edit cannot tear it. */
static const uint8_t *kit_src;
static int kit_stride, kit_off;
static void make_patch(patch_t *o, int ch, const float *a, const uint8_t *x);
static void value_mod(patch_t *p, int c, float v);
static void kit_get(patch_t *o, int b, int c, int s)
{
    c = eng_trk(c);                              /* (a voice of P: P's kit) */
#ifndef PL_FM1
    if (!kit_src) { make_patch(o, c, ENG_FACTORY_KIT[c][s], 0); return; }
#endif
    {
        const float *a = (const float *)(const void *)(kit_src + (b * ENG_NTRK * ENG_NSND + c * ENG_NSND + s) * kit_stride + kit_off);
        /* the ENG_NX bytes follow the values, in a source whose entries hold them (the tests': values only) */
        make_patch(o, c, a, kit_stride >= (int)(ENG_NPARAM * sizeof(float)) + ENG_NX
                   ? (const uint8_t *)(const void *)(a + ENG_NPARAM) : 0);
    }
}

static const uint8_t *lk_src PL_POOL;
static int lk_stride PL_POOL, lk_n PL_POOL, lk_lo PL_POOL, lk_hi PL_POOL, lk_lo2 PL_POOL;
static void (*lk_snd)(int, float *, uint8_t *) PL_POOL;
void eng_set_lock_source(const void *first, int stride, int n, int lo, int hi, int lo2, void (*sound)(int, float *, uint8_t *))
{
    lk_src = (const uint8_t *)first;
    lk_stride = stride; lk_n = n; lk_lo = lo; lk_hi = hi; lk_lo2 = lo2;
    lk_snd = sound;
}
static volatile int8_t tk_dofs[ENG_NCH] PL_POOL, tk_vofs[ENG_NCH] PL_POOL;   /* the note's own, on the sends: percent */
static int send_byte(int base, int ofs) { return ofs ? pl_clampi(base + ofs * 255 / 100, 0, 255) : base; }

static float SR = 44100.0f, INV_SR = 1.0f / 44100.0f;

/* ------------------------------------------------------------ events */

/* the queue and the waiting events hold an event's nine floats as Q9 fixed point (1 / 512: a pitch to 0.2 cent, a level
 * to 0.2 %, to +-64): 48 bytes an event, not 64 */
typedef struct {
    uint32_t time;
    uint8_t ch, snd, mto, kind, bank, glen;
    uint8_t smk[ENG_NMOD];
    int8_t smv[ENG_NMOD];
    uint16_t lk;
    int8_t ds, vs;
    int16_t sref;
    int16_t f[9];                           /* vol, pitch, decmul, modamt, modrate, pan, xfm, tone, mamt */
} evq_t;
static int16_t q9(float x) { return (int16_t)pl_clampi((int)pl_floorf(x * 512.0f + 0.5f), -32767, 32767); }
static float unq9(int16_t x) { return (float)x * (1.0f / 512.0f); }
static void ev_pack(evq_t *q, const eng_event_t *e)
{
    q->time = e->time; q->ch = e->ch; q->snd = e->snd; q->mto = e->mto; q->kind = e->kind; q->bank = e->bank; q->glen = e->glen;
    pl_memcpy(q->smk, e->smk, sizeof q->smk); pl_memcpy(q->smv, e->smv, sizeof q->smv);
    q->lk = e->lk; q->ds = e->ds; q->vs = e->vs; q->sref = e->sref;
    q->f[0] = q9(e->vol); q->f[1] = q9(e->pitch); q->f[2] = q9(e->decmul); q->f[3] = q9(e->modamt); q->f[4] = q9(e->modrate);
    q->f[5] = q9(e->pan); q->f[6] = q9(e->xfm); q->f[7] = q9(e->tone); q->f[8] = q9(e->mamt);
}
static void ev_unpack(eng_event_t *e, const evq_t *q)
{
    e->time = q->time; e->ch = q->ch; e->snd = q->snd; e->mto = q->mto; e->kind = q->kind; e->bank = q->bank; e->glen = q->glen;
    pl_memcpy(e->smk, q->smk, sizeof e->smk); pl_memcpy(e->smv, q->smv, sizeof e->smv);
    e->lk = q->lk; e->ds = q->ds; e->vs = q->vs; e->sref = q->sref;
    e->vol = unq9(q->f[0]); e->pitch = unq9(q->f[1]); e->decmul = unq9(q->f[2]); e->modamt = unq9(q->f[3]); e->modrate = unq9(q->f[4]);
    e->pan = unq9(q->f[5]); e->xfm = unq9(q->f[6]); e->tone = unq9(q->f[7]); e->mamt = unq9(q->f[8]);
}
static evq_t queue[QSIZE];
static volatile uint32_t q_write, q_read;
static evq_t pend[PEND] PL_POOL;            /* (RAM: the events are 48 bytes) */
static int n_pend;
static volatile uint32_t g_clock;

int eng_push(const eng_event_t *e)
{
    uint32_t w = q_write, next = (w + 1u) & (QSIZE - 1u);
    if (next == q_read) return 0;
    ev_pack(&queue[w], e);
    PL_BARRIER();
    q_write = next;
    return 1;
}

uint32_t eng_now(void) { return g_clock; }
void eng_skip(uint32_t n) { g_clock += n; }          /* audio the hardware played without a render (a late one): the time passed all the same */
float eng_sr(void) { return SR; }

/* ------------------------------------------------------------ voice */

static pl_rng_t noise_rng = {0x12345678u};
static inline float white(void)
{
    uint32_t x = noise_rng.s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    noise_rng.s = x;
    return (float)(int32_t)x * (1.0f / 2147483648.0f);
}

typedef struct {
    int active;
    uint32_t ctr;
    int wave;
    float phase, inc, f0;
    float oenv, oatkinc, ocoef; int oatt;
    float xidx, xphase, xinc;
    int fmode; float a1, a2, a3, k, ic1, ic2;
    union {                          /* a drum's mod and noise, or a synth's oscillators and filter (RAM) */
        struct {
            int mmode; float mamt, menv, mcoef, mphase, minc, mlp, mlpcoef;
            int nshape, natt; float nenv, natkinc, ncoef, nmaincoef, nlin;
            int clapn, clapctr, claplen;
        };
        struct {
            int sw;                  /* the machine: dual, pulse, tone, bits */
            float ph2, ph3, det, subph, color, sub, nmix;
            float famt, fbase;       /* filter: the envelope's octaves, cutoff / SR */
            float tgt, gcoef;        /* glide: the increment it goes to, per sample */
            float drift, lfo, mfb;   /* drift, the pulse's own PWM, the tone's feedback */
        };
        struct { int emodel; };      /* an engine voice: its state is pl_hort.c's slot of this voice */
    };
    float go, gn, drive, comp, chs, phs;
    float gl, gr;
    float fade, fadestep;            /* tails: 1 -> 0 over FADE_S */
    float last, dco;                 /* a voice that goes on: its last sample, and what is left of the step to it */
    uint8_t dc;
    /* the common envelope (a synth runs its own amp on oenv, with sus, rcoef and gate from here) and, for the
     * other voices, the common filter */
    float vsus, vrcoef, venv, vainc, vdcoef;
    int32_t vgate;                   /* samples left before the release */
    uint8_t stage, vt, vca, vatt;    /* vt as vtype; vca 1 the whole envelope, 2 attack only */
    uint8_t abuf;                    /* bell, comb, formant: whose state and delay line */
    uint8_t gon;                     /* slide: the source is read faster or slower while its pitch comes in */
    float gst, gk, gat, g0, g1;      /* semitones still to go, how they shrink, the read place and its two samples */
    float vfc, voct, vk, va1, va2, va3, vs1, vs2;
    uint8_t f2t;                     /* filter 2: its type, corner, 1/Q, envelope depth and state */
    float f2fc, f2k, f2oct, f2s1, f2s2;
    uint8_t e2dest, e2att;           /* envelope 2: where to, its level, steps, depth; for this block: what it adds */
    uint8_t e2knob;
    float e2, e2inc, e2coef, e2dep, e2cut, e2res, e2semi, e2base, e2gain, e2now;
    uint8_t lxf;                     /* an LXR voice: its own filter's cutoff follows the envelope */
} voice_t;

static voice_t voices[ENG_NCH];
static voice_t tails[ENG_NCH] PL_POOL;              /* (the fading ones: out of the fast RAM, there is no room) */
static uint32_t note_at[ENG_NCH] PL_POOL;           /* each voice's last note, for the screens: when, which of */
static float note_gate[ENG_NCH] PL_POOL;
static uint8_t note_snd[ENG_NCH] PL_POOL, note_len[ENG_NCH] PL_POOL;   /* the four (255: a step's own), how long */
static volatile float sl_tau[ENG_NCH] PL_POOL;      /* slide: each voice's time constant, 0 off */
static float sl_pit[ENG_NCH] PL_POOL;               /* its last note's pitch, and whether there was one */
static uint8_t sl_has PL_POOL;

static void voice_out(voice_t *v, const patch_t *p, const eng_event_t *e);
static volatile float fx_tempo = 120.0f;
static void gate_start(voice_t *v, const patch_t *p, const eng_event_t *e)
{
    v->vsus = p->vsus;
    v->vrcoef = pl_t60coef(p->vrel, SR);
    v->vgate = e->glen & 0x80 ? 0x7fffffff : (int32_t)(len_steps(e->glen) * SR * 15.0f / fx_tempo);   /* (bit 7: a key held down) */
}
/* a held note (the keyboard) is let go: its gate closes at the next block */
static volatile uint8_t rel_req[ENG_NCH];
void eng_release(int ch) { if (ch >= 0 && ch < ENG_NCH) rel_req[ch] = 1; }
/* Bell, comb and formant: for every kind of voice, in place of its own filter. Two sets of state a channel, taken
 * in turn, so a fading tail keeps its own. The comb's line holds 511 samples (down to 86 Hz); only the three tonal
 * tracks (B S M, channels 0..2) have lines: RAM. A comb on a drum plays unfiltered (the filter type knob skips it
 * there, see env_set). */
#define CMB 512
#define CMBS 8000.0f
#define CMB_CH 3                                       /* channels with a comb line */
typedef struct { float s[6]; int w; } alt_t;
static alt_t alt_st[2 * ENG_NCH] PL_POOL;
static int16_t comb_buf[2 * CMB_CH][CMB] PL_POOL;
static uint8_t alt_turn[ENG_NCH] PL_POOL;

static int voice_slot(const voice_t *v);

static void alt_start(voice_t *v)
{
    const int c = voice_slot(v) % ENG_NCH;
    alt_turn[c] ^= 1;
    v->abuf = (uint8_t)(2 * c + (alt_turn[c] & 1));
    pl_memset(&alt_st[v->abuf], 0, sizeof alt_st[0]);
    if (v->vt == 6 && v->abuf < 2 * CMB_CH) pl_memset(comb_buf[v->abuf], 0, sizeof comb_buf[0]);
}

/* one state-variable band pass over x into y (added), centre fc (of the rate), 1/Q k */
/* the bell: the resonance is the gain, flat at the middle, a cut below (to -18 dB), a boost above (+18), narrower the further out */
static inline float bell_k(float res) { return 1.0f / (1.0f + 3.0f * pl_absf(2.0f * res - 1.0f)); }
static inline float bell_gain(float res) { return pl_exp2f((2.0f * res - 1.0f) * 5.9829f) - 1.0f; }   /* 10^(+-18/20) - 1 */
static void alt_band(float *s, const float *x, float *y, int n, float fc, float k, float gain)
{
    const float g = pl_tanf(PL_PI * pl_clampf(fc, 0.0007f, 0.42f));
    const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2, out = gain * k;
    float s1 = s[0], s2 = s[1];
    int i;
    for (i = 0; i < n; i++) {
        const float v3 = x[i] - s2, v1 = a1 * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
        s1 = 2.0f * v1 - s1;
        s2 = 2.0f * v2 - s2;
        y[i] += out * v1;
    }
    s[0] = pl_absf(s1) < 1e-15f ? 0.0f : s1;
    s[1] = pl_absf(s2) < 1e-15f ? 0.0f : s2;
}

/* one state-variable low, high pass or notch (high 2) over s in place, corner fc (of the rate), 1/Q k */
static void alt_pass(float *st, float *s, int n, float fc, float k, int high)
{
    const float g = pl_tanf(PL_PI * pl_clampf(fc, 0.0007f, 0.42f));
    const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    float s1 = st[0], s2 = st[1];
    int i;
    for (i = 0; i < n; i++) {
        const float x = s[i], v3 = x - s2, v1 = a1 * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
        s1 = 2.0f * v1 - s1;
        s2 = 2.0f * v2 - s2;
        s[i] = high == 2 ? x - k * v1 : high ? x - k * v1 - v2 : v2;
    }
    st[0] = pl_absf(s1) < 1e-15f ? 0.0f : s1;
    st[1] = pl_absf(s2) < 1e-15f ? 0.0f : s2;
}

static void alt_filter(voice_t *v, float *out, int n)     /* n <= BLK; the envelope as at the block's start */
{
    alt_t *a = &alt_st[v->abuf];
    const float fc = pl_clampf(v->vfc * pl_exp2f(v->voct * v->venv + v->e2cut), 0.0007f, 0.42f);
    const float res = pl_clampf(v->e2res + pl_log2f(2.0f / v->vk) * (1.0f / 4.585f), 0.0f, 1.0f);   /* (vk: 1/Q) */
    float in[BLK];
    int i;
    if (v->vt == 6) {                                  /* comb: pitched at the cutoff, resonance its feedback */
        int16_t *line = comb_buf[v->abuf < 2 * CMB_CH ? v->abuf : 0];
        if (v->abuf >= 2 * CMB_CH) return;             /* (a drum: no line, the sound as it is) */
        const float d = pl_clampf(1.0f / fc, 2.0f, (float)(CMB - 2)), fb = 0.5f + 0.46f * res, g = 1.0f - 0.5f * fb;
        const int di = (int)d;
        const float df = d - (float)di;
        int w = a->w;
        for (i = 0; i < n; i++) {
            const float y0 = (float)line[(w - di) & (CMB - 1)], y1 = (float)line[(w - di - 1) & (CMB - 1)];
            const float y = pl_clampf(out[i] + fb * (y0 + (y1 - y0) * df) * (1.0f / CMBS), -4.0f, 4.0f);
            line[w] = (int16_t)(y * CMBS);
            w = (w + 1) & (CMB - 1);
            out[i] = y * g;
        }
        a->w = w;
        return;
    }
    if (v->vt == 15) {                                 /* notch: the band at the cutoff taken out, resonance narrows it */
        alt_pass(a->s, out, n, fc, v->vk, 2);
        return;
    }
    if (v->vt >= 13) {                                 /* shelves at the cutoff; resonance is their gain, -18 .. +18 dB */
        const float g = pl_tanf(PL_PI * fc), c = g / (1.0f + g), more = pl_exp2f((res - 0.5f) * 5.98f) - 1.0f;
        float z = a->s[0];
        for (i = 0; i < n; i++) {
            const float d = (out[i] - z) * c, lp = d + z;
            z = lp + d;
            out[i] += more * (v->vt == 13 ? lp : out[i] - lp);
        }
        a->s[0] = pl_absf(z) < 1e-15f ? 0.0f : z;
        return;
    }
    if (v->vt == 12) {                                 /* low pass gate: tone and level follow the envelope, a little late */
        const float to = pl_clampf(v->venv, 0.0f, 1.0f), was = a->s[4];
        const float lag = was + (to - was) * (to > was ? 0.7f : pl_minf((float)n * INV_SR * 40.0f, 1.0f));
        const float g0 = v->vca == 1 ? 1.0f : was * (2.0f - was), g1 = v->vca == 1 ? 1.0f : lag * (2.0f - lag);
        a->s[4] = lag;
        alt_pass(a->s, out, n, fc * pl_exp2f(-7.0f * (1.0f - lag)), v->vk, 0);
        for (i = 0; i < n; i++) out[i] *= g0 + (g1 - g0) * ((float)i / (float)n);
        return;
    }
    for (i = 0; i < n; i++) in[i] = out[i];
    if (v->vt == 5) {                                  /* bell: a boost or a cut at the cutoff, up to 18 dB, narrowing */
        alt_band(a->s, in, out, n, fc, bell_k(res), bell_gain(res));
    } else {                                           /* formant: a vowel's three peaks; cutoff slides them */
        static const float F[5][3] = {{325, 700, 2700}, {450, 800, 2830}, {800, 1150, 2900}, {400, 2000, 2800},
                                      {270, 2300, 3000}};    /* U O A E I */
        static const float G[3] = {5.0f, 3.2f, 1.6f};
        const int w = pl_clampi(v->vt - 7, 0, 4);
        const float k = 1.0f / (5.0f + 15.0f * res);
        const float at = pl_clampf(pl_log2f(fc * SR / 30.0f) * (1.0f / 9.06f), 0.0f, 1.0f);
        const float shift = pl_exp2f((at - 1.0f) * 1.5f);       /* all the way up: the vowel itself */
        int f;
        for (i = 0; i < n; i++) out[i] = 0.0f;
        for (f = 0; f < 3; f++) alt_band(a->s + 2 * f, in, out, n, F[w][f] * shift * INV_SR, k, G[f]);
    }
}

/* filter 2, after the first: low, band, high, bell, low and high shelf, notch; the same envelope moves it */
static void f2_run(voice_t *v, float *out, int n, float env)
{
    const int c2 = v->e2dest == E2_CUT2, r2 = v->e2dest == E2_RES2;     /* (envelope 2 on this filter) */
    const float fc = pl_clampf(v->f2fc * pl_exp2f(v->f2oct * env + (c2 ? v->e2now : 0.0f) * 6.0f), 0.0007f, 0.42f), g = pl_tanf(PL_PI * fc);
    const float res = pl_clampf(pl_log2f(2.0f / v->f2k) * (1.0f / 4.585f) + (r2 ? v->e2now : 0.0f), 0.0f, 1.0f);
    float s1 = v->f2s1, s2 = v->f2s2;
    int i;
    if (v->f2t == 5 || v->f2t == 6) {              /* the shelves: resonance is the gain */
        const float c = g / (1.0f + g), more = pl_exp2f((res - 0.5f) * 5.98f) - 1.0f;
        for (i = 0; i < n; i++) {
            const float d = (out[i] - s1) * c, lp = d + s1;
            s1 = lp + d;
            out[i] += more * (v->f2t == 5 ? lp : out[i] - lp);
        }
    } else {
        const float k = v->f2t == 4 ? bell_k(res) : r2 ? 2.0f * pl_exp2f(-4.585f * res) : v->f2k;
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const float bell = (v->f2t == 4 ? bell_gain(res) : pl_exp2f(1.0f + 2.0f * res) - 1.0f) * k;
        for (i = 0; i < n; i++) {
            const float x = out[i], v3 = x - s2, v1 = a1 * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
            s1 = 2.0f * v1 - s1;
            s2 = 2.0f * v2 - s2;
            out[i] = v->f2t == 1 ? v2 : v->f2t == 2 ? v1 : v->f2t == 3 ? x - k * v1 - v2 : v->f2t == 7 ? x - k * v1 : x + bell * v1;
        }
    }
    v->f2s1 = pl_absf(s1) < 1e-15f ? 0.0f : s1;
    v->f2s2 = pl_absf(s2) < 1e-15f ? 0.0f : s2;
}

/* the common filter and envelope of a drum, engine or LXR voice, from this note on. With sustain the generator
 * was told to ring on and the envelope here shapes it; without, it only moves the filter (and, vca 2, fades in) */
/* A Plaits channel has one voice, and SKIN and a sliding ACID keep theirs: a note struck while it still sounds goes on through the same filters and from the
 * same level (emptied filters or an envelope from zero would be a pop). -1: a note from silence */
static float stage_from = -1.0f;

static void stage_start(voice_t *v, const patch_t *p, const eng_event_t *e, int type, float hz, float q, float oct,
                        float atk, float dec)
{
    const float dm = e->decmul < 0.05f ? 0.05f : e->decmul;
    v->vt = (uint8_t)type;
    v->vca = p->vsus > 0.0f ? 1 : (p->wave == PL_ENGINE && atk > 0.0005f ? 2 : 0);
    v->lxf = p->wave == PL_LXR && (oct != 0.0f || p->e2dest == E2_CUT1) && !type;
    v->f2t = p->f2t;
    v->stage = type || v->vca || v->lxf || v->f2t || (p->wave != PL_SYNTH && (p->e2dest == E2_CUT1 || p->e2dest == E2_RES1));
    if (!v->stage) return;
    if (v->f2t) {
        v->f2fc = pl_clampf(p->f2hz * pl_exp2f(e->pitch * (1.0f / 24.0f)), 30.0f, 16000.0f) * INV_SR;
        v->f2k = 1.0f / (p->f2q < 0.5f ? 0.5f : p->f2q);
        v->f2oct = p->f2oct * e->modamt;
        if (stage_from < 0.0f) v->f2s1 = v->f2s2 = 0.0f;
    }
    gate_start(v, p, e);
    if (atk > 0.0005f) { v->vatt = 1; v->venv = v->vca && stage_from > 0.0f ? stage_from : 0.0f; v->vainc = 1.0f / (atk * SR); }
    else { v->vatt = 0; v->venv = 1.0f; }
    v->vdcoef = pl_t60coef(dec * dm, SR);
    if (!v->lxf && (type < 7 || type > 11))        /* half the key; the comb all of it, vowels none */
        hz = pl_clampf(hz * pl_exp2f(e->pitch * (type == 6 ? 1.0f / 12.0f : 1.0f / 24.0f)), 30.0f, 16000.0f);
    v->vfc = hz * INV_SR;
    v->voct = oct * e->modamt;
    v->vk = 1.0f / (q < 0.5f ? 0.5f : q);
    if (stage_from < 0.0f) v->vs1 = v->vs2 = 0.0f;
    v->va1 = v->va2 = v->va3 = 0.0f;
    if (type >= 5 && stage_from < 0.0f) alt_start(v);       /* (else its state is where the last note left it) */
}
static void stage_run(voice_t *v, float *out, int n)
{
    float env = v->venv, s1 = v->vs1, s2 = v->vs2, a1 = v->va1, a2 = v->va2, a3 = v->va3;
    const float sus = v->vsus, k = v->e2res != 0.0f ? v->vk * pl_exp2f(-4.585f * v->e2res) : v->vk;
    const int vt = v->vt < 4 ? v->vt : 0, vca = v->vca;
    int att = v->vatt, i;
    int32_t gate = v->vgate;
    const float at_start = env;
    if (v->vt >= 5) alt_filter(v, out, n);
    for (i = 0; i < n; i++) {
        float x = out[i];
        if (vt && (i & 7) == 0) {
            float fc = v->vfc * pl_exp2f(v->voct * env + v->e2cut), g;
            fc = pl_clampf(fc, 0.0007f, 0.42f);
            g = pl_tanf(PL_PI * fc);
            a1 = 1.0f / (1.0f + g * (g + k));
            a2 = g * a1;
            a3 = g * a2;
        }
        if (vt) {
            float v1, v2, v3;
            v3 = x - s2;
            v1 = a1 * s1 + a2 * v3;
            v2 = s2 + a2 * s1 + a3 * v3;
            s1 = 2.0f * v1 - s1;
            s2 = 2.0f * v2 - s2;
            x = vt == 1 ? v2 : (vt == 2 ? v1 : x - k * v1 - v2);
        }
        if (att) {
            env += v->vainc;
            if (env >= 1.0f) { env = 1.0f; att = 0; }
        } else if (gate > 0 || sus <= 0.0f) env = sus + (env - sus) * v->vdcoef;
        else env *= v->vrcoef;
        if (gate > 0) gate--;
        out[i] = vca == 1 || (vca == 2 && att) ? x * env : x;
    }
    if (v->f2t) f2_run(v, out, n, at_start);
    v->venv = env; v->vatt = (uint8_t)att; v->vgate = gate;
    v->va1 = a1; v->va2 = a2; v->va3 = a3;
    v->vs1 = pl_absf(s1) < 1e-15f ? 0.0f : s1;
    v->vs2 = pl_absf(s2) < 1e-15f ? 0.0f : s2;
    if (vca == 1 && gate <= 0 && !att && env < VOICE_OFF) v->active = 0;
}
static void synth_trigger(voice_t *v, const patch_t *p, const eng_event_t *e);
static void engine_trigger(voice_t *v, const patch_t *p, const eng_event_t *e);
static void lxr_voice_trigger(voice_t *v, const patch_t *p, const eng_event_t *e);
static void e2_start(voice_t *v, const patch_t *p, const eng_event_t *e);
static int voice_slot(const voice_t *v) { return v >= tails && v < tails + ENG_NCH ? ENG_NCH + (int)(v - tails) : (int)(v - voices); }
volatile uint32_t eng_prof_trig;
volatile uint32_t eng_prof_fire, eng_prof_tail[2];   /* ticks spent starting notes / rendering fading tails (the load log) */                /* note-ons so far: the platform's per-block load log reads it */
static void voice_trigger(voice_t *v, voice_t *tail, const patch_t *p, const eng_event_t *e)
{
    eng_prof_trig++;
    float pr = pl_exp2f(e->pitch * (1.0f / 12.0f));
    float dm = e->decmul < 0.05f ? 0.05f : e->decmul;
    float mr = e->modrate < 0.05f ? 0.05f : e->modrate;
    float fc, g, go, gn;
    int on = 0;

    /* the old note fades out instead of being cut off mid-cycle */
    if (v->active) {
        if (v->wave == PL_LXR) on = 1;
        else if (v->wave == PL_ENGINE && v->emodel >= HORT_PLAITS) on = 0;   /* Plaits: one voice a channel */
        else if (v->wave == PL_ENGINE)              /* a head that rings on, or a bass that slides: the same voice */
            on = !(p->wave == PL_ENGINE && p->model == v->emodel &&
                   (p->model == HORT_SKIN || hort_slides(voice_slot(v), p->model)));
        else
            on = (v->wave == PL_SYNTH ? v->oenv * v->go : v->oenv * v->go + v->nenv * v->gn) > VOICE_OFF * 4.0f;
    }
    /* no tail (ACID sliding, SKIN, Plaits): the same voice goes on, its output eased over from where it was */
    v->dc = (uint8_t)(v->active && !on);
    if (!v->dc) v->dco = 0.0f;
    if (on) {
        *tail = *v;
        tail->fade = 1.0f;
        tail->fadestep = 1.0f / (FADE_S * SR);
        if (v->wave == PL_ENGINE) hort_hand_over(voice_slot(v), voice_slot(tail));
        if (v->wave == PL_LXR) lxr_hand_over(voice_slot(v), voice_slot(tail));
    }
    if (p->wave == PL_LXR) { lxr_voice_trigger(v, p, e); return; }
    if (p->wave == PL_ENGINE) { engine_trigger(v, p, e); return; }
    if (p->wave == PL_SYNTH) { synth_trigger(v, p, e); return; }

    v->ctr = 0;
    v->wave = p->wave;
    v->f0 = p->freq * pr * INV_SR;
    if (v->f0 > 0.45f) v->f0 = 0.45f;
    v->inc = v->f0;
    v->phase = 0.0f;

    if (p->oatk > 0.0005f) { v->oatt = 1; v->oenv = 0.0f; v->oatkinc = 1.0f / (p->oatk * SR); }
    else { v->oatt = 0; v->oenv = 1.0f; }
    v->ocoef = pl_t60coef(p->odec * dm, SR);

    v->mmode = p->mmode;
    v->mamt = p->mamt * e->modamt;
    v->menv = 1.0f;
    v->mcoef = pl_expf(-6.908f * 8.0f / (p->mrate * mr * SR));   /* per 8 samples */
    v->mphase = 0.0f;
    v->minc = p->mrate * pr * mr * INV_SR;
    if (v->minc > 0.45f) v->minc = 0.45f;
    v->mlp = 0.0f;
    v->mlpcoef = 1.0f - pl_expf(-PL_TWO_PI * p->mrate * mr * INV_SR);

    v->xidx = e->xfm;
    v->xphase = 0.0f;
    v->xinc = v->f0 * 2.76f;
    if (v->xinc > 0.45f) v->xinc = 0.45f;

    fc = p->nfreq * pl_exp2f(e->pitch * (1.0f / 24.0f));
    if (fc < 30.0f) fc = 30.0f;
    if (fc > 16000.0f) fc = 16000.0f;
    if (fc > 0.42f * SR) fc = 0.42f * SR;
    g = pl_tanf(PL_PI * fc * INV_SR);
    v->k = 1.0f / (p->nq < 0.3f ? 0.3f : p->nq);
    v->a1 = 1.0f / (1.0f + g * (g + v->k));
    v->a2 = g * v->a1;
    v->a3 = g * v->a2;
    v->ic1 = v->ic2 = 0.0f;
    v->fmode = p->fmode;

    v->nshape = p->nshape;
    if (p->natk > 0.0005f) { v->natt = 1; v->nenv = 0.0f; v->natkinc = 1.0f / (p->natk * SR); }
    else { v->natt = 0; v->nenv = 1.0f; }
    v->nmaincoef = pl_t60coef(p->ndec * dm, SR);
    v->ncoef = v->nmaincoef;
    v->nlin = 1.0f / ((p->ndec * dm < 0.001f ? 0.001f : p->ndec * dm) * SR);
    v->clapn = 0;
    if (p->nshape == 2) {              /* three short bursts, then the tail: 11 ms apart */
        v->clapn = 3;
        v->claplen = (int)(0.011f * SR);
        v->clapctr = v->claplen;
        v->ncoef = pl_t60coef(0.02f, SR);
    }

    if (p->vsus > 0.0f) {              /* sustain: body and noise ring on, the envelope after them shapes the note */
        v->oatt = 0; v->oenv = 1.0f;
        v->ocoef = v->nmaincoef = pl_t60coef(8.0f, SR);
        if (v->nshape == 1) v->nshape = 0;
        if (v->nshape != 2) v->ncoef = v->nmaincoef;
    }
    stage_start(v, p, e, p->vtype, p->vhz, p->vq, p->voct, p->oatk, p->odec);

    go = 2.0f * (1.0f - p->mix); if (go > 1.0f) go = 1.0f;
    gn = 2.0f * p->mix;          if (gn > 1.0f) gn = 1.0f;
    v->go = go * e->vol;
    v->gn = gn * e->vol * p->ngain;
    voice_out(v, p, e);
}

static void voice_out(voice_t *v, const patch_t *p, const eng_event_t *e)   /* drive, pan, level */
{
    float pan;
    if (p->dist > 0.001f) {
        v->drive = 1.0f + p->dist * p->dist * 24.0f;
        v->comp = 1.0f / pl_ftanh(v->drive);
    } else {
        v->drive = 0.0f;
        v->comp = 1.0f;
    }

    v->chs = p->chs; v->phs = p->phs;
    pan = e->pan;
    if (pan < -1.0f) pan = -1.0f;
    if (pan > 1.0f) pan = 1.0f;
    v->gl = p->level * (pan > 0.0f ? 1.0f - pan : 1.0f);
    v->gr = p->level * (pan < 0.0f ? 1.0f + pan : 1.0f);
    v->fade = 1.0f;
    v->fadestep = 0.0f;
    v->active = 1;
}

/* ---- the synth voice (2.2): two oscillators and a sub into a filter with its own envelope, then the amp.
 * Pitch, length, the step's bend (filter envelope) and rate (filter decay), tone, FM and morph all act on it. */
static void synth_trigger(voice_t *v, const patch_t *p, const eng_event_t *e)
{
    float pr = pl_exp2f(e->pitch * (1.0f / 12.0f));
    float dm = e->decmul < 0.05f ? 0.05f : e->decmul;
    float tgt = p->freq * pr * INV_SR, was = v->inc;
    int glide = p->natk > 0.002f && v->active && v->wave == PL_SYNTH && was > 0.0f;
    if (tgt > 0.45f) tgt = 0.45f;
    v->ctr = 0;
    v->wave = PL_SYNTH;
    v->sw = p->mmode;
    v->f0 = tgt;
    v->tgt = tgt;
    v->inc = glide ? was : tgt;
    v->gcoef = glide ? pl_expf(-1.0f / (p->natk * SR)) : 0.0f;
    if (!glide) {                                  /* the second oscillator starts anywhere: no two notes alike */
        v->phase = v->subph = v->ph3 = v->mfb = 0.0f;
        v->ph2 = 0.5f + 0.5f * white();
        v->lfo = 0.5f + 0.5f * white();
        v->drift = white() * 0.0015f;
    }
    v->color = p->mrate;
    v->det = p->mmode == 0 ? pl_exp2f((p->mrate < 0.5f ? p->mrate * 2.0f : 1.0f) * (0.3f / 12.0f))  /* up to 30 cents */
           : pl_exp2f(0.07f / 12.0f);                                                             /* pulses: 7 cents */
    v->sub = p->mamt;
    v->nmix = p->mix * 0.7f;

    if (p->oatk > 0.0005f) { v->oatt = 1; v->oenv = 0.0f; v->oatkinc = 1.0f / (p->oatk * SR); }
    else { v->oatt = 0; v->oenv = 1.0f; }
    v->ocoef = pl_t60coef(p->odec * dm, SR);

    v->fbase = p->nfreq * pl_exp2f(e->pitch * (1.0f / 24.0f)) * INV_SR;   /* half the key */
    v->famt = p->fenv * e->modamt;             /* the filter follows the amp envelope */
    v->stage = 0;
    gate_start(v, p, e);
    v->k = 1.0f / (p->nq < 0.5f ? 0.5f : p->nq);
    v->fmode = p->fmode;
    v->ic1 = v->ic2 = 0.0f;
    v->ctr = 0;
    if (p->vtype >= 5 || p->f2t) {                 /* bell, comb, formant, filter 2: after the voice, which has its own envelope */
        stage_start(v, p, e, p->vtype >= 5 ? p->vtype : 0, p->nfreq, p->nq, p->fenv, p->oatk, p->odec);
        v->vca = 0;
    }

    v->xidx = e->xfm;
    v->xphase = 0.0f;
    v->xinc = tgt * 2.76f;
    if (v->xinc > 0.45f) v->xinc = 0.45f;

    v->go = e->vol * 0.8f;
    v->gn = 0.0f;
    voice_out(v, p, e);
}

/* PolyBLEP residual for a unit step at phase t (0..1), increment dt */
static inline float polyblep(float t, float dt)
{
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

/* The voice runs in short passes, each a tight loop without decisions inside (the oscillator once
 * per mod mode and wave, the noise once per filter), then drive and EQ when they are on. */
static inline __attribute__((always_inline))
void osc_pass(voice_t *v, float *out, int n, const int mmode, const int wave)
{
    const float f0 = v->f0, mamt = v->mamt, mcoef = v->mcoef, minc = v->minc, mlpcoef = v->mlpcoef;
    const float xidx = v->xidx, xinc = v->xinc, oatkinc = v->oatkinc, ocoef = v->ocoef, go = v->go;
    uint32_t ctr = v->ctr;
    float phase = v->phase, inc = v->inc, oenv = v->oenv;
    float menv = v->menv, mphase = v->mphase, mlp = v->mlp, xphase = v->xphase;
    int oatt = v->oatt, i;
    const int xon = xidx != 0.0f;
    for (i = 0; i < n; i++) {
        float pm = 0.0f, o;
        if (mmode == 0) {
            if ((ctr & 7u) == 0u) {
                inc = f0 * pl_exp2f(mamt * menv * (1.0f / 12.0f));
                if (inc > 0.45f) inc = 0.45f;
                menv *= mcoef;
            }
        } else if (mmode == 1) {
            pm = mamt * pl_fsin01(mphase);
            mphase += minc;
            if (mphase >= 1.0f) mphase -= 1.0f;
        } else {
            mlp += mlpcoef * (white() - mlp);
            pm = mamt * mlp * 4.0f;
        }
        ctr++;
        if (xon) {
            pm += xidx * pl_fsin01(xphase);
            xphase += xinc;
            if (xphase >= 1.0f) xphase -= 1.0f;
        }
        if (wave == 0) {
            o = pl_fsin01(pl_wrap01(phase + pm));
        } else if (wave == 1) {
            float x = pl_wrap01(phase + pm + 0.25f) - 0.5f;
            o = 1.0f - 4.0f * (x < 0.0f ? -x : x);
        } else {
            float t = pl_wrap01(phase + pm + 0.5f);
            o = 2.0f * t - 1.0f - polyblep(t, inc);
        }
        phase += inc;
        if (phase >= 1.0f) phase -= 1.0f;
        if (oatt) {
            oenv += oatkinc;
            if (oenv >= 1.0f) { oenv = 1.0f; oatt = 0; }
        } else {
            oenv *= ocoef;
        }
        out[i] = o * oenv * go;
    }
    v->ctr = ctr;
    v->phase = phase; v->inc = inc; v->oenv = oenv; v->oatt = oatt;
    v->menv = menv; v->mphase = mphase; v->mlp = mlp; v->xphase = xphase;
}

static inline __attribute__((always_inline))
void noise_pass(voice_t *v, float *out, int n, const int fmode, const int add)
{
    const float a1 = v->a1, a2 = v->a2, a3 = v->a3, k = v->k, gn = v->gn;
    const float natkinc = v->natkinc, nlin = v->nlin, nmaincoef = v->nmaincoef;
    const int nshape = v->nshape, claplen = v->claplen;
    float ic1 = v->ic1, ic2 = v->ic2, nenv = v->nenv, ncoef = v->ncoef;
    int natt = v->natt, clapn = v->clapn, clapctr = v->clapctr, i;
    for (i = 0; i < n; i++) {
        float in = white();
        float v3 = in - ic2;
        float v1 = a1 * ic1 + a2 * v3;
        float v2 = ic2 + a2 * ic1 + a3 * v3;
        float nz, y;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        nz = fmode == 0 ? v2 : (fmode == 1 ? v1 : in - k * v1 - v2);
        if (natt) {
            nenv += natkinc;
            if (nenv >= 1.0f) { nenv = 1.0f; natt = 0; }
        } else if (nshape == 1) {
            nenv -= nlin;
            if (nenv < 0.0f) nenv = 0.0f;
        } else {
            nenv *= ncoef;
        }
        if (clapn) {
            if (--clapctr <= 0) {
                nenv = 1.0f;
                clapctr = claplen;
                if (--clapn == 0) ncoef = nmaincoef;
            }
        }
        y = nz * nenv * gn;
        out[i] = add ? out[i] + y : y;
    }
    v->ic1 = ic1; v->ic2 = ic2; v->nenv = nenv; v->ncoef = ncoef;
    v->natt = natt; v->clapn = clapn; v->clapctr = clapctr;
}

/* The four machines. Each runs into the same saturated filter and amp; the filter envelope (F.DECAY) also
 * moves the timbre inside the machine (the sync's ratio, the tone's index), so a note opens and settles.
 * All drift a little (a slow random walk, about 2 cents), as two analogue oscillators would. */
static inline __attribute__((always_inline))
void synth_pass(voice_t *v, float *out, int n, const int sw)
{
    const int fmode = v->fmode;
    const float tgt = v->tgt, gcoef = v->gcoef, det = v->det, c = v->color, sub = v->sub, nmix = v->nmix;
    const float xidx = v->xidx, xinc = v->xinc, oatkinc = v->oatkinc, ocoef = v->ocoef, go = v->go, k = v->k;
    const float fbase = v->fbase, famt = v->famt;
    /* DUAL: the second saw comes in up to half the colour, the sync voice past it */
    const float dmix = c < 0.5f ? c * 2.0f : 1.0f, smix = c > 0.5f ? (c - 0.5f) * 2.0f : 0.0f;
    const float dnorm = 1.0f / (1.0f + 0.55f * dmix);
    /* PULSE: width from the colour, its own slow PWM; BITS: tri to pulse, then the crumble */
    const float pw0 = 0.5f - 0.36f * c;
    const float bpw = c < 0.6f ? 0.5f : c < 0.8f ? 0.25f : 0.125f, bsteps = (float)(int)(32.0f - 26.0f * c), binv = 1.0f / bsteps;
    float phase = v->phase, ph2 = v->ph2, ph3 = v->ph3, subph = v->subph, inc = v->inc, oenv = v->oenv, xphase = v->xphase;
    float a1 = v->a1, a2 = v->a2, a3 = v->a3, ic1 = v->ic1, ic2 = v->ic2;
    const float sus = v->vsus, rcoef = v->vrcoef;
    /* envelope 2 on the filter (a synth's usual): sample by sample here, and the machine's timbre goes with it */
    const int e2f = v->e2dest == E2_CUT1 || v->e2dest == E2_RES1;
    const float e2c8 = e2f ? pl_powf(v->e2coef, 8.0f) : 0.0f, bend = pl_exp2f(v->e2semi * (1.0f / 12.0f));
    float e2 = v->e2, kk = k;
    int e2att = v->e2att;
    int32_t gate = v->vgate;
    float drift = v->drift, lfo = v->lfo, mfb = v->mfb;
    float dr = 1.0f + drift, ratio = 1.0f, idx1 = 0.0f, idx2 = 0.0f, pw = pw0;
    uint32_t ctr = v->ctr;
    int oatt = v->oatt, i;
    const int xon = xidx != 0.0f;
    {   /* the timbre as it stands (a pass can start between two updates) */
        float te = 0.35f + 0.65f * (e2f ? e2 : oenv);
        ratio = 1.0f + smix * 6.0f * te;
        pw = pw0 + 0.08f * pl_fsin01(lfo);
        idx1 = c * 1.25f * te;
        idx2 = (c > 0.55f ? (c - 0.55f) * 1.6f : 0.0f) * te * te;
    }
    for (i = 0; i < n; i++) {
        float pm = 0.0f, o, t, v1, v2, v3, y, ii;
        if ((ctr & 7u) == 0u) {                    /* every 8 samples: filter, drift, the machine's timbre */
            float fc = fbase * pl_exp2f(famt * oenv + (v->e2dest == E2_CUT1 ? e2 * v->e2dep * 6.0f : 0.0f)), g,
                  te = 0.35f + 0.65f * (e2f ? e2 : oenv);
            if (v->e2dest == E2_RES1)
                kk = 2.0f * pl_exp2f(-4.585f * pl_clampf(pl_log2f(2.0f / k) * (1.0f / 4.585f) + e2 * v->e2dep, 0.0f, 1.0f));
            if (e2f && v->vt < 5) {              /* (the other filter types: stepped by the block) */
                if (e2att) { e2 += v->e2inc * 8.0f; if (e2 >= 1.0f) { e2 = 1.0f; e2att = 0; } }
                else e2 *= e2c8;
            }
            if (fc > 0.42f) fc = 0.42f;
            if (fc < 0.0007f) fc = 0.0007f;
            g = pl_tanf(PL_PI * fc);
            a1 = 1.0f / (1.0f + g * (g + kk));
            a2 = g * a1;
            a3 = g * a2;
            drift = drift * 0.9995f + white() * 0.00004f;
            dr = 1.0f + drift;
            if (sw == 0) ratio = 1.0f + smix * 6.0f * te;
            if (sw == 1) {
                lfo += 0.00011f;                   /* about 0.6 hz */
                if (lfo >= 1.0f) lfo -= 1.0f;
                pw = pw0 + 0.08f * pl_fsin01(lfo);
            }
            if (sw == 2) {
                idx1 = c * 1.25f * te;
                idx2 = (c > 0.55f ? (c - 0.55f) * 1.6f : 0.0f) * te * te;
            }
        }
        ctr++;
        if (gcoef > 0.0f) inc = tgt + (inc - tgt) * gcoef;
        ii = inc * dr * bend;
        if (xon) {
            pm = xidx * pl_fsin01(xphase);
            xphase += xinc;
            if (xphase >= 1.0f) xphase -= 1.0f;
        }
        t = pm != 0.0f ? pl_wrap01(phase + pm) : phase;
        if (sw == 0) {                             /* DUAL: two saws, then a resonant sync voice */
            float i2 = ii * det;
            o = 2.0f * t - 1.0f - polyblep(t, ii);
            o = (o + dmix * (2.0f * ph2 - 1.0f - polyblep(ph2, i2))) * dnorm;
            ph2 += i2;
            if (ph2 >= 1.0f) ph2 -= 1.0f;
            if (smix > 0.0f) o = o * (1.0f - 0.75f * smix) + smix * 1.3f * pl_fsin01(pl_wrap01(t * ratio)) * (1.0f - t);
        } else if (sw == 1) {                      /* PULSE: two, a few cents apart, both breathing */
            float i2 = ii * det, t2 = t - pw, u2 = ph2 - (1.0f - pw);
            if (t2 < 0.0f) t2 += 1.0f;
            if (u2 < 0.0f) u2 += 1.0f;
            o = (t < pw ? 1.0f : -1.0f) + polyblep(t, ii) - polyblep(t2, ii);
            o += 0.7f * ((ph2 < 1.0f - pw ? 1.0f : -1.0f) + polyblep(ph2, i2) - polyblep(u2, i2));
            o *= 0.6f;
            ph2 += i2;
            if (ph2 >= 1.0f) ph2 -= 1.0f;
        } else if (sw == 2) {                      /* TONE: a sine, a fed-back modulator, a bright one at 3 */
            float m = pl_fsin01(pl_wrap01(t + 0.18f * c * mfb));
            float m2 = idx2 > 0.0f ? pl_fsin01(ph3) : 0.0f;
            mfb = m;
            o = pl_fsin01(pl_wrap01(t + idx1 * m + idx2 * m2));
            ph3 += ii * 3.0f;
            if (ph3 >= 1.0f) ph3 -= 1.0f;
        } else {                                   /* BITS: a 4-bit triangle, a stepped pulse, fewer steps per cycle */
            float tq = pl_floorf(t * bsteps) * binv, x = tq + 0.25f, q;
            if (x >= 1.0f) x -= 1.0f;
            x -= 0.5f;
            q = pl_floorf((1.0f - 4.0f * (x < 0.0f ? -x : x)) * 7.5f + 0.5f) * (1.0f / 7.5f);
            o = c < 0.4f ? q : (c < 0.55f ? 0.5f * q + 0.4f * (tq < bpw ? 1.0f : -1.0f) : (tq < bpw ? 0.8f : -0.8f));
        }
        if (sub > 0.0f) {
            float s = pl_fsin01(subph);
            o += sub * (sw == 3 ? (s < 0.0f ? -0.7f : 0.7f) : s);
            subph += ii * 0.5f;
            if (subph >= 1.0f) subph -= 1.0f;
        }
        if (nmix > 0.0f) o += nmix * white();
        phase += ii;
        if (phase >= 1.0f) phase -= 1.0f;
        o = pl_ftanh(o * 1.25f);                   /* into the filter warm */
        v3 = o - ic2;
        v1 = a1 * ic1 + a2 * v3;
        v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        y = fmode == 0 ? v2 : (fmode == 1 ? v1 : fmode == 2 ? o - kk * v1 - v2 : o);   /* (3: no filter) */
        if (oatt) {
            oenv += oatkinc;
            if (oenv >= 1.0f) { oenv = 1.0f; oatt = 0; }
        } else if (gate > 0 || sus <= 0.0f) {      /* held: down to the sustain level */
            oenv = sus + (oenv - sus) * ocoef;
        } else {
            oenv *= rcoef;
        }
        if (gate > 0) gate--;
        out[i] = y * oenv * go;
    }
    v->phase = phase; v->ph2 = ph2; v->ph3 = ph3; v->subph = subph; v->inc = inc; v->oenv = oenv; v->oatt = oatt;
    v->xphase = xphase; v->a1 = a1; v->a2 = a2; v->a3 = a3; v->ic1 = ic1 + 1e-20f; v->ic2 = ic2; v->vgate = gate;
    v->drift = drift; v->lfo = lfo; v->mfb = mfb;
    v->ctr = ctr;
    if (e2f && v->vt < 5) { v->e2 = e2; v->e2att = (uint8_t)e2att; }
}

/* ---- an engine voice: Hortator's engines at the step's pitch; length, tone, bend and rate move its knobs */
static int engine_knob(int model, int i, int x)
{
    const hort_knob_t *d = hort_knob(model, i);
    return pl_clampi(x, d->min, d->max);
}
static int engine_nudge(int model, int i, int x, float by)   /* a knob moved by a modifier, switches left alone */
{
    if (by == 0.0f || hort_knob(model, i)->fmt == HF_ENUM) return x;
    return engine_knob(model, i, x + (int)pl_floorf(by + 0.5f));
}
static void engine_trigger(voice_t *v, const patch_t *p, const eng_event_t *e)
{
    int16_t k[HORT_NKNOB];
    float dm = e->decmul < 0.05f ? 0.05f : e->decmul, mr = e->modrate < 0.05f ? 0.05f : e->modrate;
    float nt = pl_clampf(e->pitch, -48.0f, 48.0f), gate = 0.0f;
    int m = p->model, i, vel = 96, ch = voice_slot(v), type = p->vtype;
    float hz = p->vhz, q = p->vq, oct = p->voct, dec;
    for (i = 0; i < HORT_NKNOB; i++) k[i] = p->k[i];
    if (m == HORT_ACID || m == HORT_WTAB) {    /* ACID: TUNE DECAY CUTOF RESO ENVMD ACCNT WAVE GATE; WAVE's gate is 56 */
        gate = SR * 15.0f / fx_tempo * (float)(m == HORT_WTAB ? 56 : p->k[7]) * (1.0f / 64.0f) * dm;   /* GATE 64: one step */
        if (m == HORT_ACID && e->vol > 0.95f) vel = 127;   /* a step at full volume: the accent */
    }
    k[1] = (int16_t)engine_nudge(m, 1, k[1], m == HORT_ACID ? 0.0f : 16.0f * pl_log2f(dm));
    k[2] = (int16_t)engine_nudge(m, 2, k[2], e->tone * 48.0f);
    k[3] = (int16_t)engine_nudge(m, 3, k[3], (e->modamt - 1.0f) * 48.0f);
    k[4] = (int16_t)engine_nudge(m, 4, k[4], 16.0f * pl_log2f(mr));
    dec = env_s(k[1]);
    if (m == HORT_ACID) {                      /* LOW is its own ladder; the other types open it and use ours */
        if (type == 1) type = 0;
        else {
            hz = vcf_hz(k[2]); q = vcf_q(k[3]); oct = (float)k[4] * (4.0f / 127.0f);
            k[2] = 127; k[3] = 0; k[4] = 0;
        }
        oct = type ? oct : 0.0f;
    }
    if (p->vsus > 0.0f) {                      /* sustain: the engine rings on, the envelope after it shapes */
        k[1] = (int16_t)engine_knob(m, 1, 127);
        if (gate > 0.0f) gate = 1.0e6f;
    }
    stage_from = v->active && v->wave == PL_ENGINE && v->emodel == m
                 && (m >= HORT_PLAITS || m == HORT_SKIN || hort_slides(ch, m)) && v->stage && (v->vt >= 5) == (type >= 5)
                 ? (v->vca == 1 || (v->vca == 2 && v->vatt) ? v->venv : 1.0f) : -1.0f;
    hort_fine((int)pl_floorf((nt - pl_floorf(nt + 0.5f)) * 100.0f + 0.5f));      /* (WAVE plays the cents between semitones) */
    hort_trigger(ch, m, k, (int)pl_floorf(nt + 0.5f), vel, (int)pl_minf(gate, 1.0e6f));
    v->wave = PL_ENGINE;
    v->emodel = m;
    v->xidx = e->xfm;                          /* the FM effect: the same ratio over the engine's output */
    v->xphase = 0.0f;
    v->xinc = pl_clampf(180.0f * pl_exp2f(nt * (1.0f / 12.0f)) * 2.76f * INV_SR, 0.0f, 0.45f);
    v->go = e->vol * ENGINE_GAIN;
    stage_start(v, p, e, type, hz, q, oct, p->vatk, dec);
    stage_from = -1.0f;
    voice_out(v, p, e);
}

/* ---- an LXR voice at the step's pitch: length stretches its decay, tone turns CUTOFF, bend and rate two more */
static void lxr_nudge(uint8_t *lx, int type, int i, float by)
{
    const lxr_param_t *d = lxr_param(type, i);
    if (by == 0.0f || d->label[0] == '-' || d->names) return;
    lx[i] = (uint8_t)pl_clampi(lx[i] + (int)pl_floorf(by + 0.5f), d->min, d->max);
}
static void lxr_voice_trigger(voice_t *v, const patch_t *p, const eng_event_t *e)
{
    uint8_t lx[LXR_NPARAM];
    const float dm = e->decmul < 0.05f ? 0.05f : e->decmul, mr = e->modrate < 0.05f ? 0.05f : e->modrate;
    const float nt = pl_clampf(e->pitch, -48.0f, 48.0f);
    const int type = p->model, slot = voice_slot(v);
    int i, pan;
    float fhz, atk, dec;
    for (i = 0; i < LXR_NPARAM; i++) lx[i] = p->lx[i];
    lxr_nudge(lx, type, LXR_P_CUTOFF, e->tone * 48.0f);
    lxr_nudge(lx, type, lxr_bend_param(type), (e->modamt - 1.0f) * 48.0f);
    lxr_nudge(lx, type, lxr_rate_param(type), 16.0f * pl_log2f(mr));
    {   /* its own filter stays the filter; the envelope here moves its cutoff, and does the sustain */
        fhz = lxr_cut_hz(lx[LXR_P_CUTOFF], SR);
        atk = lx[LXR_P_ATTACK] ? env_s(lx[LXR_P_ATTACK]) : 0.0f;
        dec = env_s(lx[p->open ? LXR_P_REPEAT : LXR_P_DECAY]);
        if (p->vsus > 0.0f) {                  /* sustain: the voice rings on, the envelope after it shapes */
            lx[LXR_P_ATTACK] = 0;
            lx[LXR_P_DECAY] = 126;
            if (type == LXR_HAT) lx[LXR_P_REPEAT] = 126;
        }
    }
    lxr_trigger(slot, type, lx, (int)pl_floorf(nt + 0.5f), e->vol > 0.95f ? 127 : 96, dm, p->open);
    v->wave = PL_LXR;
    v->emodel = type;
    v->ctr = 0;
    v->xidx = e->xfm;
    v->xphase = 0.0f;
    v->xinc = pl_clampf(180.0f * pl_exp2f(nt * (1.0f / 12.0f)) * 2.76f * INV_SR, 0.0f, 0.45f);
    v->go = e->vol * LXR_GAIN;
    if (p->vtype >= 5) stage_start(v, p, e, p->vtype, fhz, lxr_res_q(lx[LXR_P_RESO]), p->voct, atk, dec);
    else stage_start(v, p, e, 0, fhz, 1.0f, p->voct, atk, dec);
    voice_out(v, p, e);
    pan = lxr_slot_pan(slot) - 63;               /* the voice's own PAN, on top of the step's and the track's */
    if (pan > 0) v->gl *= 1.0f - pl_minf((float)pan * (1.0f / 63.0f), 1.0f);
    else v->gr *= 1.0f + pl_maxf((float)pan * (1.0f / 63.0f), -1.0f);
}

static void engine_pass(voice_t *v, float *out, int n)
{
    int i, more;
    if (v->wave == PL_LXR && v->lxf && v->stage)
        lxr_set_cutoff(voice_slot(v), pl_clampf(v->vfc * pl_exp2f(v->voct * v->venv + v->e2cut), 0.0007f, 0.44f));
    more = v->wave == PL_LXR ? lxr_render(voice_slot(v), out, n) : hort_render(voice_slot(v), out, n);
    float g = v->go;
    const float fm = v->xidx;
    if (v->wave == PL_LXR) {
        const uint32_t ring = (uint32_t)(int32_t)(SR) * LXR_RING_S;
        v->ctr += (uint32_t)n;
        if (v->ctr > ring) {
            const float f = 1.0f - (float)(int32_t)(v->ctr - ring) * INV_SR * 2.0f;
            if (f <= 0.0f) { g = 0.0f; more = 0; }
            else g *= f;
        }
    }
    if (fm > 0.0f) {
        float ph = v->xphase;
        for (i = 0; i < n; i++) {
            out[i] *= g * (1.0f + fm * pl_fsin01(ph));
            ph = pl_wrap01(ph + v->xinc);
        }
        v->xphase = ph;
    } else {
        for (i = 0; i < n; i++) out[i] *= g;
    }
    if (!more) v->active = 0;
}

static void voice_post(voice_t *v, float *out, int n);
static void voice_core(voice_t *v, float *out, int n)
{
    const int oscon = v->go > 0.0f, noiseon = v->gn > 0.0f;
    int i;
    if (v->wave == PL_ENGINE || v->wave == PL_LXR) {
        engine_pass(v, out, n);
        voice_post(v, out, n);
        return;
    }
    if (v->wave == PL_SYNTH) {
        switch (v->sw) {                         /* the wave a constant: each case its own tight loop */
        case 0: synth_pass(v, out, n, 0); break;
        case 1: synth_pass(v, out, n, 1); break;
        case 2: synth_pass(v, out, n, 2); break;
        default: synth_pass(v, out, n, 3); break;
        }
        voice_post(v, out, n);
        if (!v->oatt && v->oenv * v->go < VOICE_OFF) v->active = 0;
        return;
    }
    if (oscon) {
        switch (v->mmode * 3 + v->wave) {      /* constants: each case is its own tight loop */
        case 0: osc_pass(v, out, n, 0, 0); break;
        case 1: osc_pass(v, out, n, 0, 1); break;
        case 2: osc_pass(v, out, n, 0, 2); break;
        case 3: osc_pass(v, out, n, 1, 0); break;
        case 4: osc_pass(v, out, n, 1, 1); break;
        case 5: osc_pass(v, out, n, 1, 2); break;
        case 6: osc_pass(v, out, n, 2, 0); break;
        case 7: osc_pass(v, out, n, 2, 1); break;
        default: osc_pass(v, out, n, 2, 2); break;
        }
    } else {
        v->ctr += (uint32_t)n;
    }
    if (noiseon) {
        switch (v->fmode * 2 + oscon) {
        case 0: noise_pass(v, out, n, 0, 0); break;
        case 1: noise_pass(v, out, n, 0, 1); break;
        case 2: noise_pass(v, out, n, 1, 0); break;
        case 3: noise_pass(v, out, n, 1, 1); break;
        case 4: noise_pass(v, out, n, 2, 0); break;
        default: noise_pass(v, out, n, 2, 1); break;
        }
    } else if (!oscon) {
        for (i = 0; i < n; i++) out[i] = 0.0f;
    }
    voice_post(v, out, n);
    if (noiseon && !v->natt && v->clapn == 0 && v->nenv * v->gn < VOICE_OFF) v->gn = 0.0f;
    if (oscon && !v->oatt && v->oenv * v->go < VOICE_OFF) v->go = 0.0f;
    if (!v->oatt && !v->natt && v->clapn == 0 && v->oenv * v->go < VOICE_OFF && v->nenv * v->gn < VOICE_OFF)
        v->active = 0;
}

static void voice_post(voice_t *v, float *out, int n)   /* drive */
{
    int i;
    if (v->drive > 0.0f) {
        const float drive = v->drive, comp = v->comp;
        for (i = 0; i < n; i++) out[i] = pl_ftanh(out[i] * drive) * comp;
    }
}


/* slide for every source that has no glide of its own: the voice is rendered into a short line and read from it
 * faster or slower, so its pitch (and with it its own envelope, for that moment) comes in from the last note's */
#define GL 16
static void slide_core(voice_t *v, float *out, int n)
{
    float x[4 * GL + 4];
    while (n > 0) {
        const int m = n < GL ? n : GL;
        const float r = pl_exp2f(pl_clampf(v->gst + v->e2semi, -24.0f, 24.0f) * (1.0f / 12.0f));   /* 1/4 .. 4 */
        const float end = v->gat + r * (float)m;
        const int c = (int)end;                                     /* new samples needed */
        float at = v->gat;
        int i, done = 0;
        x[0] = v->g0; x[1] = v->g1;
        while (done < c) {
            const int k = c - done < 32 ? c - done : 32;
            if (v->active) voice_core(v, x + 2 + done, k);
            else for (i = 0; i < k; i++) x[2 + done + i] = 0.0f;
            done += k;
        }
        for (i = 0; i < m; i++, at += r) {
            const int j = (int)at;
            out[i] = x[j] + (x[j + 1] - x[j]) * (at - (float)j);
        }
        v->g0 = x[c]; v->g1 = x[c + 1];
        v->gat = end - (float)c;
        v->gst *= v->gk;
        if (pl_absf(v->gst) < 0.02f) { v->gst = 0.0f; v->gat *= 0.8f; }   /* there: onto the samples */
        out += m;
        n -= m;
    }
}

/* envelope 2 for this note */
static void e2_start(voice_t *v, const patch_t *p, const eng_event_t *e)
{
    const float mr = e->modrate < 0.05f ? 0.05f : e->modrate;
    v->e2dest = p->e2dest;
    v->e2cut = v->e2res = v->e2semi = v->e2now = 0.0f;
    v->e2gain = 1.0f;
    if (!v->e2dest) return;
    v->e2att = p->e2atk > 0.0005f;
    v->e2 = v->e2att ? 0.0f : 1.0f;
    v->e2inc = v->e2att ? 1.0f / (p->e2atk * SR) : 0.0f;
    v->e2coef = pl_t60coef(p->e2dec * mr, SR);
    v->e2dep = pl_clampf(p->e2dep * e->modamt, -1.0f, 1.0f);
    v->e2knob = p->e2knob;
    if (v->e2dest == E2_COLOR) v->e2base = v->color;
    else if (v->e2dest == E2_SUB) v->e2base = v->sub;
    else if (v->e2dest == E2_MODAMT) v->e2base = v->mamt;
    else if (v->e2dest == E2_MODRATE) v->e2base = v->mmode == 0 ? v->mcoef : v->mmode == 1 ? v->minc : v->mlpcoef;
    else if (v->e2dest == E2_KNOB) { if (p->wave == PL_ENGINE) v->e2base = (float)hort_knob_now(voice_slot(v), v->e2knob); }
    else if (p->wave != PL_SYNTH && p->wave != PL_ENGINE && p->wave != PL_LXR) {    /* a classic drum: what it moves, as it was */
        v->e2base = v->gn;
        v->f2fc = p->nfreq * INV_SR;
        v->f2k = 1.0f / (p->nq < 0.5f ? 0.5f : p->nq);
    } else if (p->wave == PL_SYNTH) v->e2base = v->nmix;
    else if (p->wave == PL_LXR) v->e2base = lxr_reso(voice_slot(v));
}
/* what it adds over the next n samples (the synth's filter does its own, sample by sample) */
static void e2_run(voice_t *v, int n)
{
    float x;
    if (v->wave == PL_SYNTH && v->vt < 5 && (v->e2dest == E2_CUT1 || v->e2dest == E2_RES1)) return;
    x = v->e2 * v->e2dep;
    if (v->e2att) { v->e2 += v->e2inc * (float)n; if (v->e2 >= 1.0f) { v->e2 = 1.0f; v->e2att = 0; } }
    else v->e2 *= pl_powf(v->e2coef, (float)n);
    v->e2now = x;
    switch (v->e2dest) {
    case E2_CUT1: v->e2cut = x * 6.0f; break;
    case E2_RES1:
        v->e2res = x;
        if (v->wave == PL_LXR && !v->vt) lxr_set_reso(voice_slot(v), v->e2base + x);     /* (the drum's own filter) */
        break;
    case E2_PITCH: v->e2semi = x * 24.0f; break;
    case E2_NOISE:
        if (v->wave == PL_SYNTH) v->nmix = pl_clampf(v->e2base + x * 0.7f, 0.0f, 1.0f);
        else if (v->wave < PL_SYNTH) v->gn = v->e2base * pl_clampf(1.0f + x, 0.0f, 2.0f);
        break;
    case E2_CUT2: case E2_RES2:
        if (v->wave < PL_SYNTH) {                  /* a drum's second filter is on its noise */
            const float fc = pl_clampf(v->f2fc * pl_exp2f(v->e2dest == E2_CUT2 ? x * 6.0f : 0.0f), 0.0007f, 0.42f);
            const float k = v->e2dest == E2_RES2 ? 2.0f * pl_exp2f(-4.585f * pl_clampf(pl_log2f(2.0f / v->f2k) * (1.0f / 4.585f) + x, 0.0f, 1.0f)) : v->f2k;
            const float g = pl_tanf(PL_PI * fc);
            v->k = k;
            v->a1 = 1.0f / (1.0f + g * (g + k));
            v->a2 = g * v->a1;
            v->a3 = g * v->a2;
        }
        break;
    case E2_TIMBRE: case E2_HARM: case E2_MORPH:
        if (v->wave == PL_ENGINE && v->emodel >= HORT_PLAITS && v->emodel < HORT_WTAB)
            plts_mod(voice_slot(v), v->e2dest == E2_HARM ? 2 : v->e2dest == E2_TIMBRE ? 3 : 4, x);
        break;
    case E2_KNOB:
        if (v->wave == PL_ENGINE) hort_mod(voice_slot(v), v->e2knob, (int)v->e2base, x);
        else if (v->wave == PL_LXR && v->e2knob < LXR_NPARAM) lxr_mod_live(voice_slot(v), v->e2knob, x);
        break;
    case E2_COLOR: if (v->wave == PL_SYNTH) v->color = pl_clampf(v->e2base + x, 0.0f, 1.0f); break;
    case E2_SUB: if (v->wave == PL_SYNTH) v->sub = pl_clampf(v->e2base + x, 0.0f, 1.0f); break;
    case E2_MODAMT:                                  /* (a sweep's is in semitones, the others' 0..1) */
        if (v->wave < PL_SYNTH) v->mamt = pl_maxf(v->e2base + x * (v->mmode == 0 ? 48.0f : 1.0f), 0.0f);
        break;
    case E2_MODRATE:
        if (v->wave >= PL_SYNTH) break;
        if (v->mmode == 0) v->mcoef = pl_powf(v->e2base, pl_exp2f(x * 3.0f));
        else if (v->mmode == 1) v->minc = pl_minf(v->e2base * pl_exp2f(x * 3.0f), 0.45f);
        else v->mlpcoef = pl_clampf(v->e2base * pl_exp2f(x * 3.0f), 0.0f, 1.0f);
        break;
    default: break;
    }
}

static void voice_render(voice_t *v, float *L, float *R, float *vtmp, int n)
{
    float gl = v->gl, gr = v->gr;
    int i;
    if (v->fadestep > 0.0f) {                      /* a tail fades out within FADE_S: only those samples are made (the rest were x 0) */
        const int need = (int)(v->fade / v->fadestep) + 1;
        if (need < n && v->wave != PL_LXR) n = need;   /* (an LXR tail's last samples came out a little different when cut short: it keeps its length) */
    }
    if (v->e2dest) e2_run(v, n);
    if (v->gon || (v->e2dest == E2_PITCH && v->wave != PL_SYNTH)) slide_core(v, vtmp, n);
    else voice_core(v, vtmp, n);
    if (v->stage) stage_run(v, vtmp, n);
    if (v->e2dest == E2_LEVEL) {                   /* (from the last block's gain to this one's: no zipper) */
        const float to = pl_clampf(1.0f + v->e2now, 0.0f, 2.0f), step = (to - v->e2gain) / (float)n;
        float g = v->e2gain;
        for (i = 0; i < n; i++, g += step) vtmp[i] *= g;
        v->e2gain = to;
    } else if (v->e2dest == E2_DRIVE) {
        const float a = pl_clampf(v->e2now, 0.0f, 1.0f);
        for (i = 0; i < n; i++) vtmp[i] += a * (0.6f * pl_ftanh(vtmp[i] * 6.0f) - vtmp[i]);
    } else if (v->e2dest == E2_PAN) {
        gl *= pl_clampf(1.0f - v->e2now, 0.0f, 1.0f);
        gr *= pl_clampf(1.0f + v->e2now, 0.0f, 1.0f);
    }
    if (v->dc) { v->dco = v->last - vtmp[0]; v->dc = 0; }
    if (v->dco != 0.0f) {                          /* (about 3 ms) */
        float d = v->dco;
        for (i = 0; i < n; i++, d *= 0.992f) vtmp[i] += d;
        v->dco = pl_absf(d) < 1e-5f ? 0.0f : d;
    }
    v->last = vtmp[n - 1];
    if (v->fadestep > 0.0f) {                      /* a tail: ramps down, then it is done */
        float f = v->fade, fs = v->fadestep;
        for (i = 0; i < n; i++) {
            float y = vtmp[i] * f;
            L[i] += y * gl;
            R[i] += y * gr;
            f -= fs;
            if (f <= 0.0f) { f = 0.0f; fs = 0.0f; }
        }
        v->fade = f;
        if (f <= 0.0f) v->active = 0;
        return;
    }
    for (i = 0; i < n; i++) {
        L[i] += vtmp[i] * gl;
        R[i] += vtmp[i] * gr;
    }
}

/* ------------------------------------------------------------ master state */

static volatile int fx_mask;
static volatile float fx_filter, fx_crush = 0.18f, fx_tape_sec = 0.6f, fx_fuzz = 0.5f;
static volatile int fx_rev_div = 4, fx_swp_div = 8;
static volatile float fx_echo_div = 3.0f;          /* the echo: in 16ths, or minus its free time in ms */
static volatile float fx_spew_fb = 0.9f;          /* spew: loop feedback, past 1 it sings by itself */
static volatile float fx_ring_hz = 220.0f, fx_step = 5512.5f;
static volatile uint32_t fx_anchor;
static volatile int cap_on, sync_on;
static volatile float sync_level = -0.95f;         /* the pulse goes down (the Pocket Operators count that edge) */
static volatile float mx_vol = 1.0f, mx_comp, mx_drive, mx_verb, mx_master = 1.0f;
static volatile float rv_lv = 1.0f;              /* how much of the tracks' sends reaches the reverb */
static float rv_lv_sm = 1.0f;                    /* ... as applied, gliding there */
static volatile uint8_t master_split;   /* 1: the platform applies the MASTER pot itself (the USB feed stays at full level) */

/* meters */
static volatile float mt_cin, mt_out, mt_gr, mt_heat, mt_verb, mt_load, mt_busy, mt_span;
static volatile int mt_over;

static float duck = 1.0f;
static float cr_l, cr_r;
static int cr_ctr;
static float filt_sm;
static float fic1l, fic2l, fic1r, fic2r;
static int fmode_was PL_POOL;                      /* the filter's mode in the block before */
static float fz_m, rg_m, rg_c = 1.0f, rg_s;
static float fz_a PL_POOL;                         /* the fuzz amount now (an LFO moves it: glides) */
static float master_sm = 1.0f;

static float kl[BLK], kr[BLK], ml[BLK], mr[BLK];
/* the track mixer (1.3): each track's level, pan, drive, reverb and delay send, set from the song; the send bus feeds
 * the reverb when a send is below full (the tracks after the kick ducked by the kick's duck, per segment: RAM) */
static volatile uint8_t tk_gain[ENG_NCH] = {255, 255, 255, 255, 255, 255, 255}, tk_drv[ENG_NCH];   /* bytes, not floats: RAM */
static volatile uint8_t tk_send[ENG_NCH] = {255, 255, 255, 255, 255, 255, 255};
static volatile int8_t tk_pan[ENG_NCH];                    /* -127..127 */
static volatile float tk_pk[ENG_NCH];
static float tk_gl[ENG_NCH] PL_POOL, tk_gr[ENG_NCH] PL_POOL;   /* the gains now: glide to the set ones (no clicks) */
/* stereo width and Stereoize, per track and (the last) for the master: the side signal's gain (0 = mono), and a
 * decorrelated copy of the mid put into the side, above ~400 Hz (the bass stays in the middle). Like iZotope's Imager,
 * the new width is only in the side, so the sum to mono does not change. Bytes: width - 100, and 0..100 */
typedef struct { float ap[4], hp, w, z, pl, pr, ql, qr, gd; } sfx_t;   /* (pl..qr: the left and right power before and after Stereoize; gd: the balance fix) */
static volatile int8_t tk_wd[ENG_NCH + 1] PL_POOL;
static volatile uint8_t tk_sz[ENG_NCH + 1] PL_POOL;
static sfx_t sfx[ENG_NCH + 1] PL_POOL;
static void stereo_fx(float *l, float *r, int n, sfx_t *s, float tw, float tz)
{
    static const float AP_A[4] = {0.35f, 0.65f, 0.85f, 0.94f};      /* corners at ~3.4k, 1.5k, 570 and 220 Hz */
    int i, q;
    if (tw == 1.0f && tz == 0.0f && s->z < 0.001f && pl_absf(s->w - 1.0f) < 0.001f) {   /* neutral: nothing */
        pl_memset(s, 0, sizeof *s);
        s->w = 1.0f;
        return;
    }
    const float gl = 1.0f + s->gd, gr = 1.0f / gl;                  /* (the balance, set at the end of the last block) */
    float sum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    for (i = 0; i < n; i++) {
        const float m = (l[i] + r[i]) * 0.5f;
        float sd = (l[i] - r[i]) * 0.5f, x = m, inj, ol, orr;
        s->w += (tw - s->w) * 0.004f;                               /* (about 6 ms: no zipper) */
        s->z += (tz - s->z) * 0.004f;
        for (q = 0; q < 4; q++) { const float v = x - AP_A[q] * s->ap[q]; x = AP_A[q] * v + s->ap[q]; s->ap[q] = v; }
        s->hp += (x - s->hp) * 0.057f;
        sd *= s->w;
        inj = s->z * (x - s->hp) * s->w;
        ol = m + sd + inj;
        orr = m - sd - inj;
        sum[0] += (m + sd) * (m + sd); sum[1] += (m - sd) * (m - sd);   /* (what it was, then what it became) */
        sum[2] += ol * ol; sum[3] += orr * orr;
        l[i] = ol * gl;
        r[i] = orr * gr;
    }
    /* The decorrelated copy is added to the left and taken from the right, and it is not alike the mid in every band, so
     * the sum leans to one side. Over about a second and a half the left and right power are compared before and after, and
     * the difference taken out (a gain up on one side, down on the other), so the image stays where it was. */
    {
        const float k = (float)n * INV_SR * 0.7f, k1 = k > 1.0f ? 1.0f : k, inv = 1.0f / (float)n;
        float g, tg;
        s->pl += (sum[0] * inv - s->pl) * k1; s->pr += (sum[1] * inv - s->pr) * k1;
        s->ql += (sum[2] * inv - s->ql) * k1; s->qr += (sum[3] * inv - s->qr) * k1;
        g = (s->pl * s->qr + 1e-12f) / (s->pr * s->ql + 1e-12f);
        tg = tz > 0.001f ? pl_powf(g < 0.25f ? 0.25f : g > 4.0f ? 4.0f : g, 0.19f) - 1.0f : 0.0f;
        s->gd += (tg - s->gd) * 0.25f;
    }
}
/* Bass mono on the master: the side signal goes through a Linkwitz-Riley 4th order high-pass (two Butterworth biquads), so
 * what is below the crossover is the same in both channels and the mid is untouched (the sum to mono does not change). */
typedef struct { float z[4], w; } bm_t;
static bm_t bm PL_POOL;
static volatile float bm_b0 PL_POOL, bm_a1 PL_POOL, bm_a2 PL_POOL;
static volatile uint8_t bm_on PL_POOL;
void eng_set_bassmono(float hz)
{
    if (hz < 20.0f) { bm_on = 0; return; }
    {
        const float u = hz * INV_SR, s = pl_fsin01(u), c = pl_fsin01(u + 0.25f);   /* sin and cos of w0 */
        const float al = s * 0.70710678f, a0 = 1.0f + al;                          /* Q = 1/sqrt 2 */
        bm_b0 = (1.0f + c) * 0.5f / a0;
        bm_a1 = -2.0f * c / a0;
        bm_a2 = (1.0f - al) / a0;
        bm_on = 1;
    }
}
static void bass_mono(float *l, float *r, int n)
{
    const float b0 = bm_b0, b1 = -2.0f * bm_b0, a1 = bm_a1, a2 = bm_a2, tg = bm_on ? 1.0f : 0.0f;
    int i;
    if (!bm_on && bm.w < 0.001f) { pl_memset(&bm, 0, sizeof bm); return; }
    for (i = 0; i < n; i++) {
        const float m = (l[i] + r[i]) * 0.5f, sd = (l[i] - r[i]) * 0.5f;
        float y = b0 * sd + bm.z[0];
        bm.z[0] = b1 * sd - a1 * y + bm.z[1];
        bm.z[1] = b0 * sd - a2 * y;
        {
            const float x = y;
            y = b0 * x + bm.z[2];
            bm.z[2] = b1 * x - a1 * y + bm.z[3];
            bm.z[3] = b0 * x - a2 * y;
        }
        bm.w += (tg - bm.w) * 0.004f;                               /* (about 6 ms: no click) */
        {
            const float s2 = sd + bm.w * (y - sd);
            l[i] = m + s2;
            r[i] = m - s2;
        }
    }
}
static float vk[BLK];
static volatile uint8_t tk_dly[ENG_NCH] PL_POOL;           /* the delay sends: into the echo's line */
static float dk_bus[BLK] PL_POOL;
static float ch_bus[BLK] PL_POOL, ph_bus[BLK] PL_POOL;   /* the sounds' sends to the chorus and the phaser */
static int ch_live PL_POOL, ph_live PL_POOL;            /* samples to run on after the last send (the tails) */

/* the stems (USB STEMS): each track's voices on their own, mono, before the bus (duck, effects, master), for one
 * eng_render call of up to STEM_N frames. Only while asked for: the voices then go through a scratch pair first. */
#define STEM_N 128  /* one FM-1 half; the host sim renders in pieces of 128 too */
static float stem_m[ENG_NTRK][STEM_N] PL_POOL;
static volatile int stems_on;
static int stem_off;
void eng_set_stems(int on) { stems_on = on != 0; }
const float *eng_stem(int c) { return stem_m[eng_trk(c < 0 ? 0 : c)]; }

/* sync pulses: their own lane, never delayed by notes */
#define CKQ 32
static uint32_t ck_time[CKQ];
static volatile uint32_t ck_write, ck_read;
static int clk_at = -1, clk_left;

/* MIDI clock out (2.0): start and the 24 ticks a beat, scheduled ahead like the notes, sent from here when their
 * block comes (plat_midi_rt: USB and Bluetooth); a stop drops what is still queued and sends stop at once */
#define MRQ 32
static uint32_t mr_time[MRQ] PL_POOL;
static uint8_t mr_st[MRQ] PL_POOL;
static volatile uint32_t mr_write PL_POOL, mr_read PL_POOL;   /* (RAM is short: the pool, the same SRAM) */
static volatile uint8_t mr_stop PL_POOL;
void plat_midi_rt(uint8_t st);
#define CLKLEN_S 0.010f                            /* 10 ms: survives the jack's coupling caps */

/* ---- echo: one mono line, ping-pong taps at d (left) and 2d (right) */
#define ECN 40000                                  /* 0.9 s at 44.1 kHz, 16 bit (80 KB) */
static int16_t ec_buf[ECN] PL_POOL;
static uint32_t ec_w, ec_quiet = ECN * 2u;
static float ec_lp;
#define EC_SCALE 8000.0f
static uint32_t ec_d PL_POOL, ec_o PL_POOL;          /* the delay now, and the one fading out */
static float ec_x PL_POOL;                           /* the fade: 0..1 (1: none) */
/* the DELAY and REVERB pages (eng_set_space; set at init, the pool is not) */
static volatile float ec_fb PL_POOL, ec_tc PL_POOL;  /* the echo: feedback, its loop low-pass */
static volatile float ec_hc PL_POOL, rv_hc PL_POOL;  /* Tone right of the middle: a high-pass in each loop (0: off) */
static float ec_hz;
static volatile float ec_lv PL_POOL;                 /* how much of the tracks' sends reaches the delay */
static volatile float rv_rt PL_POOL, rv_tone PL_POOL; /* the reverb: RT60 in s (0: with the amount), damping +- */
#define EC_MONO 0.45f   /* a long time (no room for the right tap): the repeat on both sides, each from one
                        * line. As loud as the ping-pong (2.0.0: about 5 dB louder above 3/16 at 120 BPM) */
#define EC_RD(w, dd) ((float)ec_buf[(w) >= (dd) ? (w) - (dd) : (w) + ECN - (dd)] * (1.0f / EC_SCALE))

/* ---- spew (1.1, in the spirit of Dedalus): a short feedback delay at half rate, 16 bit, with a dark
 * band-limited loop and a soft clip inside. Every hit rolls a new loop length, 5 to 15 ms; the knob
 * pushes the feedback past 100 %, the loop then howls and the clip keeps it bounded. Above ~90 % a slow
 * wow bends the repeats. Costs nothing while off and quiet. */
#define SPN 2048                                   /* 93 ms at 22 kHz (4 KB) */
static int16_t sp_buf[SPN] PL_RAMBUF;           /* (in the RAM code area, which is not zeroed at start: eng_init clears it) */
static uint32_t sp_w, sp_quiet = SPN * 2u, sp_rng = 0x9E3779B9u;
static float sp_lp, sp_hp, sp_acc, sp_pv, sp_ov, sp_send, sp_fb, sp_c = 1.0f, sp_s;
static float sp_dl = 220.0f, sp_dt = 220.0f;
static int sp_ph;
static volatile int sp_hit;

/* ---- capture of the finished mix for tape stop and reverse: stereo, 16 bit */
#ifndef PL_CAPN
#define PL_CAPN 19200                              /* 0.435 s at 44.1 kHz (77 KB; the comb lines, the engines' state and the seven
                                                    * voices took the rest): a longer tape brake or reverse stops there */
#endif
#define CAPS 8000.0f
static int16_t cap[PL_CAPN * 2] PL_POOL;
static uint32_t cap_w, cap_count;
static int tape_on, rev_on, last_mode;
static float tape_lag, tape_el, fx_mix;
static uint32_t rev_anchor, rev_k;

static inline int16_t to_cap(float x)
{
    float v = x * CAPS;
    if (v > 32767.0f) v = 32767.0f;
    if (v < -32768.0f) v = -32768.0f;
    return (int16_t)v;
}
static inline float cap_at(uint32_t i, int side) { return (float)cap[(i % PL_CAPN) * 2u + (uint32_t)side]; }

/* lag samples behind the newest captured one (cw - 1), Hermite between its neighbours */
static inline float cap_read_back(uint32_t cw, int side, float lag)
{
    uint32_t whole = pl_f2u(lag), i0 = cw - 1u - whole;
    float f = lag - (float)whole;
    float xm1 = cap_at(i0 + 1u, side), x0 = cap_at(i0, side), x1 = cap_at(i0 - 1u, side), x2 = cap_at(i0 - 2u, side);
    float c1 = 0.5f * (x1 - xm1), c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return (((c3 * f + c2) * f + c1) * f + x0) * (1.0f / CAPS);
}

/* ---- reverb: a 4-line FDN at half rate, stereo out */
#define RV_N 4
static const int rv_len[RV_N] = {1031, 1327, 1523, 1801};       /* at 22.05 kHz: 47 .. 82 ms */
#define RV_TOTAL (1031 + 1327 + 1523 + 1801)
static const uint16_t rv_off[RV_N] = {0, 1031, 1031 + 1327, 1031 + 1327 + 1523};   /* one buffer, each line its own length */
static int16_t rv_buf[RV_TOTAL] PL_POOL;        /* 16 bit, x RV_SCALE: 11 KB */
#define rv_line(j) (rv_buf + rv_off[j])
#define RV_SCALE 16384.0f
static int rv_pos[RV_N];
static float rv_lp[RV_N], rv_g[RV_N], rv_hz[RV_N];
#define AP1 142
#define AP2 107
static float rv_ap1[AP1], rv_ap2[AP2];
static int rv_p1, rv_p2;
static float rv_sm, rv_hp, rv_hpx, rv_acc, rv_l0, rv_r0, rv_l1, rv_r1, rv_decay_for = -1.0f;
static int rv_tick;

static float rv_rt_for PL_POOL;
/* SPACE (a negative amount): the same lines at a quarter of the rate */
static float rv_mph[RV_N] PL_POOL;                 /* the lines' slow wobble */
static int rv_space_for PL_POOL;                   /* (0 ROOM, 1 SPACE; the decay is set again on any change) */
static int rv_mode PL_POOL;                        /* the mode the lines hold now (1 + space; 0 empty): a change clears them */
static float rv_lpi PL_POOL;                       /* the input's low-pass before the quarter rate */
static float rv_h2 PL_POOL, rv_h2x PL_POOL;        /* the low cut's second pole */
static void rv_set_decay(float amt, int space)     /* RT60: set on the REVERB page, else ROOM 0.4 .. 3.4 s, SPACE 3 .. 25 s with the amount */
{
    const float set = rv_rt;
    float rt = set > 0.0f ? set : space ? 3.0f + amt * amt * 22.0f : 0.4f + amt * amt * 3.0f, sr2 = SR * (space ? 0.25f : 0.5f);
    int i;
    for (i = 0; i < RV_N; i++)                     /* g = 10^(-3 len / (rt sr)) */
        rv_g[i] = pl_exp2f(-3.0f * 3.3219281f * (float)rv_len[i] / (rt * sr2));
    rv_decay_for = amt;
    rv_rt_for = set;
    rv_space_for = space;
}

static inline float allpass(float *buf, int *pos, int len, float x, float g)
{
    float b = buf[*pos];
    float y = b - g * x;
    buf[*pos] = x + g * y + 1e-20f;
    if (++*pos >= len) *pos = 0;
    return y;
}

/* compressor */
static float c_env, c_gain = 1.0f, c_target = 1.0f;       /* c_env: mean square; c_gain, c_target: the reduction */
static float c_grdb;                                        /* ... and it in dB, as it is smoothed */
static volatile float mx_catk = 1.0f, mx_crel = 8.0f, mx_cgain;
#define COMP_CEIL 3.0f   /* 0 dB as it leaves: the bus level the output's soft clip takes to full scale */
/* the limiter sees true peaks: what the wave reaches between samples too, 4x by interpolation. It looks TL_LA samples
 * ahead, so its gain is down before a peak arrives (the output is TL_LA + 3 samples late: 0.8 ms). One gain for both
 * sides */
#define TL_LA 32
#define TL_AIM (0.891f * COMP_CEIL)                     /* -1 dB: what the 4x look still misses between */
#define TL_N 64                                             /* the delay: a power of 2 above TL_LA + 3 */
static float tl_l[TL_N] PL_POOL, tl_r[TL_N] PL_POOL, tl_need[TL_LA + 1] PL_POOL;
static float tl_box[TL_LA], tl_hold = 1.0f, tl_env = 1.0f, tl_sum = TL_LA;
static uint8_t tl_w, tl_ni, tl_age, tl_bi, tl_ready;
static void tl_reset(void)
{
    int i;
    for (i = 0; i <= TL_LA; i++) tl_need[i] = 1.0f;
    for (i = 0; i < TL_LA; i++) tl_box[i] = 1.0f;
    pl_memset(tl_l, 0, sizeof tl_l); pl_memset(tl_r, 0, sizeof tl_r);
    tl_hold = tl_env = 1.0f; tl_sum = (float)TL_LA; tl_w = tl_ni = tl_age = tl_bi = 0; tl_ready = 1;
}
/* the highest |wave| from the sample 4 back to the one 3 back, from the 8 around them */
static float tl_peak(const float *b, int w)
{
    static const float H[3][8] = {
        {-0.012372f, 0.050026f, -0.147928f, 0.893631f, 0.280050f, -0.086318f, 0.026931f, -0.004021f},
        {-0.010634f, 0.052582f, -0.159080f, 0.617131f, 0.617131f, -0.159080f, 0.052582f, -0.010634f},
        {-0.004021f, 0.026931f, -0.086318f, 0.280050f, 0.893631f, -0.147928f, 0.050026f, -0.012372f}};
    float x[8], top;
    int i, p;
    for (i = 0; i < 8; i++) x[i] = b[(w - 7 + i) & (TL_N - 1)];
    top = pl_maxf(pl_absf(x[3]), pl_absf(x[4]));
    if (top < 0.5f * COMP_CEIL) return top;                 /* (nowhere near: no need to look between) */
    for (p = 0; p < 3; p++) {
        float y = 0.0f;
        for (i = 0; i < 8; i++) y += H[p][i] * x[i];
        top = pl_maxf(top, pl_absf(y));
    }
    return top;
}
/* one sample in, the one TL_LA + 3 back out, limited; returns the limiter's gain */
static inline float tl_step(float *l, float *r, float k_rel)
{
    const int w = tl_w;
    float p, need, g;
    int i;
    tl_l[w] = *l; tl_r[w] = *r;
    p = pl_maxf(tl_peak(tl_l, w), tl_peak(tl_r, w));
    need = p > TL_AIM ? TL_AIM / p : 1.0f;
    /* the lowest need of the last TL_LA + 1: looked for again only when it leaves them */
    tl_need[tl_ni] = need;
    if (++tl_ni > TL_LA) tl_ni = 0;
    if (need <= tl_hold) { tl_hold = need; tl_age = 0; }
    else if (++tl_age > TL_LA) {
        int at = tl_ni;                                     /* (the oldest) */
        tl_hold = 2.0f;
        for (i = 0; i <= TL_LA; i++) {
            if (tl_need[at] <= tl_hold) { tl_hold = tl_need[at]; tl_age = (uint8_t)(TL_LA - i); }
            if (++at > TL_LA) at = 0;
        }
    }
    tl_env += (1.0f - tl_env) * k_rel;                      /* lets go; down at once, then ... */
    if (tl_hold < tl_env) tl_env = tl_hold;
    tl_sum += tl_env - tl_box[tl_bi];                       /* ... eased over TL_LA */
    tl_box[tl_bi] = tl_env;
    if (++tl_bi >= TL_LA) {
        tl_bi = 0;
        for (tl_sum = 0.0f, i = 0; i < TL_LA; i++) tl_sum += tl_box[i];   /* (no drift) */
    }
    g = tl_sum * (1.0f / TL_LA);
    *l = tl_l[(w - (TL_LA + 3)) & (TL_N - 1)] * g;
    *r = tl_r[(w - (TL_LA + 3)) & (TL_N - 1)] * g;
    tl_w = (uint8_t)((w + 1) & (TL_N - 1));
    return g;
}
static float c_sd PL_POOL, c_ss PL_POOL, c_rat = 1.0f;           /* the compressor hears the drums: their share of the mix (2.2) */
typedef struct { float x, g, l1, l2, p, q; } drv_t;   /* one side: the last input, its antiderivative, the lift, the bass */
static drv_t dr_st[2] PL_POOL;
static float c_hl PL_POOL, c_hxl PL_POOL, c_hr PL_POOL, c_hxr PL_POOL;          /* compressor: its ears' low cut */
/* the antiderivative of pl_ftanh: x^2/18 + 4/3 ln(1 + x^2/3) inside +-3, |x| + c beyond (continuous, as is
 * its slope); the drive takes the slope between two samples of it, which keeps its overtones from folding */
static inline float drive_G(float x)
{
    float ax = pl_absf(x), x2;
    if (ax >= 3.0f) return ax - 0.65160977f;
    x2 = x * x;
    return x2 * (1.0f / 18.0f) + 0.92419624f * pl_log2f(1.0f + x2 * (1.0f / 3.0f));   /* 4/3 ln 2 */
}

/* the safety net (1.1): should a value ever turn into NaN or infinity (an unstable filter), every state
 * that feeds back is cleared, so the engine heals within one block instead of staying silent */
static inline int not_finite(float x)
{
    union { float f; uint32_t i; } u;
    u.f = x;
    return (u.i & 0x7F800000u) == 0x7F800000u;
}
static void panic_reset(void)
{
    pl_memset(voices, 0, sizeof voices);
    pl_memset(tails, 0, sizeof tails);
    pl_memset(sfx, 0, sizeof sfx);
    pl_memset(&bm, 0, sizeof bm);
    hort_reset();
    lxr_reset();
    fz_m = rg_m = rg_s = 0.0f; rg_c = 1.0f;
    pl_memset(ec_buf, 0, sizeof ec_buf); ec_lp = ec_hz = 0.0f;
    pl_memset(sp_buf, 0, sizeof sp_buf);
    sp_lp = sp_hp = sp_acc = sp_pv = sp_ov = sp_send = sp_fb = sp_s = 0.0f; sp_c = 1.0f; sp_ph = 0;
    pl_memset(cap, 0, sizeof cap);
    tape_lag = tape_el = fx_mix = 0.0f;
    duck = 1.0f; cr_l = cr_r = 0.0f; filt_sm = 0.0f;
    fic1l = fic2l = fic1r = fic2r = 0.0f;
    pl_memset(rv_buf, 0, sizeof rv_buf); pl_memset(rv_ap1, 0, sizeof rv_ap1); pl_memset(rv_ap2, 0, sizeof rv_ap2);
    pl_memset(rv_lp, 0, sizeof rv_lp); pl_memset(rv_hz, 0, sizeof rv_hz);
    rv_sm = rv_hp = rv_hpx = rv_acc = rv_l0 = rv_r0 = rv_l1 = rv_r1 = 0.0f;
    c_env = c_grdb = 0.0f; c_gain = c_target = 1.0f;
    tl_reset();
    /* one NaN left in any of these would be back in the next block, for good */
    rv_lpi = rv_h2 = rv_h2x = 0.0f; rv_mode = 0;
    c_hl = c_hxl = c_hr = c_hxr = 0.0f;
    pl_memset(tk_gl, 0, sizeof tk_gl); pl_memset(tk_gr, 0, sizeof tk_gr);
}

/* ------------------------------------------------------------ morph and tone */

void eng_preview(float *p, uint8_t *x, int code, float v)
{
    patch_t a, o;
    int i;
    make_patch(&a, 0, p, x);
    o = a;
    value_mod(&o, code, v);
#define PUT(f, at) do { if (o.f != a.f) p[at] = (float)o.f; } while (0)
    if (o.wave == PL_LXR) {
        for (i = 0; i < LXR_NPARAM; i++) if (o.lx[i] != a.lx[i]) lxr_put(p, i, o.lx[i]);
    } else if (o.wave == PL_ENGINE) {
        for (i = 0; i < HORT_NKNOB; i++) PUT(k[i], 2 + i);
        PUT(dist, 14);
    } else if (o.wave == PL_SYNTH) {
        PUT(oatk, 2); PUT(odec, 3); PUT(mmode, 4); PUT(mrate, 5); PUT(mamt, 6); PUT(fmode, 7); PUT(nfreq, 8);
        PUT(nq, 9); PUT(fenv, 10); PUT(natk, 11); PUT(mix, 13); PUT(dist, 14);
    } else {
        PUT(oatk, 2); PUT(odec, 3); PUT(mmode, 4); PUT(mrate, 5); PUT(mamt, 6); PUT(fmode, 7); PUT(nfreq, 8);
        PUT(nq, 9); PUT(nshape, 10); PUT(natk, 11); PUT(ndec, 12); PUT(mix, 13); PUT(dist, 14);
    }
#undef PUT
    if (o.vsus != a.vsus) x[X_SUS] = (uint8_t)env_byte(o.vsus * 127.0f);
    if (o.vrel != a.vrel) x[X_REL] = (uint8_t)env_s_i(o.vrel);
    if (o.vatk != a.vatk) x[X_ATK] = (uint8_t)atk_s_i(o.vatk);
    if (o.vhz != a.vhz) x[X_CUT] = (uint8_t)(127 - vcf_hz_i(o.vhz));
    if (o.vq != a.vq) x[X_RES] = (uint8_t)vcf_q_i(o.vq);
    if (o.voct != a.voct) x[X_ENV] = (uint8_t)(int8_t)(o.voct * (127.0f / 6.0f));
    if (o.f2t != a.f2t) x[X_F2TYPE] = o.f2t;
    if (o.f2hz != a.f2hz) x[X_F2CUT] = (uint8_t)(127 - vcf_hz_i(o.f2hz));
    if (o.f2q != a.f2q) x[X_F2RES] = (uint8_t)vcf_q_i(o.f2q);
    if (o.f2oct != a.f2oct) x[X_F2ENV] = (uint8_t)(int8_t)(o.f2oct * (127.0f / 6.0f));
    if (o.e2atk != a.e2atk) x[X_E2ATK] = (uint8_t)atk_s_i(o.e2atk);
    if (o.e2dec != a.e2dec) x[X_E2DEC] = (uint8_t)env_s_i(o.e2dec);
    if (o.e2dep != a.e2dep) x[X_E2DEP] = (uint8_t)(int8_t)(o.e2dep * 127.0f);
    if (o.e2dest != a.e2dest || o.e2knob != a.e2knob) x[X_E2DEST] = (uint8_t)(o.e2dest == E2_KNOB ? E2_XKNOB + o.e2knob : o.e2dest + 1);
    if (o.vtype != a.vtype)
        x[X_FTYPE] = (uint8_t)(o.wave == PL_ENGINE && o.model == HORT_ACID ? (o.vtype == 1 ? 0 : o.vtype == 0 ? 4 : o.vtype) : o.vtype);
    if (o.vtype != a.vtype && a.vtype >= 5) {     /* back to the voice's own filter */
        if (o.wave == PL_SYNTH) p[7] = (float)o.fmode;
        if (o.wave == PL_LXR) lxr_put(p, LXR_P_FTYPE, o.lx[LXR_P_FTYPE]);
    }
}

static void morph_patch(patch_t *o, const patch_t *a, const patch_t *b, float t)
{
    const patch_t *h = t < 0.5f ? a : b;
    const float sus = pl_lerpf(a->vsus, b->vsus, t), rel = pl_lerplog(a->vrel, b->vrel, t),
                hz = pl_lerplog(a->vhz, b->vhz, t), vq = pl_lerpf(a->vq, b->vq, t), oct = pl_lerpf(a->voct, b->voct, t),
                atk = pl_lerpf(a->vatk, b->vatk, t), hz2 = pl_lerplog(a->f2hz, b->f2hz, t), q2 = pl_lerpf(a->f2q, b->f2q, t),
                oct2 = pl_lerpf(a->f2oct, b->f2oct, t), a2 = pl_lerpf(a->e2atk, b->e2atk, t),
                d2 = pl_lerplog(a->e2dec, b->e2dec, t), p2 = pl_lerpf(a->e2dep, b->e2dep, t);
#define ENV_LERP(o) ((o)->vsus = sus, (o)->vrel = rel, (o)->vhz = hz, (o)->vq = vq, (o)->voct = oct, (o)->vatk = atk, \
                     (o)->vtype = h->vtype, (o)->f2t = h->f2t, (o)->f2hz = hz2, (o)->f2q = q2, (o)->f2oct = oct2, (o)->e2dest = h->e2dest, (o)->e2knob = h->e2knob, (o)->e2atk = a2, (o)->e2dec = d2, (o)->e2dep = p2)
    if (a->wave == PL_LXR || b->wave == PL_LXR) {   /* the same type: its settings glide; else the half way */
        int i;
        *o = *h;
        ENV_LERP(o);
        if (a->wave != b->wave || a->model != b->model) return;
        for (i = 0; i < LXR_NPARAM; i++)
            if (!lxr_param(a->model, i)->names)
                o->lx[i] = (uint8_t)pl_floorf(pl_lerpf((float)a->lx[i], (float)b->lx[i], t) + 0.5f);
        o->level = pl_lerpf(a->level, b->level, t);
        o->chs = pl_lerpf(a->chs, b->chs, t); o->phs = pl_lerpf(a->phs, b->phs, t);
        return;
    }
    if (a->wave == PL_ENGINE || b->wave == PL_ENGINE) {   /* the same engine: its knobs glide; else the half way */
        int i;
        *o = *h;
        ENV_LERP(o);
        if (a->wave != b->wave || a->model != b->model) return;
        for (i = 0; i < HORT_NKNOB; i++)
            if (hort_knob(a->model, i)->fmt != HF_ENUM)
                o->k[i] = (int16_t)pl_floorf(pl_lerpf((float)a->k[i], (float)b->k[i], t) + 0.5f);
        o->dist = pl_lerpf(a->dist, b->dist, t);
        o->level = pl_lerpf(a->level, b->level, t);
        o->chs = pl_lerpf(a->chs, b->chs, t); o->phs = pl_lerpf(a->phs, b->phs, t);
        return;
    }
    if ((a->wave == PL_SYNTH) != (b->wave == PL_SYNTH)) { *o = *h; return; }   /* a drum and a synth: the half way */
    o->fenv = pl_lerpf(a->fenv, b->fenv, t);
    o->wave = h->wave; o->mmode = h->mmode; o->fmode = h->fmode; o->nshape = h->nshape;
    o->freq = pl_lerplog(a->freq, b->freq, t);
    o->oatk = pl_lerpf(a->oatk, b->oatk, t);
    o->odec = pl_lerplog(a->odec, b->odec, t);
    o->mrate = a->wave == PL_SYNTH ? pl_lerpf(a->mrate, b->mrate, t) : pl_lerplog(a->mrate, b->mrate, t);
    o->mamt = pl_lerpf(a->mamt, b->mamt, t);
    o->nfreq = pl_lerplog(a->nfreq, b->nfreq, t);
    o->nq = pl_lerpf(a->nq, b->nq, t);
    o->natk = pl_lerpf(a->natk, b->natk, t);
    o->ndec = pl_lerplog(a->ndec, b->ndec, t);
    o->mix = pl_lerpf(a->mix, b->mix, t);
    o->dist = pl_lerpf(a->dist, b->dist, t);
    o->level = pl_lerpf(a->level, b->level, t);
    o->chs = pl_lerpf(a->chs, b->chs, t); o->phs = pl_lerpf(a->phs, b->phs, t);
    o->ngain = pl_lerpf(a->ngain, b->ngain, t);
    ENV_LERP(o);
#undef ENV_LERP
}

static void tone_patch(patch_t *o, float t)        /* bright opens the noise filter, adds bite */
{
    t = pl_clampf(t, -1.0f, 1.0f);
    if (o->wave == PL_ENGINE || o->wave == PL_LXR) return;   /* tone turns a knob of theirs (at the trigger) */
    if (o->wave == PL_SYNTH) {                     /* a synth: the filter, two octaves either way */
        o->nfreq *= pl_exp2f(t * 2.0f);
        if (t > 0.0f) o->dist = pl_minf(1.0f, o->dist + t * 0.15f);
        return;
    }
    o->nfreq *= pl_exp2f(t * 1.5f);
    o->mamt *= 1.0f + 0.5f * t;
    o->mix = pl_clampf(o->mix + t * 0.12f, 0.0f, 1.0f);
    if (t > 0.0f) o->dist += t * 0.2f;
    if (o->dist > 1.0f) o->dist = 1.0f;
}


static int step_choice(int x, float v, int n)      /* a switch with n places: the whole depth goes through all */
{
    return pl_clampi(x + (int)pl_floorf(v * (float)(n - 1) + 0.5f), 0, n - 1);
}

static void synth_mod(patch_t *o, int c, float v)  /* a synth's, or a classic drum's */
{
    const int syn = o->wave == PL_SYNTH;
    switch (c) {
    case EM_MACHINE: if (syn) o->mmode = (uint8_t)step_choice(o->mmode, v, 4); break;
    case EM_COLOR: if (syn) o->mrate = pl_clampf(o->mrate + v, 0.0f, 1.0f); break;
    case EM_SUB: if (syn) o->mamt = pl_clampf(o->mamt + v, 0.0f, 1.0f); break;
    case EM_NOISE: o->mix = pl_clampf(o->mix + v, 0.0f, 1.0f); break;
    case EM_GLIDE: if (syn) o->natk = pl_clampf(o->natk + v * 0.5f, 0.0f, 1.0f); break;
    case EM_RESO: o->nq = pl_clampf(o->nq * pl_exp2f(v * 3.0f), syn ? 0.5f : 0.3f, syn ? 12.0f : 8.0f); break;
    case EM_FENV: if (syn) o->fenv = pl_clampf(o->fenv + v * 5.0f, -4.0f, 6.0f); break;
    case EM_DRIVE: o->dist = pl_clampf(o->dist + v * 0.6f, 0.0f, 1.0f); break;
    case EM_CUTOFF: o->nfreq = pl_clampf(o->nfreq * pl_exp2f(v * 4.0f), 30.0f, 16000.0f); break;
    case EM_ATTACK: o->oatk = pl_clampf(pl_maxf(o->oatk, 0.004f) * pl_exp2f(v * 7.0f), 0.0f, syn ? 2.0f : 1.0f); break;
    case EM_FDECAY:                          /* (a synth: its one envelope's decay) */
        if (syn) o->odec = pl_clampf(o->odec * pl_exp2f(v * 3.0f), 0.02f, 8.0f);
        else o->ndec = pl_clampf(o->ndec * pl_exp2f(v * 3.0f), 0.005f, 6.0f);
        break;
    case EM_FTYPE: o->fmode = (uint8_t)step_choice(o->fmode, v, syn ? 4 : 3); break;
    case EM_DMOD: if (!syn) o->mmode = (uint8_t)step_choice(o->mmode, v, 3); break;
    case EM_RATE: if (!syn) o->mrate = pl_clampf(o->mrate * pl_exp2f(v * 3.0f), 0.002f, 16000.0f); break;
    case EM_AMOUNT:
        if (!syn) o->mamt = o->mmode == 0 ? pl_clampf(o->mamt + v * 24.0f, -48.0f, 72.0f) : pl_clampf(o->mamt + v * 2.0f, 0.0f, 72.0f);
        break;
    case EM_SHAPE: if (!syn) o->nshape = (uint8_t)step_choice(o->nshape, v, 3); break;
    case EM_NATK: if (!syn) o->natk = pl_clampf(o->natk + v * 0.15f, 0.0f, 1.0f); break;
    default: break;
    }
}

static void knob_mod(patch_t *o, int k, float v)   /* an engine's knob: half its range either way */
{
    const hort_knob_t *d = hort_knob(o->model, k);
    if (d->label[0] == '-') return;
    if (d->fmt == HF_ENUM) { o->k[k] = (int16_t)(d->min + step_choice(o->k[k] - d->min, v, d->max - d->min + 1)); return; }
    o->k[k] = (int16_t)pl_clampi(o->k[k] + (int)pl_floorf(v * 0.5f * (float)(d->max - d->min) + 0.5f), d->min, d->max);
}

static void engine_mod(patch_t *o, int c, float v)
{
    const int role = c == EM_CUTOFF ? HR_CUTOFF : c == EM_RESO ? HR_RESO : c == EM_DRIVE ? HR_DRIVE
                   : c == EM_NOISE ? HR_NOISE : c == EM_ATTACK ? HR_ATTACK : HR_NONE;
    int k;
    if (c >= EM_KNOB && c < EM_KNOB + 6) { knob_mod(o, c - EM_KNOB + 2, v); return; }
    if (role != HR_NONE)
        for (k = 2; k < HORT_NKNOB; k++)
            if (hort_knob_role(o->model, k) == role) { knob_mod(o, k, v); return; }
    if (c == EM_DRIVE && !hort_has_drive(o->model)) o->dist = pl_clampf(o->dist + v * 0.6f, 0.0f, 1.0f);
}

static void lxr_mod(patch_t *o, int c, float v)
{
    const lxr_param_t *d;
    int i;
    if (c >= EM_KNOB && c < EM_KNOB + 6) i = lxr_lfo_param(o->model, c - EM_KNOB);
    else if (c >= EM_LXR && c < EM_LXR + LXR_NPARAM) i = c - EM_LXR;
    else if (c == EM_CUTOFF) i = LXR_P_CUTOFF;
    else if (c == EM_RESO) i = LXR_P_RESO;
    else if (c == EM_DRIVE) i = LXR_P_DRIVE;
    else if (c == EM_ATTACK) i = LXR_P_ATTACK;
    else if (c == EM_FTYPE) i = LXR_P_FTYPE;
    else if (c == EM_NOISE && lxr_is_noise(o->model)) i = LXR_P_FM1;
    else return;
    d = lxr_param(o->model, i);
    if (d->label[0] == '-') return;
    if (d->names) { o->lx[i] = (uint8_t)(d->min + step_choice(o->lx[i] - d->min, v, d->max - d->min + 1)); return; }
    o->lx[i] = (uint8_t)pl_clampi(o->lx[i] + (int)pl_floorf(v * 0.5f * (float)(d->max - d->min) + 0.5f), d->min, d->max);
}

static void env_mod(patch_t *o, int c, float v)    /* the common filter and envelope */
{
    switch (c) {
    case EM_VCUT: o->vhz = pl_clampf(o->vhz * pl_exp2f(v * 4.0f), 30.0f, 16000.0f); break;
    case EM_VRES: o->vq = pl_clampf(o->vq * pl_exp2f(v * 3.0f), 0.5f, 12.0f); break;
    case EM_SUS: o->vsus = pl_clampf(o->vsus + v * 0.5f, 0.0f, 1.0f); break;
    case EM_REL: o->vrel = pl_clampf(o->vrel * pl_exp2f(v * 4.0f), 0.005f, 4.0f); break;
    case EM_E2ATK: o->e2atk = pl_clampf(o->e2atk + v * 1.0f, 0.0f, 2.0f); break;
    case EM_E2DEC: o->e2dec = pl_clampf(o->e2dec * pl_exp2f(v * 4.0f), 0.005f, 4.0f); break;
    case EM_E2DEP: o->e2dep = pl_clampf(o->e2dep + v, -1.0f, 1.0f); break;
    case EM_E2DEST: if (o->e2dest < E2_N) o->e2dest = (uint8_t)step_choice(o->e2dest, v, E2_N); break;
    case EM_F2CUT: o->f2hz = pl_clampf(o->f2hz * pl_exp2f(v * 4.0f), 30.0f, 16000.0f); break;
    case EM_F2RES: o->f2q = pl_clampf(o->f2q * pl_exp2f(v * 2.3f), 0.5f, 12.0f); break;
    case EM_F2ENV: o->f2oct = pl_clampf(o->f2oct + v * 6.0f, -6.0f, 6.0f); break;
    case EM_F2TYPE: {                              /* the places of its TYPE knob: the six, off */
        const int at = step_choice(o->f2t, v, 8);          /* (off, then the seven: the byte is the place) */
        if (o->wave == PL_SYNTH || o->wave == PL_ENGINE || o->wave == PL_LXR) o->f2t = (uint8_t)at;
        break;
    }
    default: break;
    }
}

/* the filter type as the TYPE knob counts it: off, then low, band, high, bell, comb, the five vowels, lpg, the shelves */
static int vplace_old(const patch_t *o)
{
    int k;
    if (o->vtype == 15) return 14;
    if (o->vtype >= 5) return o->vtype - 2;
    if (o->wave == PL_SYNTH) return o->fmode < 3 ? o->fmode : 13;
    k = o->wave == PL_LXR ? lxr_ftype_kind(o->lx[LXR_P_FTYPE]) : o->vtype;
    return k ? k - 1 : 13;
}
static int vplace(const patch_t *o) { return FT_POS(vplace_old(o)); }
static void vplace_set(patch_t *o, int at)
{
    at = FT_PLACE(at);                              /* (the knob starts at off) */
    static const uint8_t OF[15] = {1, 2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 0, 15}, LXR_OF[3] = {0, 2, 1};
    const int own = o->wave == PL_SYNTH || o->wave == PL_LXR;
    o->vtype = (uint8_t)(own && (at < 3 || at == 13) ? 0 : OF[at]);
    if (o->wave == PL_SYNTH) o->fmode = (uint8_t)(at < 3 ? at : 3);
    if (o->wave == PL_LXR) o->lx[LXR_P_FTYPE] = at < 3 ? LXR_OF[at] : 7;
}

static void value_mod(patch_t *p, int c, float v)   /* one LFO or lock on a value of the sound */
{
    if (c == EM_EQHZ) { p->chs = pl_clampf(p->chs + v * 0.5f, 0.0f, 1.0f); return; }   /* (the sends: the slots the eq had) */
    if (c == EM_EQDB) { p->phs = pl_clampf(p->phs + v * 0.5f, 0.0f, 1.0f); return; }
    if (c == EM_VTYPE) { vplace_set(p, step_choice(vplace(p), v, 15)); return; }
    if (c == EM_VDEC) {                             /* the envelope's decay, wherever this sound keeps it */
        if (p->wave == PL_LXR) { lxr_mod(p, EM_LXR + (p->open ? LXR_P_REPEAT : LXR_P_DECAY), v); return; }
        if (p->wave == PL_ENGINE) { knob_mod(p, 1, v); return; }
        p->odec = pl_clampf(p->odec * pl_exp2f(v * 3.0f), 0.01f, 8.0f);
        return;
    }
    if (c >= EM_VCUT) { env_mod(p, c, v); return; }
    if (c == EM_FENV && p->wave != PL_SYNTH) {      /* how far the envelope pushes the filter */
        if (p->wave == PL_ENGINE && p->model == HORT_ACID)   /* ENVMD: both ways, as deep a move as when it was 0..127 */
            p->k[4] = (int16_t)pl_clampi(p->k[4] + (int)pl_floorf(v * 63.5f + 0.5f), -127, 127);
        else p->voct = pl_clampf(p->voct + v * 5.0f, -6.0f, 6.0f);
        return;
    }
    if (c == EM_ATTACK && p->wave == PL_ENGINE) {   /* an engine without an ATTACK knob: the envelope's */
        int k;
        for (k = 2; k < HORT_NKNOB && hort_knob_role(p->model, k) != HR_ATTACK; k++) {}
        if (k == HORT_NKNOB) { p->vatk = pl_clampf(pl_maxf(p->vatk, 0.004f) * pl_exp2f(v * 7.0f), 0.0f, 2.0f); return; }
    }
    if (p->wave == PL_ENGINE) engine_mod(p, c, v);
    else if (p->wave == PL_LXR) lxr_mod(p, c, v);
    else synth_mod(p, c, v);
}

/* the scope: one voice's samples, 23 ms of them, while a screen asks */
static int16_t sc_buf[ENG_SCOPE_N] PL_POOL;
static volatile int sc_ch PL_POOL, sc_head PL_POOL;      /* the voice + 1 (0 off), the next place */
void eng_set_scope(int ch)
{
    if (sc_ch == ch + 1) return;
    sc_ch = 0;
    pl_memset(sc_buf, 0, sizeof sc_buf);
    sc_ch = ch + 1;
}
int eng_scope_head(void) { return sc_head; }
int eng_scope_at(int i) { return sc_buf[((i % ENG_SCOPE_N) + ENG_SCOPE_N) % ENG_SCOPE_N]; }
static void scope_take(const float *l, const float *r, int n)   /* l 0: silence */
{
    int i, w = sc_head;
    for (i = 0; i < n; i++) {
        sc_buf[w] = (int16_t)(l ? pl_clampf((l[i] + r[i]) * 4000.0f, -32000.0f, 32000.0f) : 0.0f);
        if (++w >= ENG_SCOPE_N) w = 0;
    }
    sc_head = w;
}
static void scope_mix(const float *l, const float *r, float vol, int n)   /* the final mix, before the knob and the clip */
{
    int i, w = sc_head;
    const int pairs = sc_ch == ENG_SCOPE_LR + 1;
    for (i = 0; i < n; i++) {                        /* full scale about 8000, as a voice */
        const float a = l[i] * vol * 4800.0f, b = r[i] * vol * 4800.0f;
        sc_buf[w] = (int16_t)pl_clampf(pairs ? a : (a + b) * 0.5f, -32000.0f, 32000.0f);
        if (++w >= ENG_SCOPE_N) w = 0;
        if (pairs) { sc_buf[w] = (int16_t)pl_clampf(b, -32000.0f, 32000.0f); if (++w >= ENG_SCOPE_N) w = 0; }
    }
    sc_head = pairs ? w & ~1 : w;
}

int eng_voice_age(int ch, int snd, float *secs, float *gate)
{
    int32_t age;
    if (ch < 0 || ch >= ENG_NCH || !voices[ch].active || note_snd[ch] != snd) return 0;
    age = (int32_t)(g_clock - note_at[ch]);
    *secs = age > 0 ? (float)age * INV_SR : 0.0f;
    *gate = note_gate[ch];
    return 1;
}

static void fire_event(const eng_event_t *e)
{
    patch_t p;
    if (e->kind == 1) { duck = 0.2f; return; }
    if (e->ch >= ENG_NCH || e->snd >= ENG_NSND || e->bank >= ENG_NBANK) return;
    if (e->sref >= 0 && lk_snd) {                  /* a sound lock: this step's own sound */
        float q[ENG_NPARAM];
        uint8_t x[ENG_NX];
        lk_snd(e->sref, q, x);
        make_patch(&p, eng_trk(e->ch), q, x);
    } else kit_get(&p, e->bank, e->ch, e->snd);
    tk_dofs[e->ch] = e->ds;
    tk_vofs[e->ch] = e->vs;
    note_at[e->ch] = e->time;
    note_snd[e->ch] = (uint8_t)(e->sref >= 0 ? 255 : e->snd);
    note_len[e->ch] = e->glen & 0x7f;
    note_gate[e->ch] = e->glen & 0x80 ? 1e9f : len_steps(e->glen) * 15.0f / fx_tempo;   /* (seconds the gate lasts; a held key: until it is let go) */
    {
        int i;
        for (i = 0; i < ENG_NMOD; i++)             /* the LFOs on the sound's values: this note */
            if (e->smk[i]) value_mod(&p, e->smk[i], (float)e->smv[i] / 100.0f);
        if (e->lk && lk_src) {                     /* the step's locks, on top: +-100 is the whole range */
            const uint8_t *l = lk_src + e->bank * lk_stride, *hi = l + lk_n * 3;
            for (i = 0; i < lk_n; i++, l += 3) {
                const int t = l[1], code = t >= lk_lo && t < lk_hi ? t - lk_lo + 1
                                         : t >= lk_lo2 && t <= lk_lo2 + EM_VEND - 1 - EM_VCUT ? EM_VCUT + t - lk_lo2 : 0;
                if ((l[0] | ((hi[i >> 2] >> ((i & 3) * 2)) & 3) << 8) == e->lk && code) value_mod(&p, code, (float)(int8_t)l[2] / 50.0f);
            }
        }
    }
    {
        voice_t *v = &voices[e->ch];
        const float tau = sl_tau[e->ch];
        float from = 0.0f;                         /* semitones from this note to where the last one was */
        int slid = 0;
        if (tau > 0.0f && (sl_has >> e->ch & 1u)) {
            from = sl_pit[e->ch] - e->pitch;
            if (v->active && v->wave == PL_SYNTH && v->tgt > 0.0f) from += 12.0f * pl_log2f(v->inc / v->tgt);
            else if (v->active && v->gon) from += v->gst;
            from = pl_clampf(from, -24.0f, 24.0f);
            slid = v->active && v->wave == PL_ENGINE && p.wave == PL_ENGINE && hort_slides(e->ch, p.model);   /* ACID */
        }
        sl_pit[e->ch] = e->pitch;
        sl_has |= (uint8_t)(1u << e->ch);
        if ((e->mamt > 0.001f && e->mto != e->snd && e->sref < 0) || e->tone != 0.0f) {
            patch_t t = p;
            if (e->mamt > 0.001f && e->mto != e->snd && e->mto < ENG_NSND && e->sref < 0) {
                patch_t b;
                kit_get(&b, e->bank, e->ch, e->mto);
                if (p.wave == PL_SYNTH && b.wave != PL_SYNTH) {   /* a synth towards a drum: towards its own open take */
                    b = p;
                    b.nfreq = pl_minf(p.nfreq * 2.5f, 16000.0f);
                    b.mrate = pl_minf(p.mrate + 0.3f, 1.0f);
                    b.dist = pl_minf(p.dist + 0.2f, 1.0f);
                    b.fenv = pl_minf(p.fenv + 1.0f, 6.0f);
                }
                morph_patch(&t, &p, &b, e->mamt > 1.0f ? 1.0f : e->mamt);
            }
            if (e->tone != 0.0f) tone_patch(&t, e->tone);
            voice_trigger(&voices[e->ch], &tails[e->ch], &t, e);
            e2_start(v, &t, e);
        } else {
            voice_trigger(&voices[e->ch], &tails[e->ch], &p, e);
            e2_start(v, &p, e);
        }
        v->gon = 0;
        v->gst = v->gk = v->g0 = v->g1 = 0.0f;   /* (the pitch reader: also envelope 2's) */
        v->gat = 2.0f;                     /* (it starts on the first sample, not on those two zeros) */
        if (from != 0.0f && !slid && v->active) {
            if (v->wave == PL_SYNTH) {             /* its own glide, at least this long */
                const float k = pl_expf(-1.0f / (tau * SR));
                v->inc = pl_minf(v->tgt * pl_exp2f(from * (1.0f / 12.0f)), 0.45f);
                if (k > v->gcoef) v->gcoef = k;
            } else {
                v->gon = 1;
                v->gst = from;
                v->gk = pl_expf(-(float)GL / (tau * SR));
                v->g0 = v->g1 = 0.0f;
            }
        }
    }
    sp_hit = 1;                                    /* spew: the next block rolls a new loop length */
}

/* ------------------------------------------------------------ the bus */

static inline float grid_phase(float len)          /* 0..1 inside a grid-locked cycle, at this block */
{
    int32_t rel = (int32_t)(g_clock - fx_anchor);
    float r = (float)rel, p = r - len * pl_floorf(r / len);
    return p / len;
}

static void svf_low(float *x, int n, float *s1, float *s2, float a1, float a2, float a3)
{
    float c1 = *s1, c2 = *s2;
    int i;
    for (i = 0; i < n; i++) {
        float v3 = x[i] + 1e-18f - c2;
        float v1 = a1 * c1 + a2 * v3;
        float v2 = c2 + a2 * c1 + a3 * v3;
        c1 = 2.0f * v1 - c1;
        c2 = 2.0f * v2 - c2;
        x[i] = v2;
    }
    *s1 = c1; *s2 = c2;
}

static void svf_high(float *x, int n, float *s1, float *s2, float a1, float a2, float a3, float k)
{
    float c1 = *s1, c2 = *s2;
    int i;
    for (i = 0; i < n; i++) {
        float in = x[i];
        float v3 = in + 1e-18f - c2;
        float v1 = a1 * c1 + a2 * v3;
        float v2 = c2 + a2 * c1 + a3 * v3;
        c1 = 2.0f * v1 - c1;
        c2 = 2.0f * v2 - c2;
        x[i] = in - k * v1 - v2;
    }
    *s1 = c1; *s2 = c2;
}

/* ---- the tracks' voices into their own buffers, then mixed. With a second core (eng_set_worker: the FM-1's, see
 * bsp/chip/fm1_cpu1.h) some of the tracks are its job: a track's voices touch nothing of another's. */
static float trk_l[ENG_NCH][BLK] PL_POOL, trk_r[ENG_NCH][BLK] PL_POOL;
static float vscratch[2][BLK] PL_POOL;               /* a voice's samples: one buffer a core */
static int (*wk_run)(void (*fn)(uint32_t), uint32_t arg);
static int (*wk_wait)(void);
static volatile uint32_t wk_done;                    /* jobs the second core finished */
static volatile uint8_t wk_lost;                     /* .. it stopped taking them */
int eng_core2(uint32_t *jobs)
{
    if (jobs) *jobs = wk_done;
    return !wk_run ? 0 : wk_lost ? -1 : 1;
}
void eng_set_worker(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void)) { wk_run = run; wk_wait = wait; }

static uint32_t vt[ENG_NCH];                       /* what each track's voices took, in ticks a block */
uint32_t eng_lane_ticks(int c) { return c >= 0 && c < ENG_NCH ? vt[c] : 0; }   /* (the load log) */
static void render_tracks(uint32_t mask, int m, int core)
{
    int c, j;
    for (c = 0; c < ENG_NCH; c++) {
        uint32_t t;
        if (!(mask & (1u << c))) continue;
        t = plat_ticks();
        for (j = 0; j < m; j++) trk_l[c][j] = trk_r[c][j] = 0.0f;
        if (tails[c].active) { const uint32_t t1 = plat_ticks(); voice_render(&tails[c], trk_l[c], trk_r[c], vscratch[core], m); eng_prof_tail[core & 1] += plat_ticks() - t1; }
        if (voices[c].active) voice_render(&voices[c], trk_l[c], trk_r[c], vscratch[core], m);
        if (m >= BLK / 4) {                          /* (a shorter slice, between two events, says too little) */
            const uint32_t took = (plat_ticks() - t) * BLK / (uint32_t)m;
            vt[c] = took >= vt[c] ? took : vt[c] - (vt[c] - took) / 4u;   /* dearer at once, cheaper by degrees */
        }
    }
}
/* for the meter: what the second core's jobs took since the last buffer, and how long the first waited for them */
static volatile uint32_t wk_job_t;
static uint32_t wk_busy1 PL_POOL, wk_waited PL_POOL;
static float mt_c0 PL_POOL, mt_c1 PL_POOL;
static int mt_cn PL_POOL;
static void render_job(uint32_t arg)
{
    const uint32_t t = plat_ticks();
    render_tracks(arg & 255u, (int)(arg >> 8), 1);
    wk_job_t = plat_ticks() - t;
}
void eng_note_cores(float ld, float half_ticks)
{
    if (ld >= 0.0f && ld <= 4.0f && half_ticks > 0.0f) {
        mt_c0 += pl_maxf(ld - (float)wk_waited / half_ticks, 0.0f);
        mt_c1 += (float)wk_busy1 / half_ticks;
        mt_cn++;
    }
    wk_waited = wk_busy1 = 0;
}

static int voice_cost(const voice_t *v)             /* roughly, to share the tracks out */
{
    if (!v->active) return 0;
    if (v->wave == PL_ENGINE) return v->emodel >= HORT_PLAITS && v->emodel < HORT_WTAB ? 8 : 3;
    return v->wave == PL_LXR ? 3 : v->wave == PL_SYNTH ? 3 : 2;
}

/* the sounding tracks (their bits), rendered; the costliest first, each to the less loaded core */
static uint32_t render_all(int m)
{
    int cost[ENG_NCH], load[2] = {0, 0}, c, k;
    uint32_t live = 0, part[2] = {0, 0};
    for (c = 0; c < ENG_NCH; c++) {
        static uint32_t unit;                      /* ticks for one of voice_cost's points */
        const int rough = voice_cost(&voices[c]) + voice_cost(&tails[c]);
        cost[c] = rough;
        if (rough && !tk_gain[c] && tk_gl[c] < 1e-4f && tk_gr[c] < 1e-4f && sc_ch != c + 1 && sc_ch != c + 1 + ENG_SCOPE_CHLR && sc_ch != ENG_SCOPE_DLR + 1 && len_steps(note_len[c]) <= 1.0f) {
            voices[c].active = tails[c].active = 0;   /* a short hit nobody can hear: done with (a long note goes */
            cost[c] = 0;                              /* on, to be there when the level comes up) */
            vt[c] = 0;
            continue;
        }
        if (!rough) { vt[c] = 0; continue; }
        live |= 1u << c;
        if (vt[c]) { unit = vt[c] / (uint32_t)rough; cost[c] = (int)vt[c]; }   /* as measured */
        else if (unit) cost[c] = rough * (int)unit;                            /* (new: as the others run) */
    }
    for (k = 0; k < ENG_NCH; k++) {
        int best = -1, to;
        for (c = 0; c < ENG_NCH; c++)
            if (cost[c] && (best < 0 || cost[c] > cost[best])) best = c;
        if (best < 0) break;
        to = load[1] < load[0];
        part[to] |= 1u << best;
        load[to] += cost[best];
        cost[best] = 0;
    }
    if (part[1] && wk_run && wk_run(render_job, part[1] | ((uint32_t)m << 8))) {
        uint32_t t;
        int lost;
        render_tracks(part[0], m, 0);
        t = plat_ticks();
        lost = wk_wait() != 0;
        wk_waited += plat_ticks() - t;
        if (lost) { wk_lost = 1; render_tracks(part[1], m, 0); }   /* it gave up: its tracks here */
        else { wk_done++; wk_busy1 += wk_job_t; }
    } else {
        if (part[1] && wk_run) wk_lost = 1;
        render_tracks(live, m, 0);
    }
    return live;
}

/* ---- drive: one side of the mix. Antiderivative anti-aliasing (ADAA, first order); the bass goes in 8 dB lower
 * and is lifted back after (2.2): kick and bass keep their weight, but no longer intermodulate with everything above
 * them. The two sides share nothing, so each core can take one. Returns how hot it ran */
static float drive_side(float *x, drv_t *s, float gi, float dout, int n)
{
    float x1 = s->x, g1 = s->g, l1 = s->l1, l2 = s->l2, p = s->p, q = s->q, heat = 0.0f;
    const float ea = 0.1f;                        /* the slope between samples dulls the top (cos(pi f / fs)): */
    const float bk = 0.0214f * 44100.0f * INV_SR, ba = 0.6f;   /* ~150 Hz; a 3-tap lift puts it back to about 12 kHz */
    int i;
    for (i = 0; i < n; i++) {
        float a, ga, da, l, h;
        p += bk * (x[i] - p);
        a = (x[i] - ba * p) * gi;
        ga = drive_G(a); da = a - x1;
        l = (da > 1e-3f || da < -1e-3f) ? (ga - g1) / da : pl_ftanh(0.5f * (a + x1));
        x1 = a; g1 = ga;
        h = pl_absf(a) - pl_absf(l);
        x[i] = ((1.0f + 2.0f * ea) * l1 - ea * (l + l2)) * dout + ba * q;   /* the bass back: 1 / (1 - ba LP) */
        q += bk * (x[i] - q);
        l2 = l1; l1 = l;
        if (h > heat) heat = h;
    }
    s->x = x1; s->g = g1; s->l1 = l1; s->l2 = l2; s->p = p; s->q = q;
    return heat;
}
static struct { float *x; float gi, dout, heat; int n; volatile uint32_t ticks; } DVJ;
static void drive_job(uint32_t arg)
{
    const uint32_t t = plat_ticks();
    (void)arg;
    DVJ.heat = drive_side(DVJ.x, &dr_st[1], DVJ.gi, DVJ.dout, DVJ.n);
    DVJ.ticks = plat_ticks() - t;
}
static int quiet(const float *a, const float *b, int n)   /* nothing to hear in either (-100 dB) */
{
    int i;
    for (i = 0; i < n; i++)
        if (pl_absf(a[i]) > 1e-5f || pl_absf(b[i]) > 1e-5f) return 0;
    return 1;
}
static int drive_still(const drv_t *s)
{
    return pl_absf(s->x) < 1e-4f && pl_absf(s->l1) < 1e-4f && pl_absf(s->l2) < 1e-4f && pl_absf(s->p) < 1e-4f && pl_absf(s->q) < 1e-4f;
}

/* ---- the reverb: n samples of its input in, its wet out, and how far the dry signal steps back. It only touches
 * its own state and these buffers, so it can run on the second core while the first does the other effects */
static struct { const float *in; float *wl, *wr; float vamt, dry, pk; int n; volatile uint32_t ticks, done; } RVJ;
static void reverb_run(void)
{
    const float *src_in = RVJ.in;
    float *wl = RVJ.wl, *wr = RVJ.wr, pk = 0.0f;
    const float vamt = RVJ.vamt;
    const int n = RVJ.n;
        float sm = rv_sm, acc = rv_acc, l0 = rv_l0, r0 = rv_r0, l1 = rv_l1, r1 = rv_r1;
        float hp = rv_hp, hpx = rv_hpx, lpi = rv_lpi, h2 = rv_h2, h2x = rv_h2x, wet, damp, apg, hpc, inmix, irate, dry;
        int ph = rv_tick, space = mx_verb < 0.0f, rate, i, j, io[RV_N];
        float fr[RV_N];
        if (sm == 0.0f || rv_mode != 1 + space) {  /* from silence, or the other mode: no old tail (at another rate) */
            pl_memset(rv_buf, 0, sizeof rv_buf);
            pl_memset(rv_ap1, 0, sizeof rv_ap1);
            pl_memset(rv_ap2, 0, sizeof rv_ap2);
            pl_memset(rv_lp, 0, sizeof rv_lp);
            pl_memset(rv_hz, 0, sizeof rv_hz);
            l0 = r0 = l1 = r1 = acc = hp = hpx = lpi = h2 = h2x = 0.0f;
            ph = 0;
            rv_mode = 1 + space;
        }
        /* SPACE (2.2): the same lines run at a quarter of the rate, so each is twice as long (94 .. 163 ms): a hall,
         * not a room. A long tail (up to 25 s), a dense start, the lines wobbling a few samples (no metal ring), the
         * low end kept out, and turned up the dry signal steps back: the notes sink into the wash. No extra memory,
         * and half the work of ROOM. */
        rate = space ? 4 : 2;
        irate = space ? 0.25f : 0.5f;
        damp = pl_clampf((space ? 0.5f : 0.55f) + rv_tone, 0.05f, 1.0f);
        apg = space ? 0.75f : 0.6f;
        hpc = space ? 0.853f : 0.976f;             /* low cut ~170 Hz; SPACE 400 Hz at 12 dB an octave (two poles) */
        inmix = space ? 0.5f : 0.35f;
        if (pl_absf(rv_decay_for - vamt) > 0.01f || rv_space_for != space || rv_rt_for != rv_rt) rv_set_decay(vamt, space);
        wet = space ? 1.2f + 1.6f * sm : 0.9f;
        if (space) {                               /* the wobble: 1 .. 9 samples early, 0.1 .. 0.25 Hz, once a block */
            for (j = 0; j < RV_N; j++) {
                float mp = rv_mph[j] + 0.0000095f * (float)(j + 2) * (float)n * irate, tri, off;
                if (mp >= 1.0f) mp -= 1.0f;
                rv_mph[j] = mp;
                tri = mp < 0.5f ? mp * 2.0f : 2.0f - mp * 2.0f;
                off = 1.0f + tri * 8.0f;
                io[j] = (int)off;
                fr[j] = 1.0f - (off - (float)io[j]);
            }
        } else {
            for (j = 0; j < RV_N; j++) { io[j] = 0; fr[j] = 1.0f; }
        }
        const float vhc = rv_hc;
        dry = 1.0f - 0.5f * sm * sm;               /* SPACE full: the dry signal 6 dB down */
        for (i = 0; i < n; i++) {
            float src = src_in[i];
            if (space) { lpi += 0.4f * (src - lpi); src = lpi; }   /* (~3 kHz: nothing above the quarter rate's reach) */
            acc += src;
            if (++ph >= rate) {                    /* everything slow runs here */
                float in, x, d[RV_N], s, y[RV_N];
                ph = 0;
                sm += (vamt - sm) * 0.004f * (float)rate * 0.5f;
                dry = 1.0f - 0.5f * sm * sm;
                in = acc * 0.5f * irate;
                acc = 0.0f;
                hp = hpc * (hp + in - hpx);        /* no muddy kick tails */
                hpx = in;
                x = hp;
                if (space) {                       /* SPACE: no bass in the hall at all, the low mids thinned */
                    h2 = hpc * (h2 + x - h2x);
                    h2x = x;
                    x = h2;
                }
                x = allpass(rv_ap1, &rv_p1, AP1, x, apg);
                x = allpass(rv_ap2, &rv_p2, AP2, x, apg);
                s = 0.0f;
                for (j = 0; j < RV_N; j++) {
                    int a2 = rv_pos[j] + io[j], b2;
                    float o;
                    if (a2 >= rv_len[j]) a2 -= rv_len[j];
                    b2 = a2 + 1; if (b2 >= rv_len[j]) b2 -= rv_len[j];
                    o = ((float)rv_line(j)[a2] + ((float)rv_line(j)[b2] - (float)rv_line(j)[a2]) * (1.0f - fr[j])) * (1.0f / RV_SCALE);
                    rv_lp[j] += damp * (o - rv_lp[j]);    /* damping: the tail darkens */
                    d[j] = rv_lp[j] - rv_hz[j];
                    rv_hz[j] = vhc > 0.0f ? rv_hz[j] + vhc * (rv_lp[j] - rv_hz[j]) : 0.0f;
                    s += d[j];
                }
                s *= 0.5f;                         /* Householder: y = d - (2/N) sum(d) */
                for (j = 0; j < RV_N; j++) {
                    float q;
                    y[j] = (d[j] - s) * rv_g[j];
                    q = (y[j] + x * inmix) * RV_SCALE;
                    rv_line(j)[rv_pos[j]] = (int16_t)(q > 32767.0f ? 32767.0f : q < -32767.0f ? -32767.0f : q);
                    if (++rv_pos[j] >= rv_len[j]) rv_pos[j] = 0;
                }
                l0 = l1; r0 = r1;
                l1 = (d[0] + d[2] - d[1] * 0.5f) * sm * wet;
                r1 = (d[1] + d[3] - d[2] * 0.5f) * sm * wet;
                if (pl_absf(l1) > pk) pk = pl_absf(l1);
            }
            {
                float t = (float)(ph + 1) * irate;     /* glide between the slow outputs */
                wl[i] = l0 + (l1 - l0) * t;
                wr[i] = r0 + (r1 - r0) * t;
            }
        }
        if (vamt == 0.0f && sm < 0.0005f) { sm = 0.0f; rv_mode = 0; }
        rv_sm = sm; rv_acc = acc; rv_l0 = l0; rv_r0 = r0; rv_l1 = l1; rv_r1 = r1; rv_tick = ph;
        rv_hp = hp; rv_hpx = hpx; rv_lpi = lpi; rv_h2 = h2; rv_h2x = h2x;
    RVJ.dry = space ? dry : 1.0f;
    RVJ.pk = pk;
}
static uint32_t rv_still;                          /* samples with nothing in and nothing left ringing */
static void reverb_job(uint32_t arg)
{
    const uint32_t t = plat_ticks();
    (void)arg;
    reverb_run();
    RVJ.ticks = plat_ticks() - t;
    PL_BARRIER();
    RVJ.done = 1;
}
static int reverb_collect(void)                  /* waits for it: 2 = its block is done, 0 = it gave up, run it here */
{
    const uint32_t t = plat_ticks();
    int got = 2;
    if (wk_wait() != 0) { wk_lost = 1; got = 0; }
    else { wk_done++; wk_busy1 += RVJ.ticks; }
    wk_waited += plat_ticks() - t;
    return got;
}
/* all sends full: the reverb takes the bus as it is after the other effects. Run beside them it takes the last
 * block's (64 samples, 1.5 ms, late: nothing to hear in a reverb) */
static float rv_bus[BLK];

#include "pl_mfx.c"                           /* DIST, CHORUS and PHASER on the master (InfeKt-FM1) */

#define START_MAX 3                                /* notes started in one buffer (one audio interrupt), when more than that are due */
static int fired, due_notes, drums_due;            /* this buffer's: started / due in it / of them drums */
static void render_block(float *outl, float *outr, int n)
{
    float *L = kl, *R = kr;
    int pos = 0, c, i, mask, fmode;
    float ftg, fa1 = 0.0f, fa2 = 0.0f, fa3 = 0.0f, fk, step, tempo, drv, cmp, vamt;
    float pk_out = 0.0f, pk_gr = 0.0f, pk_heat = 0.0f, pk_verb = 0.0f;
    int dly_fed = 0;                               /* a track sends into the echo in this block */
    int rv_live, rv_away = 0, rv_asleep = 0, rv_dead = 0, sends = 1;
    const float filt_k = 0.0542582f * (float)n / 64.0f * 44100.0f * INV_SR;

    hort_work();                                   /* (WAVE's tables, before any voice reads them) */
    if (mr_stop) {                                 /* stop: what is queued goes, stop goes out */
        mr_stop = 0;
        mr_read = mr_write;
        plat_midi_rt(0xFC);
    }
    while (mr_read != mr_write) {                  /* the clock's due messages (block-accurate: 2.9 ms) */
        int32_t dt = (int32_t)(mr_time[mr_read] - g_clock);
        if (dt >= n) break;
        plat_midi_rt(mr_st[mr_read]);
        PL_BARRIER();
        mr_read = (mr_read + 1u) & (MRQ - 1u);
    }
    clk_at = -1;
    while (ck_read != ck_write) {                  /* the next pulse: in this block, or long due */
        int32_t dt = (int32_t)(ck_time[ck_read] - g_clock);
        if (dt >= n) break;
        if (clk_at < 0) clk_at = dt < 0 ? 0 : dt;
        ck_read = (ck_read + 1u) & (CKQ - 1u);
        if (dt >= 0) break;
    }
    for (i = 0; i < n; i++) kl[i] = kr[i] = ml[i] = mr[i] = vk[i] = dk_bus[i] = ch_bus[i] = ph_bus[i] = 0.0f;
    c_sd = c_ss = 0.0f;

    while (pos < n) {                              /* voices, split at each event's sample */
        int next = n;
        for (i = 0; i < n_pend;) {
            int32_t dt = (int32_t)(pend[i].time - (g_clock + (uint32_t)pos));
            if (dt <= 0) {
                if (dt < -5000 && pend[i].kind == 0) { pend[i] = pend[--n_pend]; continue; }   /* (a note 0.11 s late, after a stall: dropped, the beat goes on) */
                if (pend[i].kind == 2) clk_at = pos;
                else {
                    /* Starting a note is the dearest thing a block does (on the FM-1 about 90 us each, and the old
                     * note's fading tail renders beside the new one). With more than START_MAX due in one block the
                     * rest wait for the next (a few ms), drums first: a step where every part plays no longer overruns */
                    const int note = pend[i].kind == 0, drum = pend[i].ch >= ENG_NTRK - 1;
                    if (note && due_notes > START_MAX && (fired >= START_MAX || (!drum && fired + drums_due >= START_MAX))) { i++; continue; }
                    { eng_event_t ev; const uint32_t t0 = plat_ticks(); ev_unpack(&ev, &pend[i]); fire_event(&ev); eng_prof_fire += plat_ticks() - t0; }
                    if (note) { fired++; if (drum) drums_due--; }
                }
                pend[i] = pend[--n_pend];
            } else {
                if (dt < next - pos) next = pos + dt;
                i++;
            }
        }
        {
        const uint32_t live = render_all(next - pos);
        c = sc_ch - 1;
        if (c >= 0 && c < ENG_NCH) scope_take(live >> c & 1u ? trk_l[c] : 0, trk_r[c], next - pos);
        for (c = 0; c < ENG_NCH; c++) {          /* each track: level, drive, pan, send */
            float *dl = c == 0 ? kl : ml, *dr = c == 0 ? kr : mr, *dv = vk;
            float g = (float)tk_gain[c] * (1.0f / 255.0f), pn = (float)tk_pan[c] * (1.0f / 127.0f), dv01 = (float)tk_drv[c] * (1.0f / 255.0f);
            float snd = (float)send_byte(tk_send[c], tk_vofs[c]) * (1.0f / 255.0f) * (c == 0 ? 1.0f : duck), gl, gr, pk = tk_pk[c];
            const float dsnd = (float)send_byte(tk_dly[c], tk_dofs[c]) * (1.0f / 255.0f) * (c == 0 ? 1.0f : duck);
            const float csnd = !mfx_v[1][0] ? 0.0f : voices[c].active ? voices[c].chs : tails[c].chs,   /* (an effect that is off gets nothing) */
                        psnd = !mfx_v[2][0] ? 0.0f : voices[c].active ? voices[c].phs : tails[c].phs;
            int m = next - pos, j, stem = stems_on && stem_off + n <= STEM_N;
            float *sm = stem ? &stem_m[eng_trk(c)][stem_off + pos] : 0;
            gl = g * (pn > 0.0f ? 1.0f - pn : 1.0f);
            gr = g * (pn < 0.0f ? 1.0f + pn : 1.0f);
            float *const st_l = trk_l[c], *const st_r = trk_r[c];
            const int scd = sc_ch == ENG_SCOPE_DLR + 1 && c >= ENG_NTRK - 1;   /* (D's drums add up: the first sets, the last moves on) */
            const int scp = scd || sc_ch == c + 1 + ENG_SCOPE_CHLR;       /* (its L R pairs on the scope) */
            int sw = sc_head;
            if (!(live & (1u << c))) {
                if (scp) {
                    for (j = 0; j < 2 * m; j++) { if (!scd || c == ENG_NTRK - 1) sc_buf[sw] = 0; if (++sw >= ENG_SCOPE_N) sw = 0; }
                    if (!scd || c == ENG_NCH - 1) sc_head = sw & ~1;
                }
                if (stem && c <= ENG_NTRK - 1) for (j = 0; j < m; j++) sm[j] = 0.0f;
                tk_gl[c] = gl; tk_gr[c] = gr;      /* silent: no glide needed */
                continue;
            }
            if (dv01 > 0.001f) {                   /* the track's own drive, before its level */
                float gi = 0.5f + dv01 * 5.5f, dout = 1.0f / pl_ftanh(gi);
                for (j = 0; j < m; j++) { st_l[j] = pl_ftanh(st_l[j] * gi) * dout; st_r[j] = pl_ftanh(st_r[j] * gi) * dout; }
            }
            stereo_fx(st_l, st_r, m, &sfx[c], (float)(100 + tk_wd[c]) * 0.01f, (float)tk_sz[c] * 0.01f);   /* (before the pan) */
            if (dsnd > 0.0f && ec_lv > 0.0f) dly_fed = 1;
            if (csnd > 0.0f) ch_live = (int)(SR * 2.0f);
            if (psnd > 0.0f) ph_live = (int)(SR * 2.0f);
            {
            float cl = tk_gl[c], cr = tk_gr[c];
            const int syn = voices[c].wave == PL_SYNTH || (voices[c].wave == PL_ENGINE && voices[c].emodel == HORT_ACID);
            for (j = 0; j < m; j++) {
                float l, r, a;
                cl += (gl - cl) * 0.004f;          /* (about 6 ms) */
                cr += (gr - cr) * 0.004f;
                l = st_l[j] * cl; r = st_r[j] * cr;
                if (scp) {
                    const float add = scd && c != ENG_NTRK - 1 ? (float)sc_buf[sw] : 0.0f, add2 = scd && c != ENG_NTRK - 1 ? (float)sc_buf[(sw + 1) % ENG_SCOPE_N] : 0.0f;
                    sc_buf[sw] = (int16_t)pl_clampf(l * 6000.0f + add, -32000.0f, 32000.0f); if (++sw >= ENG_SCOPE_N) sw = 0;
                    sc_buf[sw] = (int16_t)pl_clampf(r * 6000.0f + add2, -32000.0f, 32000.0f); if (++sw >= ENG_SCOPE_N) sw = 0;
                }
                a = pl_absf(l) > pl_absf(r) ? pl_absf(l) : pl_absf(r);
                dl[pos + j] += l;
                dr[pos + j] += r;
                dv[pos + j] += (l + r) * snd;
                dk_bus[pos + j] += (l + r) * dsnd;
                if (csnd > 0.0f) ch_bus[pos + j] += (l + r) * csnd;
                if (psnd > 0.0f) ph_bus[pos + j] += (l + r) * psnd;
                if (a > pk) pk = a;
                if (stem) {                       /* (P's voices add up: the first sets, the others add) */
                    const float x = (st_l[j] + st_r[j]) * 0.5f * g;
                    sm[j] = c <= ENG_NTRK - 1 ? x : sm[j] + x;
                }
                if (syn) c_ss += a; else c_sd += a;
            }
            tk_gl[c] = cl; tk_gr[c] = cr;
            if (scp && (!scd || c == ENG_NCH - 1)) sc_head = sw & ~1;
            }
            tk_pk[c] = pk;
        }
        }
        pos = next;
    }

    mask = fx_mask;
    ftg = fx_filter;
    if (mask & FXE_SWEEP) {                        /* sweep: the low-pass swings with the beat */
        float st = fx_step < 1000.0f ? 1000.0f : fx_step;
        float ph = grid_phase(st * (float)(fx_swp_div < 1 ? 1 : fx_swp_div));
        float cc = 0.5f - 0.5f * pl_fsin01(pl_wrap01(ph + 0.25f));
        ftg = -0.9f + 0.7f * cc;
    }
    filt_sm += filt_k * (ftg - filt_sm);
    fmode = filt_sm < -0.04f ? 1 : (filt_sm > 0.04f ? 2 : 0);
    fk = (mask & FXE_SWEEP) ? 0.35f : 1.0f / 1.6f;
    if (fmode) {
        float fc = fmode == 1 ? 16000.0f * pl_exp2f(filt_sm * 6.5f) : 40.0f * pl_exp2f(filt_sm * 7.0f), g;
        if (fc > 0.45f * SR) fc = 0.45f * SR;
        g = pl_tanf(PL_PI * fc * INV_SR);
        fa1 = 1.0f / (1.0f + g * (g + fk));
        fa2 = g * fa1;
        fa3 = g * fa2;
    } else {
        fic1l = fic2l = fic1r = fic2r = 0.0f;
    }
    tempo = fx_tempo < 30.0f ? 30.0f : fx_tempo;
    drv = pl_clampf(mx_drive, 0.0f, 1.0f);
    cmp = pl_clampf(mx_comp, 0.0f, 1.0f);
    vamt = pl_clampf(pl_absf(mx_verb), 0.0f, 1.0f);   /* below zero: SPACE */
    step = fx_step < 1000.0f ? 1000.0f : fx_step;

    {   /* bus: kick dry, everything else ducked by the kick */
        float d = duck;
        const float dk = 0.00025f * 44100.0f * INV_SR;
        for (i = 0; i < n; i++) {
            d += (1.0f - d) * dk;
            L[i] = kl[i] + ml[i] * d;
            R[i] = kr[i] + mr[i] * d;
        }
        duck = d;
    }

    rv_live = vamt > 0.0f || rv_sm > 0.0005f;      /* the reverb: to the second core now, when there is one */
    if (rv_live) {
        sends = (tk_send[0] & tk_send[1] & tk_send[2] & tk_send[3]) != 255;
        for (c = 0; c < ENG_NCH; c++) if (tk_vofs[c]) sends = 1;
        {   /* the master send: all of them by one amount (the tail already in there rings on) */
            const float to = rv_lv, step_w = (to - rv_lv_sm) / (float)n;
            if (sends && (rv_lv_sm < 1.0f || to < 1.0f)) {
                float g = rv_lv_sm;
                for (i = 0; i < n; i++) { g += step_w; vk[i] *= g; }
            }
            rv_lv_sm = to;
        }
        RVJ.in = sends ? vk : rv_bus;
        RVJ.wl = ml; RVJ.wr = mr;                  /* (the tracks' bus is summed: these two are free) */
        RVJ.vamt = vamt;
        RVJ.n = n;
        for (i = 0; i < n && pl_absf(RVJ.in[i]) <= 1e-5f; i++) {}
        rv_dead = i == n;                          /* nothing going in */
        if (!rv_dead) rv_still = 0;
        rv_asleep = rv_still >= (uint32_t)SR;      /* a second of that and of no tail: it stops */
        if (!rv_asleep) {
            RVJ.done = 0;
            rv_away = wk_run && !wk_lost && wk_run(reverb_job, 0);
        }
    }

    if (mask & FXE_CRUSH) {                        /* crush: sample and hold plus coarse steps */
        float ca = pl_clampf(fx_crush, 0.0f, 1.0f);
        int hold = 2 + (int)(ca * 22.0f), cc = cr_ctr;
        float q = 24.0f - ca * 20.0f, iq = 1.0f / q, cl = cr_l, crr = cr_r;
        for (i = 0; i < n; i++) {
            if (--cc <= 0) {
                cc = hold;
                cl = (float)(int32_t)(L[i] * q) * iq;
                crr = (float)(int32_t)(R[i] * q) * iq;
            }
            L[i] = cl;
            R[i] = crr;
        }
        cr_ctr = cc; cr_l = cl; cr_r = crr;
    }

    if ((mask & FXE_RING) || rg_m > 0.0f) {        /* ring mod: the carrier turns a pointer */
        float tg = (mask & FXE_RING) ? 1.0f : 0.0f, m = rg_m;
        float hz = pl_clampf(fx_ring_hz, 20.0f, 4000.0f);
        float w = PL_TWO_PI * hz * INV_SR;
        float cw = 1.0f - w * w * 0.5f, sw = w - w * w * w * (1.0f / 6.0f);
        float cc = rg_c, sn = rg_s, r;
        for (i = 0; i < n; i++) {
            float nc = cc * cw - sn * sw, g;
            m += (tg - m) * 0.005f;
            sn = sn * cw + cc * sw;
            cc = nc;
            g = 1.0f + m * (sn * 1.4f - 1.0f);
            L[i] *= g;
            R[i] *= g;
        }
        r = 1.5f - 0.5f * (cc * cc + sn * sn);     /* keep the pointer on the circle */
        rg_c = cc * r; rg_s = sn * r;
        rg_m = (tg == 0.0f && m < 0.0005f) ? 0.0f : m;
    }

    if ((mask & FXE_FUZZ) || fz_m > 0.0f) {        /* fuzz: hard clip, cheap and nasty */
        float tg = (mask & FXE_FUZZ) ? 1.0f : 0.0f, m = fz_m;
        float a, gn;
        fz_a += (pl_clampf(fx_fuzz, 0.0f, 1.0f) - fz_a) * 0.15f;
        a = fz_a; gn = 2.0f + a * a * 60.0f;
        for (i = 0; i < n; i++) {
            float l = L[i] * gn, r = R[i] * gn;
            m += (tg - m) * 0.005f;
            l = l > 1.0f ? 1.0f : (l < -1.0f ? -1.0f : l);
            r = r > 1.0f ? 1.0f : (r < -1.0f ? -1.0f : r);
            L[i] += (l * 0.55f - L[i]) * m;
            R[i] += (r * 0.55f - R[i]) * m;
        }
        fz_m = (tg == 0.0f && m < 0.0005f) ? 0.0f : m;
    }

    if (fmode == 1 && fmode_was == 0) {            /* the low-pass comes in: from where the signal is (else it
                                                    * starts at zero: a click each time a sweep passes the middle) */
        fic1l = fic1r = 0.0f;
        fic2l = L[0]; fic2r = R[0];
    }
    fmode_was = fmode;
    if (fmode == 1) {                              /* the morphing filter */
        svf_low(L, n, &fic1l, &fic2l, fa1, fa2, fa3);
        svf_low(R, n, &fic1r, &fic2r, fa1, fa2, fa3);
    } else if (fmode == 2) {
        svf_high(L, n, &fic1l, &fic2l, fa1, fa2, fa3, fk);
        svf_high(R, n, &fic1r, &fic2r, fa1, fa2, fa3, fk);
    }

    if ((mask & FXE_ECHO) || dly_fed || ec_quiet < ECN) {   /* echo: ping-pong, rings out on its own */
        int send = (mask & FXE_ECHO) != 0;
        const float ediv = fx_echo_div;
        uint32_t tgt = pl_f2u(ediv < 0.0f ? -0.001f * SR * ediv : ediv * step), w = ec_w;
        float lp = ec_lp, pk = 0.0f, sg = send ? 0.5f : 0.0f, x = ec_x;
        const float ehc = ec_hc, tin = 0.5f * ec_lv;   /* (the tracks' sends, by the amount) */
        float hz = ehc > 0.0f ? ec_hz : 0.0f;
        const float efb = ec_fb, efb2 = efb * efb, etc = ec_tc;   /* (ping-pong: a round is two repeats) */
        if (tgt > ECN - 2u) tgt = ECN - 2u;
        if (tgt < 1u) tgt = 1u;
        if (ec_d == 0u) { ec_d = tgt; x = 1.0f; }   /* (the first time) */
        if (x >= 1.0f && (tgt > ec_d + 256u || ec_d > tgt + 256u)) {   /* a new time: the old tap fades out, the new in */
            ec_o = ec_d; ec_d = tgt; x = 0.0f;
        }
        for (i = 0; i < n; i++) {
            float yd, yr, fb, wv, q;
            int ppn = 2u * ec_d <= ECN - 2u;
            if (x >= 1.0f && (i & 15) == 0 && ec_d != tgt) ec_d += ec_d < tgt ? 1u : (uint32_t)-1;   /* small moves:
                                                    * a sample at a time (the tempo as it follows a clock) */
            yd = EC_RD(w, ec_d);
            yr = ppn ? EC_RD(w, 2u * ec_d) : yd;
            fb = yr * (ppn ? efb2 : efb);
            yr *= ppn ? 0.55f : EC_MONO;
            yd *= ppn ? 1.0f : EC_MONO;
            if (x < 1.0f) {                        /* fading: the old time too */
                int ppo = 2u * ec_o <= ECN - 2u;
                float od = EC_RD(w, ec_o), orr = ppo ? EC_RD(w, 2u * ec_o) : od;
                float ofb = orr * (ppo ? efb2 : efb);
                orr *= ppo ? 0.55f : EC_MONO;
                od *= ppo ? 1.0f : EC_MONO;
                yd = od + (yd - od) * x;
                yr = orr + (yr - orr) * x;
                fb = ofb + (fb - ofb) * x;
                x += 1.0f / 1024.0f;
            }
            lp += etc * (fb - lp);
            wv = (L[i] + R[i]) * sg + dk_bus[i] * tin + (lp - hz);   /* (the punch-in, and the tracks' sends) */
            hz += ehc * (lp - hz);
            q = wv * EC_SCALE;
            q = q > 32767.0f ? 32767.0f : (q < -32767.0f ? -32767.0f : q);
            ec_buf[w] = (int16_t)q;
            if (++w >= ECN) w = 0;
            if (pl_absf(wv) > pk) pk = pl_absf(wv);
            L[i] += yd * 0.7f;
            R[i] += yr * 0.7f;
        }
        ec_w = w; ec_lp = lp; ec_hz = hz; ec_x = x > 1.0f ? 1.0f : x;
        if (pk < 0.0002f && !send) {
            if (ec_quiet < ECN && ec_quiet + (uint32_t)n >= ECN) { pl_memset(ec_buf, 0, sizeof ec_buf); ec_lp = ec_hz = 0.0f; }   /* once */
            if (ec_quiet < ECN) ec_quiet += (uint32_t)n;
        } else ec_quiet = 0;
    }

    if ((mask & FXE_SPEW) || sp_quiet < SPN * 2u) {   /* spew: feedback delay, half rate */
        int on = (mask & FXE_SPEW) != 0, ph = sp_ph, wow;
        float fset = pl_clampf(fx_spew_fb, 0.0f, 1.25f);
        float tgs = on ? 0.25f : 0.0f;             /* (two samples of L + R) / 4 */
        float tgf = on ? fset : (fset < 0.7f ? fset : 0.7f);   /* let go: it dies away */
        float dl = sp_dl, dt, lp = sp_lp, hp = sp_hp, acc = sp_acc, pv = sp_pv, ov = sp_ov;
        float sg = sp_send, fb = sp_fb, wc = sp_c, sn = sp_s, pk = 0.0f, r;
        const float wsw = 0.000228f;               /* wow: a 0.8 Hz pointer at 22 kHz */
        uint32_t sw_ = sp_w;
        if (sp_hit) {                              /* a hit: 5..15 ms */
            sp_hit = 0;
            sp_rng ^= sp_rng << 13; sp_rng ^= sp_rng >> 17; sp_rng ^= sp_rng << 5;
            sp_dt = (0.005f + 0.010f * (float)(sp_rng >> 8) * (1.0f / 16777216.0f)) * SR * 0.5f;
        }
        dt = sp_dt;
        wow = fb > 0.9f || tgf > 0.9f;             /* the pointer only turns when it bends */
        for (i = 0; i < n; i++) {
            float o;
            acc += L[i] + R[i];
            if (++ph >= 2) {
                float wpos, fr, a, b, dd, x, ax;
                uint32_t whole;
                ph = 0;
                sg += (tgs - sg) * 0.01f;
                fb += (tgf - fb) * 0.002f;
                dl += (dt - dl) * 0.05f;           /* glides to a new length in about a millisecond */
                wpos = dl;
                if (wow) {
                    float nc = wc - sn * wsw, wd = fb > 0.9f ? (fb - 0.9f) * 0.03f : 0.0f;   /* up to ~1 % */
                    sn += wc * wsw; wc = nc;
                    wpos *= 1.0f + wd * sn;
                }
                whole = pl_f2u(wpos);
                fr = wpos - (float)whole;
                a = sp_buf[(sw_ - whole) & (SPN - 1u)];
                b = sp_buf[(sw_ - whole - 1u) & (SPN - 1u)];
                dd = (a + (b - a) * fr) * (1.0f / 8000.0f);
                lp += 0.55f * (dd - lp);            /* ~2.8 kHz: the repeats get darker */
                hp += 0.03f * (lp - hp);           /* ~100 Hz: no kick build-up */
                x = (lp - hp) * fb + acc * sg;
                x = x > 1.5f ? 1.5f : (x < -1.5f ? -1.5f : x);
                x -= x * x * x * (4.0f / 27.0f);   /* soft clip: tops out at 1 */
                sp_buf[sw_ & (SPN - 1u)] = (int16_t)(x * 8000.0f);
                sw_++;
                ax = pl_absf(x);
                if (ax > pk) pk = ax;
                acc = 0.0f;
                pv = ov; ov = dd * 0.8f;
            }
            o = pv + (ov - pv) * (float)(ph + 1) * 0.5f;
            L[i] += o;
            R[i] += o;
        }
        r = 1.5f - 0.5f * (wc * wc + sn * sn);       /* keep the wow pointer on the circle */
        sp_c = wc * r; sp_s = sn * r;
        sp_w = sw_; sp_lp = lp; sp_hp = hp; sp_acc = acc; sp_pv = pv; sp_ov = ov;
        sp_send = sg; sp_fb = fb; sp_ph = ph; sp_dl = dl;
        if (pk < 0.0002f && !on) sp_quiet += (uint32_t)n; else sp_quiet = 0;
        if (sp_quiet >= SPN * 2u) {                /* rung out: clear, then sleep */
            pl_memset(sp_buf, 0, sizeof sp_buf);
            sp_lp = sp_hp = sp_acc = sp_pv = sp_ov = sp_send = sp_fb = 0.0f;
        }
    }

    if (drv > 0.001f && !(quiet(L, R, n) && drive_still(&dr_st[0]) && drive_still(&dr_st[1]))) {
        const float gi = (1.0f + drv * 7.0f) * 0.5f, dout = 1.0f / pl_ftanh(gi) * (1.0f + drv * 0.15f);
        int at, sent = 0;
        for (at = 0; at < n; at += 16) {           /* the left here, a slice at a time; the right to the second core as
                                                    * soon as it is free (the reverb may still have it) */
            float h;
            if (!sent && wk_run && !wk_lost) {
                if (rv_away == 1 && RVJ.done) rv_away = reverb_collect();
                if (rv_away != 1) {
                    DVJ.x = R; DVJ.gi = gi; DVJ.dout = dout; DVJ.n = n;
                    sent = wk_run(drive_job, 0);
                }
            }
            h = drive_side(L + at, &dr_st[0], gi, dout, n - at < 16 ? n - at : 16);
            if (h > pk_heat) pk_heat = h;
        }
        if (sent) {
            const uint32_t t = plat_ticks();
            if (wk_wait() != 0) wk_lost = 1;       /* (one block of the right side lost with it) */
            else { wk_done++; wk_busy1 += DVJ.ticks; if (DVJ.heat > pk_heat) pk_heat = DVJ.heat; }
            wk_waited += plat_ticks() - t;
        } else {
            const float h = drive_side(R, &dr_st[1], gi, dout, n);
            if (h > pk_heat) pk_heat = h;
        }
    } else {
        if (drv > 0.001f) for (i = 0; i < n; i++) L[i] = R[i] = 0.0f;   /* (asleep) */
        pl_memset(dr_st, 0, sizeof dr_st);
    }

    mfx_pre(L, R, ch_bus, &ch_live, n);                              /* DIST, CHORUS: on the sum, before the reverb */

    /* the reverb (2.2: after the drive, a return as on a desk): its tail is not crushed by the drive. Tape stop and
     * reverse come after it, so they take the tail along; the compressor comes after all of them */
    if (rv_live) {                                 /* the reverb, here or back from the second core */
        if (rv_away == 1) rv_away = reverb_collect();
        if (!sends) for (i = 0; i < n; i++) rv_bus[i] = (L[i] + R[i]) * rv_lv_sm;   /* (the next block's, or this one's) */
        if (rv_asleep && !(wk_run && !wk_lost) && !quiet(sends ? vk : rv_bus, sends ? vk : rv_bus, n)) {
            rv_asleep = rv_dead = 0;               /* one core takes this block's bus: wake on it, not a block late */
            rv_still = 0;
        }
        if (rv_asleep) {                           /* no wet; the dry as it would be */
            rv_sm = vamt;
            rv_mode = 0;                           /* (it starts clean) */
            RVJ.dry = mx_verb < 0.0f ? 1.0f - 0.5f * vamt * vamt : 1.0f;
            for (i = 0; i < n; i++) ml[i] = mr[i] = 0.0f;
        } else {
            if (!rv_away) { RVJ.in = sends ? vk : rv_bus; reverb_run(); }
            if (rv_dead && RVJ.pk < 1e-4f) rv_still += (uint32_t)n; else rv_still = 0;
        }
        for (i = 0; i < n; i++) {
            L[i] = L[i] * RVJ.dry + ml[i];
            R[i] = R[i] * RVJ.dry + mr[i];
        }
        if (!rv_asleep && RVJ.pk > pk_verb) pk_verb = RVJ.pk;
    } else {
        pl_memset(rv_bus, 0, sizeof rv_bus);
    }
    mfx_post(L, R, ph_bus, &ph_live, n);                             /* PHASER, after the reverb */

    /* tape stop and reverse (2.2: last, after the reverb): they take the whole sound, the hall's tail included */
    {   /* capture the mix for tape stop and reverse, only while they may be asked for */
        uint32_t cw0 = cap_w;
        int capnow = cap_on || (mask & (FXE_TAPE | FXE_REV)) || fx_mix > 0.0f;
        int want_tape = (mask & FXE_TAPE) != 0, want_rev = (mask & FXE_REV) != 0;
        float target;
        if (capnow) {
            uint32_t ci = cw0 % PL_CAPN;
            for (i = 0; i < n; i++) {
                int16_t *cp = &cap[ci * 2u];
                cp[0] = to_cap(L[i]);
                cp[1] = to_cap(R[i]);
                if (++ci >= PL_CAPN) ci = 0;
            }
            cap_w = cw0 + (uint32_t)n;
            if (cap_count < PL_CAPN) cap_count += (uint32_t)n;
        } else {
            cap_count = 0;                         /* what is left in there is old */
        }
        if (want_tape && !tape_on) { tape_on = 1; tape_lag = 0.0f; tape_el = 0.0f; }
        if (!want_tape) tape_on = 0;
        if (want_rev && !rev_on) { rev_on = 1; rev_anchor = cw0 + 1u; rev_k = 0; }
        if (!want_rev) rev_on = 0;
        if (tape_on) last_mode = 1; else if (rev_on) last_mode = 2;
        target = (tape_on || rev_on) ? 1.0f : 0.0f;
        if (target > 0.0f || fx_mix > 0.0f) {
            float tape_len = (fx_tape_sec < 0.05f ? 0.05f : fx_tape_sec) * SR, mixv = fx_mix;
            /* a brake of T samples ends up T / 2 behind: never longer than the capture holds */
            int rdiv = fx_rev_div < 1 ? 1 : fx_rev_div;
            uint32_t rev_len = pl_f2u((float)rdiv * SR * 15.0f / tempo);
            const float mk = 0.01f * 44100.0f * INV_SR;
            if (tape_len > 2.0f * (float)(PL_CAPN - 64)) tape_len = 2.0f * (float)(PL_CAPN - 64);
            if (rev_len > PL_CAPN - 2048u) rev_len = PL_CAPN - 2048u;
            if (rev_len < 512u) rev_len = 512u;
            if (last_mode == 1) {                  /* tape: the platter slows down linearly */
                float inv = 1.0f / tape_len;
                for (i = 0; i < n; i++) {
                    uint32_t cw = cw0 + (uint32_t)i + 1u;
                    float rate, g;
                    mixv += (target - mixv) * mk;
                    if (mixv <= 0.0005f) { mixv = 0.0f; continue; }
                    rate = 1.0f - tape_el * inv;
                    if (rate < 0.0f) rate = 0.0f;
                    tape_lag += 1.0f - rate;
                    tape_el += 1.0f;
                    if (tape_lag > (float)(PL_CAPN - 8)) tape_lag = (float)(PL_CAPN - 8);
                    g = rate * 6.0f; if (g > 1.0f) g = 1.0f;
                    if (tape_lag + 4.0f >= pl_u2f(cap_count)) g = 0.0f;   /* older than the capture */
                    L[i] += (cap_read_back(cw, 0, tape_lag) * g - L[i]) * mixv;
                    R[i] += (cap_read_back(cw, 1, tape_lag) * g - R[i]) * mixv;
                }
            } else {                               /* reverse: the last chunk backwards, re-anchored */
                for (i = 0; i < n; i++) {
                    uint32_t cw = cw0 + (uint32_t)i + 1u, idx;
                    float w = 1.0f / CAPS;
                    mixv += (target - mixv) * mk;
                    if (mixv <= 0.0005f) { mixv = 0.0f; continue; }
                    if (rev_k >= rev_len) { rev_k = 0; rev_anchor = cw; }
                    idx = (rev_anchor - 1u - rev_k) % PL_CAPN;
                    if (rev_k < 256u) w = (float)rev_k * (1.0f / (256.0f * CAPS));
                    if (rev_len - rev_k < 256u) w = (float)(rev_len - rev_k) * (1.0f / (256.0f * CAPS));
                    if (cw - rev_anchor + rev_k + 1u >= cap_count) w = 0.0f;   /* not captured */
                    L[i] += ((float)cap[idx * 2u] * w - L[i]) * mixv;
                    R[i] += ((float)cap[idx * 2u + 1u] * w - R[i]) * mixv;
                    rev_k++;
                }
            }
            fx_mix = mixv;
        }
    }

    stereo_fx(L, R, n, &sfx[ENG_NCH], (float)(100 + tk_wd[ENG_NCH]) * 0.01f, (float)tk_sz[ENG_NCH] * 0.01f);   /* the master's */
    bass_mono(L, R, n);

    /* the compressor, last: it takes the punch-ins, the delay and the reverb, and tape stop and reverse */
    {
    const int on = cmp > 0.001f || mx_cgain != 0.0f;
    if (!tl_ready) tl_reset();
    if (on && c_gain > 0.999f && c_env < 1e-7f && quiet(L, R, n)) {   /* nothing to do */
        c_env = 0.0f; c_grdb = 0.0f; c_gain = c_target = 1.0f;
        tl_reset();
        c_hl = c_hxl = c_hr = c_hxr = 0.0f;
        for (i = 0; i < n; i++) L[i] = R[i] = 0.0f;
    } else if (on) {                               /* stereo-linked, soft knee (dbx "Over Easy") */
        const float thr = comp_threshold(cmp), slope = cmp > 0.001f ? comp_slope(cmp) : 0.0f;
        const float blk_ms = 16000.0f * INV_SR;    /* the reduction moves every 16 samples, at so many ms a dB */
        const float up = blk_ms / pl_maxf(mx_catk, 0.01f), down = blk_ms / pl_maxf(mx_crel, 0.01f);
        const float k_rms = INV_SR / (0.010f + INV_SR);
        const float k_lim = INV_SR / (0.050f + INV_SR);   /* the limiter lets go in 50 ms */
        const float hc = 1.0f - PL_TWO_PI * 90.0f * INV_SR;   /* its ears cut below ~90 Hz: a sub no longer pumps the mix */
        const float kg = 0.02f * 44100.0f * INV_SR;
        float env = c_env, gain = c_gain, tgt = c_target, grdb = c_grdb, make, heard = 0.0f;
        float hl = c_hl, hxl = c_hxl, hr = c_hr, hxr = c_hxr;
        float rat = c_rat, rr;
        if (c_sd + c_ss > 1e-6f) {                 /* drums only: 1, exactly as before the synths */
            float t = c_sd / (c_sd + c_ss);
            rat += (t - rat) * (t < rat ? 0.6f : 0.15f);
        }
        c_rat = rat;
        rr = rat * rat;
        /* the knob's make-up is the drum bus's: the synths' share of the mix does not push the output clip. GAIN is
         * the whole output's */
        make = cmp > 0.001f ? 1.0f + (pl_exp2f(comp_makeup(cmp) / 6.0206f) - 1.0f) * rat : 1.0f;
        make *= pl_exp2f(mx_cgain / 6.0206f);
        for (i = 0; i < n; i++) {
            float al, ar, a, g;
            hl = hc * (hl + L[i] - hxl); hxl = L[i];
            hr = hc * (hr + R[i] - hxr); hxr = R[i];
            al = hl * hl; ar = hr * hr;
            a = (al > ar ? al : ar) * rr;
            env += (a - env) * k_rms;              /* RMS: 10 ms */
            if ((i & 15) == 0) {
                const float d = comp_gr_db(3.0103f * pl_log2f(env + 1e-12f), thr, slope) - grdb;
                if (env > heard) heard = env;
                grdb += d > 0.0f ? pl_minf(d, up) : pl_maxf(d, -down);
                tgt = grdb > 0.001f ? pl_exp2f(-grdb / 6.0206f) : 1.0f;
            }
            gain += (tgt - gain) * kg;
            g = gain * make;
            L[i] *= g;
            R[i] *= g;
            {
                const float lim = tl_step(&L[i], &R[i], k_lim);
                if (1.0f - gain * lim > pk_gr) pk_gr = 1.0f - gain * lim;
            }
        }
        c_hl = hl; c_hxl = hxl; c_hr = hr; c_hxr = hxr;
        c_env = env; c_gain = gain; c_target = tgt; c_grdb = grdb;
        if (heard > mt_cin) mt_cin = heard;
    } else {
        c_gain = 1.0f; c_grdb = 0.0f; c_env = 0.0f;
        for (i = n > TL_N ? n - TL_N : 0; i < n; i++) {    /* the delay stays filled: no gap when it comes on */
            tl_l[tl_w] = L[i]; tl_r[tl_w] = R[i];
            tl_w = (uint8_t)((tl_w + 1) & (TL_N - 1));
        }
    }
    }

    if (not_finite(L[n - 1]) || not_finite(R[n - 1]) || not_finite(c_env)) {   /* see panic_reset */
        panic_reset();
        for (i = 0; i < n; i++) L[i] = R[i] = 0.0f;
    }

    {   /* volume, soft clip, MASTER, out */
        float vol = mx_vol, ms = master_sm, mt = mx_master;
        const float mk = 0.002f * 44100.0f * INV_SR;
        if (sync_on) {                             /* left: sync pulses, right: the drums in mono */
            int cl = clk_left, clen = (int)(CLKLEN_S * SR);
            for (i = 0; i < n; i++) {
                float m = (L[i] + R[i]) * 0.5f * vol;
                ms += (mt - ms) * mk;
                if (pl_absf(m) > pk_out) pk_out = pl_absf(m);
                if (i == clk_at) cl = clen;
                outl[i] = cl > 0 ? sync_level : 0.0f;
                if (cl > 0) cl--;
                outr[i] = pl_ftanh(m * 0.6f) * 0.9766f * (master_split ? 1.0f : ms);
            }
            clk_left = cl;
        } else {
            clk_left = 0;
            for (i = 0; i < n; i++) {
                float l = L[i] * vol, r = R[i] * vol, a = pl_absf(l) > pl_absf(r) ? pl_absf(l) : pl_absf(r);
                ms += (mt - ms) * mk;
                if (a > pk_out) pk_out = a;
                {
                    float g = master_split ? 1.0f : ms;
                    outl[i] = pl_ftanh(l * 0.6f) * 0.9766f * g;
                    outr[i] = pl_ftanh(r * 0.6f) * 0.9766f * g;
                }
            }
        }
        master_sm = ms;
        if (sc_ch == ENG_SCOPE_MIX + 1 || sc_ch == ENG_SCOPE_LR + 1) scope_mix(L, R, vol, n);
    }
    if (pk_out > mt_out) mt_out = pk_out;
    if (pk_gr > mt_gr) mt_gr = pk_gr;
    if (pk_heat > mt_heat) mt_heat = pk_heat;
    if (pk_verb > mt_verb) mt_verb = pk_verb;
    g_clock += (uint32_t)n;
}

void eng_render(float *left, float *right, int n)
{
    int done = 0, c;
    for (c = 0; c < ENG_NCH; c++)
        if (rel_req[c]) {                          /* a held note lets go: after the length a step would have given it at least */
            const float el = (float)(int32_t)(g_clock - note_at[c]) * INV_SR, mn = len_steps(note_len[c]) * 15.0f / fx_tempo;
            rel_req[c] = 0;
            voices[c].vgate = el < mn ? (int32_t)((mn - el) * SR) : 0;
            if (note_gate[c] > 1e8f) note_gate[c] = el < mn ? mn : el;
        }
    while (q_read != q_write && n_pend < PEND) {
        pend[n_pend++] = queue[q_read];
        PL_BARRIER();
        q_read = (q_read + 1u) & (QSIZE - 1u);
    }
    fired = due_notes = drums_due = 0;
    {   /* the notes due in this buffer (one whose time is past counts too) */
        int i;
        for (i = 0; i < n_pend; i++)
            if (pend[i].kind == 0 && (int32_t)(pend[i].time - g_clock) < n) {
                due_notes++;
                if (pend[i].ch >= ENG_NTRK - 1) drums_due++;
            }
    }
    while (done < n) {
        int k = n - done;
        if (k > BLK) k = BLK;
        stem_off = done;
        render_block(left + done, right + done, k);
        done += k;
    }
}

/* ------------------------------------------------------------ main-loop side */

static void make_core(patch_t *o, int ch, const float *a);
static void make_patch(patch_t *o, int ch, const float *a, const uint8_t *x)   /* x: the ENG_NX bytes, 0 none */
{
    static const uint8_t NONE[ENG_NX] = {0};
    if (!x) x = NONE;
    make_core(o, ch, a);
    o->vsus = (float)x[X_SUS] * (1.0f / 127.0f);
    o->vrel = env_s(x[X_REL]);
    o->vatk = atk_s(x[X_ATK]);
    o->vtype = x[X_FTYPE];
    o->vhz = vcf_hz(127 - x[X_CUT]);             /* (stored from the top: 0 is open) */
    o->vq = vcf_q(x[X_RES]);
    o->voct = vcf_oct(x[X_ENV]);
    /* (a classic drum's second filter is its noise filter, in its 18 values) */
    o->f2t = (uint8_t)((o->wave == PL_SYNTH || o->wave == PL_ENGINE || o->wave == PL_LXR) && x[X_F2TYPE] <= 7 ? x[X_F2TYPE] : 0);
    o->f2hz = vcf_hz(127 - x[X_F2CUT]);
    o->f2q = vcf_q(x[X_F2RES]);
    o->f2oct = vcf_oct(x[X_F2ENV]);
    /* (0: the voice's usual: a synth's filter; a drum's noise, an LXR's pitch and Plaits' timbre are their own, in
     * their values) */
    o->e2knob = x[X_E2DEST] >= E2_XKNOB ? (uint8_t)(x[X_E2DEST] - E2_XKNOB) : 0;
    if (o->e2knob >= (o->wave == PL_LXR ? LXR_NPARAM : HORT_NKNOB)) o->e2knob = 0;
    o->e2dest = (uint8_t)(x[X_E2DEST] >= E2_XKNOB ? E2_KNOB : x[X_E2DEST] ? (x[X_E2DEST] <= E2_N ? x[X_E2DEST] - 1 : E2_OFF)
                          : o->wave == PL_SYNTH && (x[X_E2DEP] || x[X_E2DEC]) ? E2_CUT1 : E2_OFF);
    o->e2atk = atk_s(x[X_E2ATK]);
    o->e2dec = env_s(x[X_E2DEC]);
    o->e2dep = (float)(int8_t)x[X_E2DEP] * (1.0f / 127.0f);
    if (o->wave == PL_ENGINE && o->model == HORT_ACID)      /* its filter is on by itself: 0 low, 4 off */
        o->vtype = (uint8_t)(x[X_FTYPE] == 0 ? 1 : x[X_FTYPE] == 4 ? 0 : x[X_FTYPE]);
    if (o->vtype >= 5) {                         /* in place of the voice's own filter */
        if (o->wave == PL_SYNTH) o->fmode = 3;
        if (o->wave == PL_LXR) o->lx[LXR_P_FTYPE] = 7;
    }
}
static void make_core(patch_t *o, int ch, const float *a)
{
    patch_t p;
    float q[18];
    pl_memset(&p, 0, sizeof p);
    if (a[0] > 5.5f) {                             /* an LXR voice (see PL_LXR) */
        int i;
        p.wave   = PL_LXR;
        p.model  = (uint8_t)lxr_type(a);
        p.open   = lxr_kind(a) == LXR_OPENHAT;
        for (i = 0; i < LXR_NPARAM; i++) {
            const lxr_param_t *d = lxr_param(p.model, i);
            p.lx[i] = (uint8_t)pl_clampi(lxr_get(a, i), d->min, d->max);
        }
        p.level  = pl_clampf(a[17], 0.0f, 1.5f);
        p.chs = pl_clampf(a[15], 0.0f, 1.0f); p.phs = pl_clampf(a[16], 0.0f, 1.0f);
        *o = p;
        return;
    }
    if (a[0] > 3.5f) {                             /* an engine voice (see PL_ENGINE) */
        int i;
        for (i = 0; i < 18; i++) q[i] = a[i];
        hort_upgrade(q);
        a = q;
        p.wave   = PL_ENGINE;
        p.model  = (uint8_t)pl_clampf(a[1], 0, HORT_NMODEL - 1);
        if (!hort_usable(p.model)) p.model = 0;
        for (i = 0; i < HORT_NKNOB; i++) p.k[i] = (int16_t)pl_floorf(pl_clampf(a[2 + i], -128.0f, 127.0f) + 0.5f);
        p.dist   = hort_has_drive(p.model) ? 0.0f : pl_clampf(a[14], 0.0f, 1.0f);
        p.level  = pl_clampf(a[17], 0.0f, 1.5f);
        p.chs = pl_clampf(a[15], 0.0f, 1.0f); p.phs = pl_clampf(a[16], 0.0f, 1.0f);
        *o = p;
        return;
    }
    if (a[0] > 2.5f) {                             /* a synth voice (see PL_SYNTH) */
        p.wave   = PL_SYNTH;
        p.freq   = pl_clampf(a[1], 16.0f, 4200.0f);
        p.oatk   = pl_clampf(a[2], 0.0f, 2.0f);
        p.odec   = pl_clampf(a[3], 0.01f, 8.0f);
        p.mmode  = (uint8_t)pl_clampf(a[4], 0, 3);
        p.mrate  = pl_clampf(a[5], 0.0f, 1.0f);
        p.mamt   = pl_clampf(a[6], 0.0f, 1.0f);
        p.fmode  = (uint8_t)pl_clampf(a[7], 0, 3);
        p.nfreq  = pl_clampf(a[8], 30.0f, 16000.0f);
        p.nq     = pl_clampf(a[9], 0.5f, 12.0f);
        p.fenv   = pl_clampf(a[10], -4.0f, 6.0f);
        p.nshape = 0;
        p.natk   = pl_clampf(a[11], 0.0f, 1.0f);
        p.ndec   = pl_clampf(a[12], 0.005f, 4.0f);
        p.mix    = pl_clampf(a[13], 0.0f, 1.0f);
        p.dist   = pl_clampf(a[14], 0.0f, 1.0f);
        p.level  = pl_clampf(a[17], 0.0f, 1.5f);
        p.chs = pl_clampf(a[15], 0.0f, 1.0f); p.phs = pl_clampf(a[16], 0.0f, 1.0f);
        p.ngain  = 1.0f;
        *o = p;
        return;
    }
    p.fenv   = 0.0f;
    p.wave   = (uint8_t)pl_clampf(a[0], 0, 2);
    p.freq   = pl_clampf(a[1], 10.0f, 12000.0f);
    p.oatk   = pl_clampf(a[2], 0.0f, 1.0f);
    p.odec   = pl_clampf(a[3], 0.003f, 6.0f);
    p.mmode  = (uint8_t)pl_clampf(a[4], 0, 2);
    p.mrate  = pl_clampf(a[5], 0.002f, 16000.0f);
    p.mamt   = pl_clampf(a[6], -48.0f, 72.0f);
    p.fmode  = (uint8_t)pl_clampf(a[7], 0, 2);
    p.nfreq  = pl_clampf(a[8], 30.0f, 16000.0f);
    p.nq     = pl_clampf(a[9], 0.3f, 8.0f);
    p.nshape = (uint8_t)pl_clampf(a[10], 0, 2);
    p.natk   = pl_clampf(a[11], 0.0f, 1.0f);
    p.ndec   = pl_clampf(a[12], 0.003f, 6.0f);
    p.mix    = pl_clampf(a[13], 0.0f, 1.0f);
    p.dist   = pl_clampf(a[14], 0.0f, 1.0f);
    p.level  = pl_clampf(a[17], 0.0f, 1.5f);
    p.chs = pl_clampf(a[15], 0.0f, 1.0f); p.phs = pl_clampf(a[16], 0.0f, 1.0f);
    /* The Playdate build ran kick, snare and perc sounds that are not bright at half the rate: their
     * low- and band-passed noise had twice the power density in band (+3 dB). The kits were voiced
     * with that, so it is kept: those sounds' noise is +3 dB here. (High-passed noise came out the
     * same either way.) */
    {
        int full = (p.mix > 0.3f && p.fmode != 0 && p.nfreq >= 5000.0f) || (p.mix < 0.7f && p.freq >= 3000.0f);
        p.ngain = (ch != 2 && !full && p.fmode != 2) ? 1.41421356f : 1.0f;
    }
    *o = p;
}

void eng_set_kit_source(const void *base, int stride, int offset)
{
    kit_stride = stride;
    kit_off = offset;
    PL_BARRIER();
    kit_src = (const uint8_t *)base;
}

void eng_set_slide(int ch, float slide01)    /* 10 ms .. 1 s to get there */
{
    if (ch >= 0 && ch < ENG_NCH)
        sl_tau[ch] = slide01 > 0.0f ? 0.01f * pl_exp2f(6.644f * pl_clampf(slide01, 0.0f, 1.0f)) * (1.0f / 3.0f) : 0.0f;
}

void eng_init(float sample_rate)
{
    sl_has = 0;
    SR = sample_rate > 8000.0f ? sample_rate : 44100.0f;
    INV_SR = 1.0f / SR;
    hort_reset();                    /* (the engines' shared buffer is not zeroed at start) */
    pl_memset(sp_buf, 0, sizeof sp_buf);   /* (nor is the spew line) */
    lxr_reset();
    eng_set_space(0.55f, 0.4f, 0.0f, 0.0f, 0.0f, 0.0f);
    ec_lv = 1.0f;
    pl_memset(rv_mph, 0, sizeof rv_mph); rv_mode = 0; rv_lpi = rv_h2 = rv_h2x = 0.0f;   /* (the pool is not set) */
    pl_memset(dr_st, 0, sizeof dr_st);
    c_hl = c_hxl = c_hr = c_hxr = 0.0f;
    rv_set_decay(0.0f, 0);
}


static uint8_t sm_k[ENG_NMOD] PL_POOL;
static uint16_t sm_at PL_POOL;
static int8_t sm_v[ENG_NMOD] PL_POOL, sm_ds PL_POOL, sm_vs PL_POOL;
static int16_t sm_ref PL_POOL;                     /* 1 + the sound lock's preset, 0 none */
void eng_hit_mod(const uint8_t *k, const int8_t *v)
{
    pl_memcpy(sm_k, k, sizeof sm_k);
    pl_memcpy(sm_v, v, sizeof sm_v);
}
void eng_hit_locks(int at, int sref, int dsend, int vsend)
{
    sm_at = (uint16_t)at; sm_ref = (int16_t)(sref + 1);
    sm_ds = (int8_t)dsend; sm_vs = (int8_t)vsend;
}
static uint8_t sm_len;
void eng_hit_len(int len) { sm_len = (uint8_t)len; }
void eng_trigger(int ch, int snd, uint32_t when, float vol, float pitch, float decmul, float modamt,
                 float modrate, float pan, float xfm, float tone, int morph_to, float morph_amt, int bank)
{
    eng_event_t e;
    e.time = when;
    e.kind = 0;
    e.bank = (uint8_t)(bank < 0 || bank >= ENG_NBANK ? 0 : bank);
    e.ch = (uint8_t)ch;
    e.snd = (uint8_t)snd;
    e.vol = vol; e.pitch = pitch; e.decmul = decmul; e.modamt = modamt; e.modrate = modrate;
    e.pan = pan; e.xfm = xfm; e.tone = tone;
    e.mto = (uint8_t)(morph_to < 0 || morph_to >= ENG_NSND ? snd : morph_to);
    e.mamt = morph_amt;
    pl_memcpy(e.smk, sm_k, sizeof e.smk);
    pl_memcpy(e.smv, sm_v, sizeof e.smv);
    e.lk = sm_at; e.sref = (int16_t)(sm_ref - 1); e.ds = sm_ds; e.vs = sm_vs;
    e.glen = sm_len;
    pl_memset(sm_k, 0, sizeof sm_k);
    sm_at = 0; sm_ref = 0; sm_ds = sm_vs = 0; sm_len = 0;
    eng_push(&e);
}

void eng_sync_pulse(uint32_t when)
{
    uint32_t w = ck_write, next = (w + 1u) & (CKQ - 1u);
    if (next == ck_read) return;
    ck_time[w] = when;
    PL_BARRIER();
    ck_write = next;
}

void eng_midi_clock(uint32_t when, uint8_t st)
{
    uint32_t w = mr_write, next = (w + 1u) & (MRQ - 1u);
    if (next == mr_read) return;
    mr_time[w] = when;
    mr_st[w] = st;
    PL_BARRIER();
    mr_write = next;
}
void eng_midi_clock_stop(void) { mr_stop = 1; }

void eng_set_fx(int mask) { fx_mask = mask; }
void eng_set_filter(float f) { fx_filter = f; }
void eng_set_tempo(float bpm) { fx_tempo = bpm; }
void eng_set_capture(int on) { cap_on = on != 0; }
void eng_set_sync_out(int on) { sync_on = on != 0; }
int eng_sync_out(void) { return sync_on; }
void eng_set_fx_values(float crush01, float tape_sec, int rev_16ths, float fuzz01, float echo_16ths,
                       float spew_fb, float ring_hz, int sweep_16ths, uint32_t anchor, float samples_per_16th)
{
    fx_crush = crush01; fx_tape_sec = tape_sec; fx_rev_div = rev_16ths; fx_fuzz = fuzz01;
    fx_echo_div = echo_16ths; fx_spew_fb = spew_fb; fx_ring_hz = ring_hz; fx_swp_div = sweep_16ths;
    fx_anchor = anchor; fx_step = samples_per_16th;
}
void eng_set_track(int ch, float gain, float pan, float drive01, float send01)
{
    if (ch < 0 || ch >= ENG_NCH) return;
    tk_gain[ch] = (uint8_t)(pl_clampf(gain, 0.0f, 1.0f) * 255.0f + 0.5f);
    tk_pan[ch] = (int8_t)(pl_clampf(pan, -1.0f, 1.0f) * 127.0f + (pan < 0.0f ? -0.5f : 0.5f));
    tk_drv[ch] = (uint8_t)(pl_clampf(drive01, 0.0f, 1.0f) * 255.0f + 0.5f);
    tk_send[ch] = (uint8_t)(pl_clampf(send01, 0.0f, 1.0f) * 255.0f + 0.5f);
}

void eng_set_stereo(int ch, float width, float stz)
{
    if (ch < 0 || ch > ENG_NCH) return;
    tk_wd[ch] = (int8_t)(pl_clampf(width, 0.0f, 2.0f) * 100.0f + 0.5f - 100.0f);
    tk_sz[ch] = (uint8_t)(pl_clampf(stz, 0.0f, 1.0f) * 100.0f + 0.5f);
}

void eng_set_echo_level(float g01) { ec_lv = pl_clampf(g01, 0.0f, 1.0f); }
void eng_set_comp(float atk, float rel, float gain_db) { mx_catk = atk; mx_crel = rel; mx_cgain = gain_db; }
void eng_set_verb_level(float g01) { rv_lv = pl_clampf(g01, 0.0f, 1.0f); }
void eng_set_space(float dly_fb, float dly_lp, float dly_hp, float verb_rt, float verb_tone, float verb_hp)
{
    ec_hc = pl_clampf(dly_hp, 0.0f, 0.5f); rv_hc = pl_clampf(verb_hp, 0.0f, 0.5f);
    ec_fb = pl_clampf(dly_fb, 0.0f, 0.95f); ec_tc = pl_clampf(dly_lp, 0.02f, 1.0f);
    rv_rt = pl_clampf(verb_rt, 0.0f, 30.0f); rv_tone = pl_clampf(verb_tone, -0.5f, 0.5f);
}

void eng_set_delay_send(int ch, float send01)
{
    if (ch >= 0 && ch < ENG_NCH) tk_dly[ch] = (uint8_t)(pl_clampf(send01, 0.0f, 1.0f) * 255.0f + 0.5f);
}

void eng_track_peaks(float *p)
{
    int c;
    for (c = 0; c < ENG_NCH; c++) { p[c] = tk_pk[c]; tk_pk[c] = 0.0f; }
}

void eng_set_mix(float vol_gain, float comp01, float drive01, float verb01)
{
    mx_vol = vol_gain; mx_comp = comp01; mx_drive = drive01; mx_verb = verb01;
}
void eng_set_master(float gain) { mx_master = gain; }
void eng_set_master_split(int on) { master_split = (uint8_t)(on != 0); }
float eng_master_now(void) { return mx_master; }

void eng_note_load(float ld)
{
    if (ld < 0.0f || ld > 4.0f) return;
    if (ld > mt_load) mt_load = ld;
    if (ld > 1.0f) mt_over++;
    mt_busy += ld;
    mt_span += 1.0f;
}

void eng_meter_levels(eng_meter_t *m)
{
    m->out = mt_out; m->gr = mt_gr; m->heat = mt_heat; m->verb = mt_verb; m->cin = mt_cin;
    mt_cin = 0.0f;
    mt_out = mt_gr = mt_heat = mt_verb = 0.0f;
}

void eng_meter(eng_meter_t *m)
{
    m->out = mt_out; m->gr = mt_gr; m->heat = mt_heat; m->verb = mt_verb; m->cin = mt_cin;
    m->load_peak = mt_load;
    m->load_avg = mt_span > 0.0f ? mt_busy / mt_span : 0.0f;
    m->over = mt_over;
    m->core[0] = mt_cn ? mt_c0 / (float)mt_cn : 0.0f;
    m->core[1] = mt_cn ? mt_c1 / (float)mt_cn : 0.0f;
    mt_c0 = mt_c1 = 0.0f;
    mt_cn = 0;
    mt_load = mt_busy = mt_span = 0.0f;
    mt_over = 0;
}
