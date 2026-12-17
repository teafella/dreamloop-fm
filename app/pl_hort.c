/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: Hortator's drum engines behind pl_hort.h. This file is what its sources (app/hort/, DEADACTIVE
 * and Hügelton Instruments, GPL-3.0-only; ports of Mutable Instruments and DaisySP code, MIT) compile against:
 * a trimmed track and voice, and the model table without the SAMPLE model. */
#include <stdint.h>
#include "pl_hort.h"
#include "pl_plaits.h"
#include "pl_port.h"
#include "pl_math.h"

#if defined(__clang__)
#pragma clang diagnostic ignored "-Wdouble-promotion"     /* constants folded at compile time */
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#endif

#define HORT_POOL PL_POOL
#define HORT_NOINLINE __attribute__((noinline))
#define memset(d, v, n) pl_memset((d), (v), (n))

#include "hort/hort_tables.h"
#include "hort/dm_state.h"

typedef hort_knob_t param_desc_t;
enum { F_INT = HF_INT, F_PCT = HF_PCT, F_SEMI = HF_SEMI, F_ENUM = HF_ENUM };
#define PD(l, f, mn, mx, df) {l, f, mn, mx, df}
#define PE(l, n, df) {l, F_ENUM, 0, (int8_t)(sizeof(n) / sizeof(n[0]) - 1), df}   /* (hort_knob_names has n) */
enum { P_E0, P_E1 };                     /* the track's parameters are the engine's eight knobs alone */

typedef struct { int32_t a1, a2, a3, k; } dsvf_t;
typedef struct {                         /* core.h's dvoice_t, without sample playback */
    uint8_t active, vel;
    uint32_t age, t;
    uint32_t ph[3], inc[3];
    int32_t env[3];
    uint32_t k[3];
    dsvf_t c[2];
    int32_t f[4];
    int32_t x[4];
    int32_t rng;
    int32_t last;
    dm_state_t ms;
} dvoice_t;
typedef struct track {
    int16_t p[HORT_NKNOB];
    int8_t nt, fine;
    uint8_t slot;
    int32_t wow, dtail;
} track_t;
typedef struct {
    const char *name;
    uint8_t voices, choke;
    param_desc_t edit[HORT_NKNOB];
    void (*trigger)(struct track *t, dvoice_t *v);
    void (*render)(struct track *t, dvoice_t *v, int32_t *out, uint32_t n);
    uint8_t weight;
    void (*glide)(struct track *t, dvoice_t *v);
    void (*gate)(struct track *t, dvoice_t *v, int open);
} dmodel_t;

#include "hort/dsp.c"

/* eng_sample.c: 2^(d16 / 192), Q16 (d16 in 1/16 semitones, >= -3072) */
static uint32_t pow2_q16(int32_t d16)
{
    uint32_t u = (uint32_t)(d16 + 192 * 16), oct = u / 192u;
    uint32_t r = PITCH_OCT[u % 192u] / (PITCH_OCT[0] >> 16);
    return oct >= 16u ? r << (oct - 16u) : r >> (16u - oct);
}
#include "hort/dm_dsp.c"
#include "hort/phys_dsp.c"
#include "hort/dm_kick.c"
#include "hort/dm_snare.c"
#include "hort/dm_metal.c"
#include "hort/dm_perc.c"
#include "hort/dm_memb.c"
#include "hort/dm_fm.c"
#include "hort/dm_ktrx.c"
#include "hort/dm_sdtrx.c"
#include "hort/dm_xttrx.c"
#include "hort/dm_trxn.c"
#include "hort/dm_rstrx.c"
#include "hort/dm_trxm.c"
#include "hort/dm_trxcb.c"
#include "hort/dm_cltrx.c"
#include "hort/dm_b2trx.c"
#include "hort/dm_bdefm.c"
#include "hort/dm_efmn.c"
#include "hort/dm_efmm.c"
#include "hort/dm_acid.c"
#include "hort/dm_wtab.c"

/* dmodels.c's order; the hole plays nothing; WAVE (model HORT_WTAB, after Plaits') last */
static const dmodel_t DMODELS[HORT_NHORT + 1] = {
    DM_K808_DEF, DM_K909_DEF, DM_S808_DEF, DM_S909_DEF, DM_C808_DEF, DM_C909_DEF, DM_HATC_DEF, DM_HATO_DEF,
    DM_CYMB_DEF, DM_COWB_DEF, DM_TOM_DEF, DM_CONGA_DEF, DM_RIM_DEF, DM_CLAVE_DEF,
#define HOLE {"-", 1, 0, {{0, 0, 0, 0, 0}}, 0, 0, 0, 0, 0}
    HOLE, HOLE, HOLE, HOLE, HOLE, HOLE, HOLE, DM_MEMB_DEF, DM_FM_DEF,
    DM_ACID_DEF, DM_KTRX_DEF, DM_SDTRX_DEF, DM_XTTRX_DEF, DM_XCTRX_DEF, DM_CPTRX_DEF, DM_RSTRX_DEF, DM_CBTRX_DEF,
    DM_CHTRX_DEF, DM_OHTRX_DEF, DM_CYTRX_DEF, DM_MATRX_DEF, DM_CLTRX_DEF, DM_B2TRX_DEF, DM_BDEFM_DEF,
    DM_SDEFM_DEF, DM_XTEFM_DEF, DM_CPEFM_DEF, DM_RSEFM_DEF, DM_CBEFM_DEF, DM_HHEFM_DEF, DM_CYEFM_DEF,
    DM_WTAB_DEF,
};

typedef struct {
    track_t t;
    dvoice_t v;
    int32_t buf[CTL];                    /* the engines render whole control blocks */
    int32_t gate;                        /* samples until a gated note is let go, 0: let go */
    uint8_t model, rd;                   /* rd: the next sample of buf, CTL: used up */
} slot_t;
static slot_t slots[HORT_NSLOT] PL_POOL;
static uint32_t hits PL_POOL;

/* the model's place in DMODELS, -1: it is not one of them (a hole, a Plaits engine) */
static int dmi(int m) { return m == HORT_WTAB ? HORT_NHORT : m >= 0 && m < HORT_NHORT && (m < 14 || m > 20) ? m : -1; }
static int usable(int m) { return dmi(m) >= 0; }   /* a Hortator model, or WAVE */
static int plaits(int m) { return m >= HORT_PLAITS && m < HORT_WTAB; }
int hort_usable(int m) { return usable(m) || plaits(m); }
const char *hort_name(int m) { return plaits(m) ? plts_name(m - HORT_PLAITS) : usable(m) ? DMODELS[dmi(m)].name : "-"; }
const hort_knob_t *hort_knob(int m, int i)
{
    static const hort_knob_t NONE = {"-", 0, 0, 0, 0};     /* (a model has 8 knobs, WAVE 12: the rest are empty) */
    const hort_knob_t *k = plaits(m) ? plts_knob(m - HORT_PLAITS, i) : &DMODELS[usable(m) ? dmi(m) : 0].edit[(unsigned)i < HORT_NKNOB ? i : 0];
    return k->label ? k : &NONE;
}
const char *const *hort_knob_names(int m, int i)
{
    return m == HORT_FM && i == 3 ? N_FMRATIO : m == HORT_ACID && i == 6 ? N_ACIDWAVE : 0;   /* RATIO, WAVE */
}

static const uint8_t CAT_ANALOG[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, HORT_ACID, HORT_SKIN};
static const uint8_t CAT_TRX[13] = {24, 36, 25, 26, 27, 28, 29, 30, 35, 31, 32, 33, 34};
static const uint8_t CAT_EFM[9] = {37, 38, 39, 40, 41, 42, 43, 44, 22};
int hort_cat_n(int cat) { return cat == HCAT_ANALOG ? 16 : cat == HCAT_TRX ? 13 : cat == HCAT_EFM ? 9 : cat == HCAT_WAVE ? 1 : 24; }
int hort_cat_model(int cat, int i)
{
    i = clamp(i, 0, hort_cat_n(cat) - 1);
    return cat == HCAT_ANALOG ? CAT_ANALOG[i] : cat == HCAT_TRX ? CAT_TRX[i] : cat == HCAT_EFM ? CAT_EFM[i] : cat == HCAT_WAVE ? HORT_WTAB : HORT_PLAITS + i;
}
int hort_cat(int m)
{
    int c, i;
    if (m == HORT_WTAB) return HCAT_WAVE;
    for (c = 0; c < HCAT_PLAITS; c++)
        for (i = 0; i < hort_cat_n(c); i++)
            if (hort_cat_model(c, i) == m) return c;
    return plaits(m) ? HCAT_PLAITS : HCAT_ANALOG;
}
const char *hort_cat_name(int cat)
{
    static const char *const N[HORT_NCAT] = {"analog", "trx", "efm", "plaits", "wave"};
    return N[clamp(cat, 0, HORT_NCAT - 1)];
}

void hort_upgrade(float *p)
{
    /* BOOM PUNCH SNAP CRACK METAL HISS: BD, SD, HH; the second of each pair was the "synthetic" one, AUX */
    int m = (int)(p[1] + 0.5f), e, i;
    if (!(p[0] > 3.5f && p[0] < 4.5f) || m < 14 || m > 20) return;
    e = m == 14 ? 0 : 13 + (m - 15) / 2;
    p[1] = (float)(HORT_PLAITS + e);
    for (i = 2; i < HORT_NKNOB; i++) p[2 + i] = (float)plts_knob(e, i)->def;
    if (m > 15 && !(m & 1)) p[7] = 127.0f;
}

int hort_slides(int i, int model)
{
    const slot_t *s = &slots[i];
    return usable(model) && DMODELS[dmi(model)].glide && s->v.active && s->model == model && s->gate > 0;
}

static int fine_next;
void hort_fine(int cents) { fine_next = clamp(cents, -50, 50); }

void hort_trigger(int i, int model, const int16_t *k, int nt, int vel, int gate)
{
    slot_t *s = &slots[i];
    const dmodel_t *m;
    const int fine = fine_next;
    int j, slide;
    fine_next = 0;
    if (plaits(model)) {                          /* (a channel's voice only: no tails) */
        s->v.active = 0;
        s->model = (uint8_t)model;
        plts_trigger(i % HORT_NCH, model - HORT_PLAITS, k, clamp(nt, -48, 48), clamp(vel, 1, 127));
        return;
    }
    if (!usable(model)) return;
    m = &DMODELS[dmi(model)];
    slide = hort_slides(i, model);
    if (model == HORT_SKIN && !(s->v.active && s->model == HORT_SKIN)) memb_body[i % HORT_NCH].last = 0;
    for (j = 0; j < HORT_NKNOB; j++) s->t.p[j] = (int16_t)clamp(k[j], m->edit[j].min, m->edit[j].max);
    s->t.nt = (int8_t)clamp(nt, -48, 48);
    s->t.fine = (int8_t)fine;
    s->t.slot = (uint8_t)i;
    s->gate = m->gate ? (gate > (int)CTL ? gate : (int)CTL) : 0;
    vel = clamp(vel, 1, 127);
    if (slide) {                                  /* ACID: the pitch moves on, nothing restarts */
        s->v.vel = (uint8_t)vel;
        m->glide(&s->t, &s->v);
        return;
    }
    pl_memset(&s->v, 0, sizeof s->v);             /* drum_core.c dv_init */
    s->v.active = 1;
    s->v.vel = (uint8_t)vel;
    s->v.age = ++hits;
    s->v.rng = (int32_t)(hits * 2654435761u) | 1;
    s->model = (uint8_t)model;
    s->rd = CTL;
    m->trigger(&s->t, &s->v);
}

int hort_knob_now(int i, int j) { return slots[i].t.p[j]; }
void hort_mod(int i, int j, int base, float add)   /* a knob while the note sounds: add -1..1 of its range */
{
    slot_t *s = &slots[i];
    const dmodel_t *m;
    if (plaits(s->model)) { plts_mod(i % HORT_NCH, j, add); return; }
    if (!usable(s->model)) return;
    m = &DMODELS[dmi(s->model)];
    s->t.p[j] = (int16_t)clamp(base + (int)(add * (float)(m->edit[j].max - m->edit[j].min)), m->edit[j].min, m->edit[j].max);
}

void hort_hand_over(int from, int to)
{
    slot_t *a = &slots[from], *b = &slots[to];
    int k;
    pl_memcpy(b, a, sizeof *b);
    b->t.slot = (uint8_t)to;
    for (k = 0; k < 6; k++) metal_ph[to][k] = metal_ph[from][k];
    a->v.active = 0;
}

int hort_render(int i, float *out, int n)
{
    slot_t *s = &slots[i];
    if (plaits(s->model)) return plts_render(i % HORT_NCH, out, n);
    while (n > 0) {
        int j, c;
        if (s->rd >= CTL) {
            const dmodel_t *m = &DMODELS[dmi(s->model)];
            if (!s->v.active) {
                while (n--) *out++ = 0.0f;
                return 0;
            }
            for (j = 0; j < CTL; j++) s->buf[j] = 0;
            if (s->t.wow) s->t.wow = mulq16(s->t.wow, ACID_WOW);
            if (s->gate > 0) {
                s->gate -= CTL;
                if (s->gate <= 0) { s->gate = 0; m->gate(&s->t, &s->v, 0); }
            }
            m->render(&s->t, &s->v, s->buf, CTL);
            s->rd = 0;
        }
        c = CTL - s->rd;
        if (c > n) c = n;
        for (j = 0; j < c; j++) out[j] = (float)s->buf[s->rd + j] * (1.0f / (float)VOICE_FS);
        s->rd = (uint8_t)(s->rd + c);
        out += c;
        n -= c;
    }
    return s->v.active || s->rd < CTL;
}

void hort_work(void) { wt_work(); }

void hort_reset(void)
{
    plts_reset();
    wt_reset();
    pl_memset(slots, 0, sizeof slots);
    pl_memset(memb_body, 0, sizeof memb_body);
    pl_memset(metal_ph, 0, sizeof metal_ph);
    hits = 0;
}
#ifdef DM_QCHECK                                  /* host/hort_test.c: Q24 results that did not fit */
uint32_t hort_overflows(void) { return dm_qover; }
#endif
