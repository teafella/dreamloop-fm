/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the sound lab. A sound is a recipe of 18 numbers the engine reads on every hit;
 * the shape (tune, decay, tone, morph target) sits on top of it per sound slot. */
#include "pl_app.h"
#include "pl_ui.h"
#include "pl_port.h"
#include "pl_gfx.h"
#include "pl_env.h"

/* ------------------------------------------------------------ shape */

static const int8_t SH_LO[4] = {-12, -8, -10, 0}, SH_HI[4] = {12, 8, 10, 3};

void shape_adjust(int ch, int snd, int row, int d)
{
    shape_t *k = &SHAPE(ch, snd);
    int8_t *v = row == 0 ? &k->tune : row == 1 ? &k->dec : row == 2 ? &k->tone : &k->to;
    int before = *v;
    if (row == 3 && ch != TRK_PERC) return;       /* (a morph target: among D's four) */
    if (row == 3) *v = (int8_t)(((*v + (d > 0 ? 1 : -1)) % 4 + 4) % 4);   /* the own sound: no morph */
    else *v = (int8_t)pl_clampi(*v + d, SH_LO[row], SH_HI[row]);
    if (*v != before && !Q.playing) seq_audition(ch, snd);
}

void shape_text(int ch, int snd, int row, char *buf, int cap)
{
    const shape_t *k = &SHAPE(ch, snd);
    if (row == 3) {
        if (k->to == snd) pl_strncpy(buf, "off", (size_t)cap);
        else pl_strncpy(buf, KIT(ch, k->to & 3).name, (size_t)cap);
        return;
    }
    if (row == 1) {                                /* decay as a percentage: 1.2 ^ dec */
        g_fmt(buf, cap, "%d%%", (int)(100.0f * pl_powf(1.2f, (float)k->dec) + 0.5f));
        return;
    }
    {
        int v = row == 0 ? k->tune : k->tone;
        if (v == 0) pl_strncpy(buf, "0", (size_t)cap);
        else g_fmt(buf, cap, "%+d", v);
    }
}

/* ------------------------------------------------------------ the 18 values */

static const labp_t *spec(const labp_t *row, const float *p)   /* rate and amount follow the mod mode */
{
    if (row->alt) return &((const labp_t *)row->alt)[pl_clampi((int)p[4], 0, 2)];
    return row;
}

/* an engine's columns: voice, model and its first two knobs; four more; the last two (when it has them); out.
 * Value k = knob k - 2; a knob the engine does not have ("-") leaves its place empty. */
static int knob_used(const float *p, int i)
{
    const hort_knob_t *d = hort_knob(lab_model(p), i);
    return d->max > d->min;
}
static int attack_knob(int m)                      /* an engine's own ATTACK knob, -1 none */
{
    int i;
    for (i = 2; i < HORT_NKNOB; i++) if (hort_knob_role(m, i) == HR_ATTACK) return i;
    return -1;
}
/* the values of an engine on its Edit pages after VOICE and MODEL: the knobs the Filter and ADSR pages do not have */
static int env_or_filter(int m, int i)             /* a knob that is a filter or an envelope by name */
{
    static const char *const N[3] = {"HPF", "LPF", "T.SWEEP"};   /* (T.SWEEP: ENV 2's depth) */
    const char *s = hort_knob(m, i)->label;
    int k, c;
    for (k = 0; k < 3; k++) {
        for (c = 0; s[c] && s[c] == N[k][c]; c++) ;
        if (!s[c] && !N[k][c]) return 1;
    }
    return 0;
}
static int engine_list(const float *p, uint8_t *out)
{
    const int m = lab_model(p);
    int i, n = 0;
    for (i = 0; i < HORT_NKNOB; i++) {
        if (!knob_used(p, i) || i == 1 || i == attack_knob(m) || env_or_filter(m, i) || (m == HORT_ACID && i >= 2 && i <= 4)) continue;
        out[n++] = (uint8_t)(i + 2);
    }
    if (m == HORT_WTAB && n == 11) {               /* WAVE reads in sections: osc 1, then sub and unison, then osc 2 and its modulation */
        static const uint8_t W[11] = {0, 2, 3, 4, 7, 11, 10, 5, 6, 9, 8};
        uint8_t t[11];
        for (i = 0; i < 11; i++) t[i] = (uint8_t)(W[i] + 2);
        for (i = 0; i < 11; i++) out[i] = t[i];
    }
    return n;
}
/* WAVE is the only model of its VOICE: no MODEL knob, the page starts with VOICE and goes straight on to its own */
static int one_model(const float *p) { return hort_cat_n(hort_cat(lab_model(p))) == 1; }
static int engine_pages(const float *p) { uint8_t ks[HORT_NKNOB]; return ((one_model(p) ? 1 : 2) + engine_list(p, ks) + 3) / 4; }
/* an LXR voice's values are not places of the 18: the editor numbers them from LK_LXR (a setting). Its pages: the
 * voice's own (pl_lxr.c), OUT. */
static const float *peek_p;
static int8_t peek_ch, peek_snd;
void lab_peek(int ch, int snd, const float *p) { peek_p = p; peek_ch = (int8_t)ch; peek_snd = (int8_t)snd; }
static const float *view(int ch, int snd) { return peek_p && ch == peek_ch && snd == peek_snd ? peek_p : KIT(ch, snd).p; }
enum { LK_LXR = 32 };
static inline int lk_virtual(const float *p, int k) { return lab_lxr(p) && (k == 1 || k >= LK_LXR); }
static int lxr_ncols(const float *p) { return lxr_npages(lxr_type(p)) + 1; }
int lab_ncols(int ch, int snd)
{
    const float *p = view(ch, snd);
    if (lab_lxr(p)) return lxr_ncols(p);
    return lab_engine(p) ? engine_pages(p) + 1 : 3;
}
int lab_col(int ch, int snd, int col, int i)
{
    const float *p = view(ch, snd);
    int k;
    col = pl_clampi(col, 0, lab_ncols(ch, snd) - 1);
    i &= 3;
    if (lab_lxr(p)) {
        const int type = lxr_type(p);
        if (col == lab_ncols(ch, snd) - 1) return LAB_COLS[2][i] == 14 ? 255 : LAB_COLS[2][i];
        if (col == 0 && i < 2) return i;
        k = lxr_page_param(type, col, i);
        return k == 255 ? 255 : LK_LXR + k;
    }
    if (!lab_engine(p)) return (lab_synth(p) ? LAB_COLS_S : LAB_COLS)[col][i];
    if (col == lab_ncols(ch, snd) - 1)                 /* one drive only: the engine's own, where it has one */
        return LAB_COLS[2][i] == 14 && hort_has_drive(lab_model(p)) ? 255 : LAB_COLS[2][i];
    {
        uint8_t ks[HORT_NKNOB];
        const int n = engine_list(p, ks);
        k = col * 4 + i;
        if (one_model(p)) return k == 0 ? 0 : k - 1 < n ? ks[k - 1] : 255;
        return k < 2 ? k : k - 2 < n ? ks[k - 2] : 255;
    }
}
const char *lab_colname(int ch, int snd, int col)
{
    static const char *const EN[3] = {"ENGINE", "MORE", "EXTRA"};
    const float *p = view(ch, snd);
    col = pl_clampi(col, 0, lab_ncols(ch, snd) - 1);
    if (lab_lxr(p)) {
        const int type = lxr_type(p);
        if (col == lab_ncols(ch, snd) - 1) return LAB_COLNAME[2];
        return lxr_page_name(type, col);
    }
    if (lab_engine(p)) return col == lab_ncols(ch, snd) - 1 ? LAB_COLNAME[2] : EN[col];
    return (lab_synth(p) ? LAB_COLNAME_S : LAB_COLNAME)[col];
}
static labp_t erow PL_POOL;                        /* an engine knob's description, made on demand */
const labp_t *lab_row(const float *p, int k)
{
    const hort_knob_t *d;
    int m;
    if (lab_lxr(p)) {
        if (k == 0) return &LABP_S[0];
        if (k >= 14 && k < ENG_NPARAM) return &LABP[k];
        pl_memset(&erow, 0, sizeof erow);
        erow.info = "";
        erow.name = k == 1 ? "TYPE" : lxr_param(lxr_type(p), k - LK_LXR)->label;
        return &erow;
    }
    if (!lab_engine(p)) return &lab_rows(p)[k];
    if (k == 0) return &LABP_S[0];
    if (k >= 14) return &LABP[k];
    m = lab_model(p);
    d = hort_knob(m, pl_clampi(k - 2, 0, HORT_NKNOB - 1));
    erow.k = (uint8_t)k;
    erow.name = k == 1 ? "MODEL" : d->label;
    erow.info = "";
    erow.list = k > 1 && d->fmt == HF_ENUM ? hort_knob_names(m, k - 2) : 0;
    erow.nlist = erow.list ? (uint8_t)(d->max + 1) : 0;
    erow.lo = k == 1 ? 0.0f : (float)d->min;
    erow.hi = k == 1 ? (float)(HORT_NMODEL - 1) : (float)d->max;
    erow.mul = 0.0f;
    erow.add = 1.0f;
    erow.zero = 0;
    erow.fmt = k == 1 ? 10 : d->fmt == HF_SEMI ? 3 : d->fmt == HF_PCT ? 11 : 9;   /* model, semitones, percent, number */
    erow.alt = 0;
    return &erow;
}
const char *lab_rowname(int ch, int snd, int k) { return lab_row(view(ch, snd), k)->name; }

static float step_val(const labp_t *sp, float x, int d)
{
    float y;
    if (sp->add > 0.0f) return pl_clampf(x + d * sp->add, sp->lo, sp->hi);
    if (sp->zero && x < sp->lo) return d > 0 ? sp->lo : 0.0f;   /* a fade of 0 starts at the shortest */
    y = x * pl_powf(sp->mul, (float)d);
    if (sp->zero && y < sp->lo) return 0.0f;
    return pl_clampf(y, sp->lo, sp->hi);
}

void lab_changed(int ch, int snd)
{
    sound_t *v = &KIT(ch, snd);
    int n = (int)pl_strlen(v->name);
    if (n == 0 || v->name[n - 1] != '*') {
        if (n > NAME_N - 2) n = NAME_N - 2;
        v->name[n] = '*';
        v->name[n + 1] = 0;
    }
    kit_send(ch, snd);
    if (!Q.playing) seq_audition(ch, snd);
}

static const float MODE_RA[3][2] = {{0.1f, 24}, {0, 0.4f}, {3000, 0.4f}};   /* rate, amount on a mode change */

static void morph_fit(int ch, int snd);
static int engine_first(int fam, int model);
static int engine_cat_first(int fam, int cat);
/* what a slot is for: B S M by track (kick, snare, hat families, as they came), D by part */
static int role_of(int ch, int snd) { return ch == TRK_PERC ? snd & 3 : ch; }
/* WAVE (dm_wtab.c) is for the tonal tracks B S M: a drum slot is never offered it (VOICE, the preset knob, the locks) */
static int wave_sound(const float *p) { return lab_engine(p) && lab_model(p) == HORT_WTAB; }
static int voice_ok(int ch, int v) { return !(ch == TRK_PERC && v == 4 + HCAT_WAVE); }

/* another engine: its first preset, or its own defaults under its name; this sound's output stage stays */
static void load_model(int ch, int snd, int m)
{
    sound_t *v = &KIT(ch, snd);
    float out[4];
    int i, f = engine_first(-1, m);
    pl_memcpy(out, &v->p[14], sizeof out);
    if (f >= 0) {
        *v = lab_factory(f);
    } else {
        const char *n = hort_name(m);
        for (i = 0; n[i] && i < NAME_N - 1; i++) v->name[i] = (char)(n[i] >= 'A' && n[i] <= 'Z' ? n[i] + 32 : n[i]);
        v->name[i] = 0;
        pl_memset(v->x, 0, sizeof v->x);
        v->p[1] = (float)m;
        for (i = 0; i < HORT_NKNOB; i++) v->p[2 + i] = (float)hort_knob(m, i)->def;
    }
    pl_memcpy(&v->p[14], out, sizeof out);
    kit_send(ch, snd);
    if (!Q.playing) seq_audition(ch, snd);
}

static const char *const LXR_KIND[LXR_NKIND] = {"drum", "snare", "cymbal", "hihat", "openhat"};

static void lxr_sound(float *p, int kind, const uint8_t *set)   /* values 0..16 of an LXR sound; 17 is the level */
{
    int i;
    for (i = 0; i < 17; i++) p[i] = 0.0f;
    p[0] = (float)PL_LXR;
    p[1] = (float)kind;
    for (i = 0; i < LXR_NPARAM; i++) lxr_put(p, i, set[i]);
}

static void lxr_new(sound_t *v, int kind)            /* a type's starting sound, the level kept */
{
    uint8_t set[LXR_NPARAM];
    lxr_defaults(kind == LXR_OPENHAT ? LXR_HAT : kind, set);
    pl_memset(v->x, 0, sizeof v->x);
    lxr_sound(v->p, kind, set);
    g_fmt(v->name, NAME_N, "lxr %s", LXR_KIND[kind]);
}

/* preset i of the kits' drums into the sound (its level kept) */
static void lxr_load(sound_t *v, int i)
{
    uint8_t set[LXR_NPARAM];
    int kind;
    lxr_preset(i, &kind, set);
    pl_memset(v->x, 0, sizeof v->x);
    lxr_sound(v->p, kind, set);
    lxr_preset_name(i, v->name, NAME_N);
}

/* a group's first preset, or (a build without the kits) the type's starting sound */
static void lxr_start(sound_t *v, int group)
{
    static const uint8_t KIND[LXR_NGROUP] = {LXR_DRUM, LXR_SNARE, LXR_HAT, LXR_OPENHAT, LXR_CYM, LXR_DRUM, LXR_DRUM};
    if (lxr_preset_count() > 0) lxr_load(v, lxr_preset_first(group));
    else lxr_new(v, KIND[group]);
}

static void lxr_set(int ch, int snd, int k, int d)
{
    sound_t *v = &KIT(ch, snd);
    float *p = v->p;
    if (k == 1) {                                  /* another type starts from its own settings; closed <-> open keeps */
        int was = lxr_kind(p), to = pl_clampi(was + (d > 0 ? 1 : -1), 0, LXR_NKIND - 1);
        if (d == 0 || to == was) return;
        if ((was == LXR_HAT && to == LXR_OPENHAT) || (was == LXR_OPENHAT && to == LXR_HAT)) p[1] = (float)to;
        else {
            static const uint8_t GROUP[LXR_NKIND] = {LXRG_BD, LXRG_SD, LXRG_CY, LXRG_CH, LXRG_OH};
            lxr_start(v, to == LXR_DRUM && ch == TRK_PERC && snd == 3 ? LXRG_D2 : GROUP[to]);
        }
        lab_changed(ch, snd);
    } else {
        const int i = k - LK_LXR, type = lxr_type(p);
        const lxr_param_t *par = lxr_param(type, i);
        const int was = lxr_get(p, i), to = pl_clampi(was + d, par->min, par->max);
        if (to == was) return;
        lxr_put(p, i, to);
        lab_changed(ch, snd);
    }
}

static void lxr_text(const float *p, int k, char *buf, int cap)
{
    if (k == 1) pl_strncpy(buf, LXR_KIND[lxr_kind(p)], (size_t)cap);
    else {
        const lxr_param_t *par = lxr_param(lxr_type(p), k - LK_LXR);
        const int x = pl_clampi(lxr_get(p, k - LK_LXR), par->min, par->max);
        if (par->names) pl_strncpy(buf, par->names[x], (size_t)cap);
        else if (par->bipolar && x != 63) g_fmt(buf, cap, "%+d", x - 63);
        else g_fmt(buf, cap, "%d", par->bipolar ? 0 : x);
    }
}

static float lxr_frac(const float *p, int k, int *bipolar)
{
    const lxr_param_t *par;
    int x;
    if (k == 1) return (float)lxr_kind(p) / (float)(LXR_NKIND - 1);
    par = lxr_param(lxr_type(p), k - LK_LXR);
    x = lxr_get(p, k - LK_LXR);
    if (par->bipolar) { *bipolar = 1; return (float)(x - 63) / 64.0f; }
    return par->max > par->min ? (float)(x - par->min) / (float)(par->max - par->min) : 0.0f;
}

void lab_set(int ch, int snd, int k, int d)
{
    float *p = KIT(ch, snd).p;
    if (lk_virtual(p, k)) { lxr_set(ch, snd, k, d); return; }
    const labp_t *row = lab_row(p, k);
    float before = p[k];
    if (k == 0) {                                  /* the voice: a drum's wave, a synth (2.2), an engine category */
        int was = lab_voice(p), to = pl_clampi(was + d, 0, NVOICES - 1);
        if (!voice_ok(ch, to)) to = pl_clampi(to + (d > 0 ? 1 : -1), 0, NVOICES - 1);
        if (to == was || !voice_ok(ch, to)) return;
        if (to == NVOICES - 1) {                   /* LXR: the first drum of the kind the track and slot want */
            static const uint8_t GROUP[NTRK][4] = {{LXRG_BD, LXRG_BD, LXRG_BD, LXRG_BD}, {LXRG_SD, LXRG_SD, LXRG_SD, LXRG_SD},
                                                   {LXRG_CH, LXRG_OH, LXRG_CY, LXRG_CH}, {LXRG_BD, LXRG_SD, LXRG_CH, LXRG_D2}};   /* (D: by part) */
            lxr_start(&KIT(ch, snd), GROUP[ch & 3][snd & 3]);
        } else if (to >= 3 || was >= 3) {          /* the other kind: its first sound, this one's level */
            float lev = p[17];
            int f = to > 3 ? engine_cat_first(role_of(ch, snd), to - 4) : to == 3 ? lab_first(LAB_TONE)
                  : lab_home(ch, snd);
            sound_t v = lab_factory(f);
            pl_memcpy(p, v.p, sizeof v.p);
            pl_memcpy(KIT(ch, snd).x, v.x, sizeof v.x);
            if (to > 3) pl_memcpy(KIT(ch, snd).name, v.name, NAME_N);
            p[17] = lev;
        }
        if (to < 3) p[0] = (float)to;
        morph_fit(ch, snd);
        lab_changed(ch, snd);
        return;
    }
    if (lab_engine(p) && k == 1) {                 /* the model: the next of its category */
        int m = lab_model(p), cat = hort_cat(m), n = hort_cat_n(cat), i, to;
        for (i = 0; i < n - 1 && hort_cat_model(cat, i) != m; i++)
            ;
        to = pl_clampi(i + (d > 0 ? 1 : -1), 0, n - 1);
        if (d != 0 && to != i) load_model(ch, snd, hort_cat_model(cat, to));
        return;
    }
    if (lab_engine(p) && k < 14) {                 /* a knob: whole steps */
        p[k] = pl_clampf(pl_floorf(p[k] + 0.5f) + (float)d, row->lo, row->hi);
    } else if (row->list) {
        p[k] = (float)pl_clampi((int)(p[k] + 0.5f) + d, 0, row->nlist - 1);
        if (k == 4 && p[k] != before && !lab_synth(p)) {
            const float *m = MODE_RA[(int)p[k]];
            p[5] = m[0] > 0.0f ? m[0] : pl_clampf(p[1] * 1.5f, 20.0f, 12000.0f);
            p[6] = m[1];
        }
    } else {
        float x = p[k];
        p[k] = step_val(spec(row, p), x, d);
    }
    if (p[k] != before) lab_changed(ch, snd);
}

static void fmt_hz(char *b, int cap, float v)
{
    if (v >= 1000.0f) {
        int t = (int)(v / 100.0f + 0.5f);
        g_fmt(b, cap, "%d.%dk", t / 10, t % 10);
    } else {
        g_itoa((int)(v + 0.5f), b);
    }
}
static void fmt_ms(char *b, int cap, float v)
{
    if (v <= 0.0f) { pl_strncpy(b, "0", (size_t)cap); return; }
    if (v < 1.0f) g_fmt(b, cap, "%dms", (int)(v * 1000.0f + 0.5f));
    else {
        int t = (int)(v * 100.0f + 0.5f);
        g_fmt(b, cap, "%d.%02ds", t / 100, t % 100);
    }
}

void lab_text(int ch, int snd, int k, char *buf, int cap)
{
    const float *p = view(ch, snd);
    const labp_t *row, *sp;
    float x;
    if (lk_virtual(p, k)) { lxr_text(p, k, buf, cap); return; }
    if (k == 4 && lab_chord(p) >= 0) {                /* HARM picks a chord: its name, not a share */
        static const char *const CHORDS[11] = {"OCT", "5TH", "SUS4", "MIN", "MIN7", "MIN9", "MIN11", "6/9", "MAJ9", "MAJ7", "MAJ"};
        pl_strncpy(buf, CHORDS[lab_chord(p)], (size_t)cap);
        return;
    }
    row = lab_row(p, k);
    sp = spec(row, p);
    x = p[k];
    if (k == 0 && lab_lxr(p)) { pl_strncpy(buf, "lxr", (size_t)cap); return; }
    if (k == 0 && lab_engine(p)) { pl_strncpy(buf, hort_cat_name(hort_cat(lab_model(p))), (size_t)cap); return; }
    if (sp->fmt == 10) { pl_strncpy(buf, hort_name(lab_model(p)), (size_t)cap); return; }
    if (sp->fmt == 9) { g_fmt(buf, cap, "%d", (int)(x < 0 ? x - 0.5f : x + 0.5f)); return; }
    if (sp->fmt == 11) { g_fmt(buf, cap, "%d%%", (int)(x * 100.0f / sp->hi + 0.5f)); return; }
    if (row->list) { pl_strncpy(buf, row->list[pl_clampi((int)(x + 0.5f), 0, row->nlist - 1)], (size_t)cap); return; }
    switch (sp->fmt) {
    case 0: fmt_hz(buf, cap, x); break;
    case 1: fmt_ms(buf, cap, x); break;
    case 2:
        if (x <= 0.0f) pl_strncpy(buf, "off", (size_t)cap);
        else g_fmt(buf, cap, "%d%%", (int)(x * 100.0f + 0.5f));
        break;
    case 3: g_fmt(buf, cap, "%+dst", (int)(x < 0 ? x - 0.5f : x + 0.5f)); break;
    case 4:
        if (x == 0.0f) pl_strncpy(buf, "off", (size_t)cap);
        else g_fmt(buf, cap, "%+ddb", (int)(x < 0 ? x - 0.5f : x + 0.5f));
        break;
    case 7: {                                      /* a note: C3, F#2 (and the cents when it is off the keys) */
        float m = 69.0f + 12.0f * pl_log2f(x / 440.0f);
        int n = (int)pl_floorf(m + 0.5f), c = (int)pl_floorf((m - (float)n) * 100.0f + 0.5f);
        if (c) g_fmt(buf, cap, "%s%d%+d", NOTE_NAMES[(n % 12 + 12) % 12], n / 12 - 1, c);
        else g_fmt(buf, cap, "%s%d", NOTE_NAMES[(n % 12 + 12) % 12], n / 12 - 1);
        break;
    }
    case 8: {                                      /* signed, one decimal: +2.5 */
        int t = (int)pl_floorf(x * 10.0f + 0.5f), a = t < 0 ? -t : t;
        if (t == 0) pl_strncpy(buf, "0", (size_t)cap);
        else g_fmt(buf, cap, "%c%d.%d", t < 0 ? '-' : '+', a / 10, a % 10);
        break;
    }
    default: {
        int t = (int)(x * 10.0f + 0.5f);
        g_fmt(buf, cap, "%d.%d", t / 10, t % 10);
    }
    }
}

float lab_frac(int ch, int snd, int k, int *bipolar)
{
    const float *p = view(ch, snd);
    const labp_t *row, *sp;
    float x;
    *bipolar = 0;
    if (lk_virtual(p, k)) return lxr_frac(p, k, bipolar);
    row = lab_row(p, k);
    sp = spec(row, p);
    x = p[k];
    if (k == 0) return (float)lab_voice(p) / (float)(NVOICES - 1);
    if (k == 1 && lab_engine(p)) {                 /* the model: its place in its category (their numbers are not in order) */
        int m = lab_model(p), cat = hort_cat(m), n = hort_cat_n(cat), i;
        for (i = 0; i < n - 1 && hort_cat_model(cat, i) != m; i++)
            ;
        return (float)i / (float)(n - 1);
    }
    if (row->list) return x / (float)(row->nlist - 1);
    if (sp->lo < 0.0f) { *bipolar = 1; return x / (x < 0.0f ? -sp->lo : sp->hi); }
    if (sp->add > 0.0f) return (x - sp->lo) / (sp->hi - sp->lo);
    if (x <= 0.0f) return 0.0f;
    return pl_clampf(pl_log2f(x / sp->lo) / pl_log2f(sp->hi / sp->lo), 0.0f, 1.0f);
}

/* ------------------------------------------------------------ the bank: factory, the LXR kits' drums, then user */

static int list_len(void)
{
    int n = LAB_NF + lxr_preset_count(), u;
    for (u = 0; u < NUSER; u++) n += user_used[u] != 0;
    return n;
}
static sound_t list_get(int i, char *tag, int cap)   /* i over the factory sounds, then the used user slots */
{
    int u;
    if (i < LAB_NF) {
        int n, j = 0;                              /* its place in its family (the engines' come last) */
        for (n = 0; n <= i; n++) j += lab_f(n).fam == lab_f(i).fam;
        if (tag) g_fmt(tag, cap, "%c%02d", lab_f(i).fam, j);
        return lab_factory(i);
    }
    i -= LAB_NF;
    if (i < lxr_preset_count()) {
        sound_t v;
        pl_memset(&v, 0, sizeof v);
        lxr_load(&v, i);
        v.p[17] = 1.0f;
        if (tag) g_fmt(tag, cap, "L%d", i + 1);
        return v;
    }
    i -= lxr_preset_count();
    for (u = 0; u < NUSER; u++)
        if (user_used[u] && i-- == 0) {
            if (tag) g_fmt(tag, cap, "U%02d", u + 1);
            return USER[u];
        }
    return lab_factory(0);
}
static int strip_eq(const char *a, const char *b)   /* names equal, ignoring the edit mark */
{
    while (*a && *a != '*' && *a == *b) { a++; b++; }
    return (*a == 0 || *a == '*') && (*b == 0 || *b == '*');
}
/* where a sound sits in the list, by its name. Two factory sounds share one ("bell": the percussion and the synth):
 * the voice (p[0]) tells them apart, else the preset knob would go round in a loop at the second */
static int list_find(const sound_t *v)
{
    const char *name = v->name;
    int i, u, n = 0, other = -1;
    for (i = 0; i < LAB_NF; i++)
        if (strip_eq(name, lab_f(i).name)) {
            if ((int)(lab_f(i).p[0] + 0.5f) == (int)(v->p[0] + 0.5f)) return i;
            if (other < 0) other = i;
        }
    if (other >= 0) return other;
    i = lxr_preset_find(name);
    if (i >= 0) return LAB_NF + i;
    for (u = 0; u < NUSER; u++)
        if (user_used[u]) {
            if (strip_eq(name, USER[u].name)) return LAB_NF + lxr_preset_count() + n;
            n++;
        }
    return -1;
}

/* a slot that has just become a synth: its morph goes to another synth of the track, if there is one
 * (else the engine morphs it to its own open take) */
static void morph_fit(int ch, int snd)
{
    int k;
    if (!lab_synth(KIT(ch, snd).p) || lab_synth(KIT(ch, SHAPE(ch, snd).to & 3).p)) return;
    for (k = 1; k < 4; k++)
        if (lab_synth(KIT(ch, (snd + k) & 3).p)) { SHAPE(ch, snd).to = (int8_t)((snd + k) & 3); return; }
}

/* ------------------------------------------------------------ roles */
/* the synths by the line they suit; one not named here is a SYNTH (chords, pads, stabs, keys) */
static const char *const BASSES[] = {"rubber", "acid", "reese", "fm bass", "grit", "squelch", "deepbass", "squareac",
                                     "phasebass", "dxbass"};
static const char *const MELODIES[] = {"sync", "bell", "chip", "screamer", "vowels", "dxbell", "terrain"};

static int role_factory(int i)
{
    int k;
    if (lab_f(i).fam != 'T') return lab_family(lab_f(i).fam);
    for (k = 0; k < (int)(sizeof BASSES / sizeof BASSES[0]); k++) if (pl_streq(lab_f(i).name, BASSES[k])) return ROLE_BASS;
    for (k = 0; k < (int)(sizeof MELODIES / sizeof MELODIES[0]); k++) if (pl_streq(lab_f(i).name, MELODIES[k])) return ROLE_MELODY;
    return ROLE_SYNTH;
}
/* LXR's presets lie group by group: bass drum, snare, closed hat, open hat, cymbal, the other two drum voices */
static int lxr_from(int role) { return role == ROLE_KICK ? 0 : lxr_preset_first(role == ROLE_SNARE ? 1 : role == ROLE_HAT ? 2 : 5); }
static int role_lxr(int i)
{
    int r;
    for (r = ROLE_PERC; r > ROLE_KICK; r--) if (i >= lxr_from(r)) break;
    return r;
}
int lab_role(const sound_t *v)
{
    const int i = list_find(v);
    if (i < 0 || i >= LAB_NF + lxr_preset_count()) return -1;
    return i < LAB_NF ? role_factory(i) : role_lxr(i - LAB_NF);
}
const char *lab_role_name(int role)
{
    static const char *const N[NROLE] = {"KICK", "SNARE", "HAT", "PERC", "BASS", "SYNTH", "MELODY"};
    return role >= 0 && role < NROLE ? N[role] : "";
}
void lab_source(const sound_t *v, char *buf, int cap)
{
    const int i = list_find(v);
    if (i < 0) pl_strncpy(buf, "NOT A PRESET", (size_t)cap);
    else if (i >= LAB_NF + lxr_preset_count()) pl_strncpy(buf, "YOUR SAVE", (size_t)cap);
    else if (i >= LAB_NF) pl_strncpy(buf, "LXR KIT", (size_t)cap);
    else if (!lab_engine(lab_f(i).p)) pl_strncpy(buf, "CLASSIC", (size_t)cap);
    else g_fmt(buf, cap, "%s %s", hort_cat_name(hort_cat(lab_model(lab_f(i).p))), hort_name(lab_model(lab_f(i).p)));
}

/* the presets of a role by where they come from: classic, the four engine categories, LXR */
#define NSRC (2 + HORT_NCAT)
static int src_of(int i) { return lab_engine(lab_f(i).p) ? 1 + hort_cat(lab_model(lab_f(i).p)) : 0; }
/* how many of a role come from src; at >= 0: *out the at-th of them, a place in the list */
static int src_list(int role, int src, int at, int *out)
{
    int i, n = 0;
    if (src == NSRC - 1) {
        if (role > ROLE_PERC || !lxr_preset_count()) return 0;
        n = (role == ROLE_PERC ? lxr_preset_count() : lxr_from(role + 1)) - lxr_from(role);
        if (at >= 0) *out = LAB_NF + lxr_from(role) + at;
        return n;
    }
    for (i = 0; i < LAB_NF; i++)
        if (role_factory(i) == role && src_of(i) == src) {
            if (n++ == at) *out = i;
        }
    return n;
}

/* any preset of the slot's role (D by its drum; B S M: bass, synth, melody; M: half the time a perc instead).
 * First where from, then which, so LXR's many do not crowd out the rest; not the one already there */
void lab_roll(int ch, int snd)
{
    const int role = ch == TRK_PERC ? snd & 3 : ch == 2 && pl_rng_range(&RNG, 0, 1) ? ROLE_PERC : ROLE_BASS + ch, was = list_find(&KIT(ch, snd));
    shape_t *k = &SHAPE(ch, snd);
    int srcs[NSRC], ns = 0, s, tries, i = was;
    for (s = 0; s < NSRC; s++) if (src_list(role, s, -1, 0)) srcs[ns++] = s;
    if (!ns) return;
    for (tries = 0; tries < 8 && i == was; tries++) {
        s = srcs[pl_rng_range(&RNG, 0, ns - 1)];
        src_list(role, s, pl_rng_range(&RNG, 0, src_list(role, s, -1, 0) - 1), &i);
    }
    KIT(ch, snd) = list_get(i, 0, 0);
    k->tune = k->dec = k->tone = 0;                /* the preset as it is */
    morph_fit(ch, snd);
}

int lab_browse(int ch, int snd, int dir)
{
    int n = list_len(), i = list_find(&KIT(ch, snd));
    if (i < 0) i = lab_first(role_of(ch, snd)) - (dir > 0 ? 1 : 0);
    do i = ((i + dir) % n + n) % n;
    while (ch == TRK_PERC && wave_sound(list_get(i, 0, 0).p));
    KIT(ch, snd) = list_get(i, 0, 0);
    morph_fit(ch, snd);
    kit_send(ch, snd);
    if (!Q.playing) seq_audition(ch, snd);
    return i;
}

/* the presets in the list come in runs of one role (kick, snare .. synth, melody) and of one source (classic, the engine categories,
 * LXR, your saves); a jump goes to the start of the next run of the one (kind 0: role, 1: source), or back to the start of the last */
static int run_key(int kind, int i)
{
    const int nl = lxr_preset_count();
    if (i >= LAB_NF + nl) return -2;                 /* your saves */
    if (kind == 0) return i < LAB_NF ? role_factory(i) : role_lxr(i - LAB_NF);
    return i < LAB_NF ? src_of(i) : NSRC - 1;
}
int lab_jump(int ch, int snd, int kind, int dir)
{
    const int n = list_len();
    int i = list_find(&KIT(ch, snd)), j, was, tries = 0;
    if (i < 0) i = lab_first(role_of(ch, snd));
    was = run_key(kind, i);
    j = i;
    do j = ((j + dir) % n + n) % n;
    while ((run_key(kind, j) == was || (ch == TRK_PERC && wave_sound(list_get(j, 0, 0).p))) && ++tries < n);
    if (tries >= n) return i;                        /* (all of one kind) */
    if (dir < 0) {                                   /* back: to the start of that run */
        for (tries = 0; tries < n; tries++) {
            const int k = ((j - 1) % n + n) % n;
            if (run_key(kind, k) != run_key(kind, j) || (ch == TRK_PERC && wave_sound(list_get(k, 0, 0).p))) break;
            j = k;
        }
    }
    KIT(ch, snd) = list_get(j, 0, 0);
    morph_fit(ch, snd);
    kit_send(ch, snd);
    if (!Q.playing) seq_audition(ch, snd);
    return j;
}

void lab_browse_name(int ch, int snd, char *buf, int cap)
{
    int i = list_find(&KIT(ch, snd));
    char tag[8];
    if (i < 0) { pl_strncpy(buf, KIT(ch, snd).name, (size_t)cap); return; }
    list_get(i, tag, sizeof tag);
    g_fmt(buf, cap, "%s %s", tag, KIT(ch, snd).name);
}

int lab_browse_tag(int ch, int snd, char *tag, int cap)   /* its place in the list (K10, U03), 0 if not there */
{
    int i = list_find(&KIT(ch, snd));
    if (i < 0) return 0;
    list_get(i, tag, cap);
    return 1;
}

void lab_revert(int ch, int snd)
{
    int i = list_find(&KIT(ch, snd));
    KIT(ch, snd) = i >= 0 ? list_get(i, 0, 0) : lab_factory(lab_home(ch, snd));
    kit_send(ch, snd);
    if (!Q.playing) seq_audition(ch, snd);
}

int lab_store_user(int ch, int snd, int slot)
{
    sound_t *v = &KIT(ch, snd);
    if (slot < 0) {
        for (slot = 0; slot < NUSER && user_used[slot]; slot++)
            ;
        if (slot >= NUSER) return -1;
    }
    g_fmt(v->name, NAME_N, "user %02d", slot + 1);
    USER[slot] = *v;
    user_used[slot] = 1;
    return slot;
}

/* ------------------------------------------------------------ dice */

static float rnd_between(float lo, float hi)       /* spread wide: log */
{
    float t = pl_rng_unit(&RNG);
    if (lo > 0.0f && hi / lo > 3.0f) return lo * pl_powf(hi / lo, t);
    return lo + (hi - lo) * t;
}

static void blend(float *o, const float *a, const float *b, float t)   /* switches flip half way */
{
    const float *h = t < 0.5f ? a : b;
    int k;
    for (k = 0; k < ENG_NPARAM; k++) {
        float x = a[k], y = b[k];
        if (k == 0 || k == 4 || k == 7 || k == 10 || ((k == 5 || k == 6) && a[4] != b[4])) o[k] = h[k];
        else if ((k == 1 || k == 3 || k == 5 || k == 8 || k == 12) && x > 0.0f && y > 0.0f) o[k] = x * pl_powf(y / x, t);
        else o[k] = x + (y - x) * t;
    }
    if (a[16] == 0.0f || b[16] == 0.0f) o[15] = a[16] == 0.0f ? b[15] : a[15];
}

#define NFAM 24                                    /* the most sounds a dice list holds */
static int family_list(int fam, int *out)          /* the drums or synths of a family (not the engines) */
{
    int n, c = 0;
    for (n = 0; n < LAB_NF && c < NFAM; n++)
        if (lab_family(lab_f(n).fam) == fam && !lab_engine(lab_f(n).p)) out[c++] = n;
    return c;
}
/* the first engine preset of a track's family (fam >= 0) or of a model; -1: none */
static int engine_first(int fam, int model)
{
    int n;
    for (n = 0; n < LAB_NF; n++)
        if (lab_engine(lab_f(n).p) && (fam < 0 || lab_family(lab_f(n).fam) == fam) &&
            (model < 0 || lab_model(lab_f(n).p) == model)) return n;
    return -1;
}

/* the first engine preset of a category, of the track's family if it has one */
static int engine_cat_first(int fam, int cat)
{
    int n, any = -1;
    for (n = 0; n < LAB_NF; n++)
        if (lab_engine(lab_f(n).p) && hort_cat(lab_model(lab_f(n).p)) == cat) {
            if (lab_family(lab_f(n).fam) == fam) return n;
            if (any < 0) any = n;
        }
    return any < 0 ? 0 : any;
}

/* the dice on an engine: its model stays. 1 nudges its knobs, 2 crosses two of its presets, 3 rolls every
 * knob (TUNE near, DECAY neither tiny nor endless). The output stage is left as it is, but for 1's small drive. */
static void engine_dice(float *p, int str)
{
    int ids[NFAM], n = 0, i, m = lab_model(p);
    for (i = 0; i < LAB_NF && n < NFAM; i++)
        if (lab_engine(lab_f(i).p) && lab_model(lab_f(i).p) == m) ids[n++] = i;
    if (str == 2 && n > 0) {
        const factory_t fa = lab_f(ids[pl_rng_range(&RNG, 0, n - 1)]), fb = lab_f(ids[n > 1 ? pl_rng_range(&RNG, 0, n - 1) : 0]);
        const float *a = fa.p, *b = n > 1 ? fb.p : p;
        float t = pl_rng_unit(&RNG);
        for (i = 0; i < HORT_NKNOB; i++)
            p[2 + i] = hort_knob(m, i)->fmt == HF_ENUM ? (t < 0.5f ? a : b)[2 + i]
                       : pl_floorf(pl_lerpf(a[2 + i], b[2 + i], t) + 0.5f);
    }
    for (i = 0; i < HORT_NKNOB; i++) {
        const hort_knob_t *d = hort_knob(m, i);
        int lo = d->min, hi = d->max;
        if (hi <= lo || (m == HORT_ACID && i == 0)) continue;     /* no knob, or the bass line's key */
        if (m == HORT_ACID && i == 4) lo = 0;                     /* a roll's ENVMD stays upward */
        if (str == 3) {
            if (i == 0) { lo = -7; hi = 7; }
            if (i == 1) { lo = 16; hi = 100; }
            p[2 + i] = (float)pl_rng_range(&RNG, lo, hi);
        } else if (d->fmt != HF_ENUM && i > 0 && pl_rng_unit(&RNG) < (str == 1 ? 0.5f : 0.3f)) {
            int step = (hi - lo) / 10 + 1;
            p[2 + i] = (float)pl_clampi((int)p[2 + i] + pl_rng_range(&RNG, -step, step), lo, hi);
        }
    }
}

/* the dice on an LXR voice: its type stays. 1 nudges, 2 crosses with a kit's voice of its type (a bigger nudge
 * without kits), 3 rolls (the pitch near, a decay that is heard and ends; volume, pan and routings kept) */
static void lxr_dice(float *p, int str)
{
    const int type = lxr_type(p);
    uint8_t other[LXR_NPARAM];
    int i, cross = 0, t2;
    float t = pl_rng_unit(&RNG);
    if (str == 2 && lxr_kit_count() > 0) {
        static const uint8_t VOICE_OF[LXR_NTYPE] = {0, 3, 4, 5};
        lxr_kit_voice(pl_rng_range(&RNG, 0, lxr_kit_count() - 1),
                      type == LXR_DRUM ? pl_rng_range(&RNG, 0, 2) : VOICE_OF[type], &t2, other);
        cross = 1;
    }
    for (i = 0; i < LXR_NPARAM; i++) {
        const lxr_param_t *d = lxr_param(type, i);
        int x = lxr_get(p, i), lo = d->min, hi = d->max;
        if (d->label[0] == '-' || hi <= lo || i == LXR_P_VOLUME || i == LXR_P_PAN || i == LXR_P_VDEST ||
            i == LXR_P_VOLMOD) continue;
        if (cross) {
            x = d->names ? (t < 0.5f ? x : other[i]) : (int)pl_floorf(pl_lerpf((float)x, (float)other[i], t) + 0.5f);
        } else if (str == 3) {
            if (i == LXR_P_COARSE) { lo = pl_maxi(lo, d->def - 12); hi = pl_mini(hi, d->def + 12); }
            if (i == LXR_P_DECAY) { lo = 20; hi = 90; }
            if (i == LXR_P_ATTACK) { lo = 0; hi = 8; }
            if (i != LXR_P_FINE && i != LXR_P_SRATE && pl_rng_unit(&RNG) < 0.7f) x = pl_rng_range(&RNG, lo, hi);
        } else if (!d->names && i != LXR_P_COARSE && pl_rng_unit(&RNG) < (str == 1 ? 0.3f : 0.5f)) {
            x += pl_rng_range(&RNG, -10, 10);
        }
        lxr_put(p, i, pl_clampi(x, d->min, d->max));
    }
}

static float clamp_row(const labp_t *rows, int k, float v)   /* inside what the parameter allows */
{
    const labp_t *r = &rows[k];
    if (r->list || r->lo >= r->hi) return v;
    return pl_clampf(v, r->lo, r->hi);
}

void lab_dice(int ch, int snd, int str)            /* 1 nudge, 2 mix of two presets, 3 wild */
{
    sound_t *v = &KIT(ch, snd);
    shape_t *k = &SHAPE(ch, snd);
    int r, syn = lab_synth(v->p), fam = syn ? LAB_TONE : role_of(ch, snd);
    const labp_t *rows = syn ? LABP_S : LABP;
    float note = v->p[1];
    if (str == 3) {                                /* another preset altogether, of the slot's role */
        lab_roll(ch, snd);
        kit_send(ch, snd);
        if (!Q.playing) seq_audition(ch, snd);
        return;
    }
    if (lab_engine(v->p)) {
        engine_dice(v->p, str);
    } else if (lab_lxr(v->p)) {
        lxr_dice(v->p, str);
    } else if (str == 2) {
        int ids[NFAM], n = family_list(fam, ids);
        const sound_t a = lab_factory(ids[pl_rng_range(&RNG, 0, n - 1)]), b = lab_factory(ids[pl_rng_range(&RNG, 0, n - 1)]);
        blend(v->p, a.p, b.p, pl_rng_unit(&RNG));
        pl_memcpy(v->x, a.x, sizeof v->x);
    }
    if (syn) { v->p[0] = 3.0f; v->p[1] = note; }   /* a synth stays one, on its note */
    if (!lab_engine(v->p) && !lab_lxr(v->p)) {   /* a little drift on the continuous values */
        int j;
        for (j = 0; j < ENG_NPARAM; j++) {
            const labp_t *row = &rows[j];
            if (!row->list && j != 17 && !(syn && (j == 1 || j == 12)) && pl_rng_unit(&RNG) < (str == 1 ? 0.4f : 0.3f)) {
                float x = v->p[j];
                if (!(j == 15 && x <= 0.0f)) v->p[j] = step_val(spec(row, v->p), x, pl_rng_range(&RNG, -3, 3));
            }
        }
    }
    if (str > 1) pl_strncpy(v->name, "dice", NAME_N);
    for (r = 0; r < 3; r++) {                      /* the faders roll too */
        int8_t *x = r == 0 ? &k->tune : r == 1 ? &k->dec : &k->tone;
        int nv;
        if (lab_tonal(v->p) && r == 0) continue;   /* a synth's tune: the notes are the steps' */
        if (str == 1) nv = *x + pl_rng_range(&RNG, -1, 1);
        else nv = pl_rng_range(&RNG, -3, 3);
        *x = (int8_t)pl_clampi(nv, SH_LO[r], SH_HI[r]);
    }
    lab_changed(ch, snd);
}

/* ------------------------------------------------------------ parameter locks */

/* what a lock on value k of this sound is: a target (LT_*), one of the step's own values, or a sound lock */
int lab_lock_target(const float *p, int k)
{
    static const uint8_t DRUM[18] = {0, 0, LT_ATTACK, 0, LT_DMOD, LT_RATE, LT_AMOUNT, LT_FTYPE, LT_CUTOFF, LT_SYN + SY_RESO,
                                     LT_SHAPE, LT_NATK, LT_FDECAY, LT_SYN + SY_NOISE, LT_SYN + SY_DRIVE, LT_EQHZ, LT_EQDB, 0};
    static const uint8_t SYNTH[18] = {0, 0, LT_ATTACK, 0, LT_SYN + SY_MACHINE, LT_SYN + SY_COLOR, LT_SYN + SY_SUB, LT_FTYPE,
                                      LT_CUTOFF, LT_SYN + SY_RESO, LT_SYN + SY_FENV, LT_SYN + SY_GLIDE, LT_FDECAY,
                                      LT_SYN + SY_NOISE, LT_SYN + SY_DRIVE, LT_EQHZ, LT_EQDB, 0};
    if (k == 0) return LKT_VOICE;
    if (lab_lxr(p)) {
        int i;
        if (k == 1) return LKT_MODEL;
        if (k == 15) return LT_EQHZ;
        if (k == 16) return LT_EQDB;
        if (k == 17) return LKT_VOL;
        if (k < LK_LXR) return LKT_NONE;
        i = k - LK_LXR;
        if (i == LXR_P_FM1 && lxr_is_noise(lxr_type(p))) return LT_SYN + SY_NOISE;
        return i == LXR_P_COARSE ? LKT_PIT : i == LXR_P_DECAY ? LKT_LEN : i == LXR_P_VOLUME ? LKT_VOL : i == LXR_P_PAN ? LKT_PAN
             : i == LXR_P_ATTACK ? LT_ATTACK : i == LXR_P_CUTOFF ? LT_CUTOFF : i == LXR_P_RESO ? LT_SYN + SY_RESO
             : i == LXR_P_FTYPE ? LT_FTYPE : i == LXR_P_DRIVE ? LT_SYN + SY_DRIVE : LT_LXR + i;
    }
    if (k > 17) return LKT_NONE;
    if (k == 17) return LKT_VOL;
    if (lab_engine(p)) {
        const int i = k - 2;
        int r;
        if (k == 1) return LKT_MODEL;
        if (k >= 14) return DRUM[k];
        if (i == 0) return LKT_PIT;
        if (i == 1) return LKT_LEN;
        if (i >= 8) return LKT_NONE;                  /* (locks and LFOs reach knobs 3 .. 8 only) */
        r = hort_knob_role(lab_model(p), i);
        return r == HR_CUTOFF ? LT_CUTOFF : r == HR_RESO ? LT_SYN + SY_RESO : r == HR_DRIVE ? LT_SYN + SY_DRIVE
             : r == HR_NOISE ? LT_SYN + SY_NOISE : r == HR_ATTACK ? LT_ATTACK : LT_ENG + i - 2;
    }
    if (k == 1) return LKT_PIT;
    if (k == 3) return LKT_LEN;
    return lab_synth(p) ? SYNTH[k] : DRUM[k];
}

/* value k as a switch: its places (0: a plain value), where the sound has it, and their names */
int lab_lock_choices(const float *p, int k, int *at, const char *const **names)
{
    const labp_t *row;
    if (lab_lxr(p) && k >= LK_LXR) {
        const lxr_param_t *par = lxr_param(lxr_type(p), k - LK_LXR);
        if (!par->names) return 0;
        *at = pl_clampi(lxr_get(p, k - LK_LXR), par->min, par->max) - par->min;
        *names = par->names + par->min;
        return par->max - par->min + 1;
    }
    row = lab_row(p, k);
    if (!row->list) return 0;
    *at = pl_clampi((int)(p[k] + 0.5f), 0, row->nlist - 1);
    *names = row->list;
    return row->nlist;
}

/* a preset by what it is, so a sound lock keeps its sound when presets come and go elsewhere:
 * src an engine's model, 200 + a classic voice, 210 + an LXR kind, 220 your own; num its number among those */
static int ref_src(const float *p) { return lab_engine(p) ? lab_model(p) : 200 + pl_clampi((int)(p[0] + 0.5f), 0, 3); }
_Static_assert(HORT_NMODEL <= 200, "sound lock sources");
static int lxr_kind_of(int i) { uint8_t set[LXR_NPARAM]; int kind; lxr_preset(i, &kind, set); return kind; }

int lab_ref(int idx, int *src, int *num)
{
    int i, u, n = 0;
    if (idx < 0) return -1;
    if (idx < LAB_NF) {
        *src = ref_src(lab_f(idx).p);
        for (i = 0; i < idx; i++) n += ref_src(lab_f(i).p) == *src;
        *num = n;
        return 0;
    }
    idx -= LAB_NF;
    if (idx < lxr_preset_count()) {
        const int kind = lxr_kind_of(idx);
        for (i = 0; i < idx; i++) n += lxr_kind_of(i) == kind;
        *src = 210 + kind; *num = n;
        return 0;
    }
    idx -= lxr_preset_count();
    for (u = 0; u < NUSER; u++)
        if (user_used[u] && idx-- == 0) { *src = 220; *num = u; return 0; }
    return -1;
}

int lab_ref_find(int src, int num)
{
    int i, u, n = 0;
    if (src == 220) {
        if (num < 0 || num >= NUSER || !user_used[num]) return -1;
        for (u = 0; u < num; u++) n += user_used[u] != 0;
        return LAB_NF + lxr_preset_count() + n;
    }
    if (src >= 210) {
        for (i = 0; i < lxr_preset_count(); i++)
            if (lxr_kind_of(i) == src - 210 && n++ == num) return LAB_NF + i;
        return -1;
    }
    for (i = 0; i < LAB_NF; i++)
        if (ref_src(lab_f(i).p) == src && n++ == num) return i;
    return -1;
}

void lab_list_params(int idx, float *p, uint8_t *x)
{
    sound_t v = list_get(idx, 0, 0);
    pl_memcpy(p, v.p, sizeof v.p);
    if (x) pl_memcpy(x, v.x, sizeof v.x);
}

void lab_list_name(int idx, char *buf, int cap)
{
    sound_t v = list_get(idx, 0, 0);
    pl_strncpy(buf, v.name, (size_t)cap);
}

/* the place in the list a turn of VOICE gives for voice v: its first sound of the slot's family, else any; -1 none */
static int voice_pick(int v, int role)
{
    int i, pass;
    if (v == NVOICES - 1) return lxr_preset_count() ? LAB_NF + (role == 3 ? 0 : lxr_from(role)) : -1;
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < LAB_NF; i++)
            if (lab_voice(lab_f(i).p) == v && (pass || lab_family(lab_f(i).fam) == role)) return i;
    return -1;
}
static int model_of(const float *p) { return lab_lxr(p) ? lxr_kind(p) : lab_engine(p) ? lab_model(p) : 0; }

/* what a step's sound lock (ref) changed: how 1 its voice, 2 its model. With another voice the model counts only
 * if it is not the one that voice comes with: each shows, and is turned, on its own */
int lab_lock_marks(int ch, int snd, int ref, int how)
{
    const float *own = KIT(ch, snd).p;
    float p[ENG_NPARAM], d[ENG_NPARAM];
    int at;
    lab_list_params(ref, p, 0);
    if (how == 1) return lab_voice(p) != lab_voice(own);
    if (lab_voice(p) == lab_voice(own)) return model_of(p) != model_of(own);
    at = voice_pick(lab_voice(p), role_of(ch, snd));
    if (at < 0) return 0;
    lab_list_params(at, d, 0);
    return model_of(p) != model_of(d);
}

/* the sound lock a turn gives, from cur (a place in the list, -1: the slot's own sound); -1 back to its own.
 * how 0: the next preset; 1: the next voice; 2: the next engine model or LXR kind */
int lab_lock_walk(int ch, int snd, int cur, int how, int dir)
{
    const int n = list_len(), home = list_find(&KIT(ch, snd)), role = role_of(ch, snd);
    float p[ENG_NPARAM];
    int i;
    if (cur >= 0) lab_list_params(cur, p, 0);
    else pl_memcpy(p, KIT(ch, snd).p, sizeof p);
    if (how == 0) {
        i = cur >= 0 ? cur : home >= 0 ? home : dir > 0 ? -1 : 0;
        do i = ((i + dir) % n + n) % n;
        while (ch == TRK_PERC && wave_sound(list_get(i, 0, 0).p));
        return i == home ? -1 : i;
    }
    if (how == 1) {                                /* the voice */
        int v = lab_voice(p);
        for (v += dir; v >= 0 && v < NVOICES; v += dir) {
            if (!voice_ok(ch, v)) continue;
            if (v == lab_voice(KIT(ch, snd).p)) return -1;
            i = voice_pick(v, role);
            if (i >= 0) return i;
        }
        return cur;
    }
    if (lab_lxr(p)) {
        int kind = lxr_kind(p);
        for (kind += dir; kind >= 0 && kind < LXR_NKIND; kind += dir) {
            if (lab_lxr(KIT(ch, snd).p) && kind == lxr_kind(KIT(ch, snd).p)) return -1;
            for (i = 0; i < lxr_preset_count(); i++) if (lxr_kind_of(i) == kind) return LAB_NF + i;
        }
        return cur;
    }
    if (lab_engine(p)) {
        const int m = lab_model(p), cat = hort_cat(m), nm = hort_cat_n(cat);
        int at, f;
        for (at = 0; at < nm - 1 && hort_cat_model(cat, at) != m; at++)
            ;
        for (at += dir; at >= 0 && at < nm; at += dir) {
            const int to = hort_cat_model(cat, at);
            if (lab_engine(KIT(ch, snd).p) && to == lab_model(KIT(ch, snd).p)) return -1;
            f = engine_first(-1, to);
            if (f >= 0) return f;
        }
    }
    return cur;
}

/* ------------------------------------------------------------ the Filter and ADSR pages */

/* a synth from before the common envelope: its filter envelope (F.DECAY p[12], ENV p[10] octaves) becomes envelope 2
 * on the filter, as it played. p[12] 0 marks a sound already done */
void snd_convert(sound_t *v)
{
    float *p = v->p;
    const float fd = p[12];
    if (p[15] > 1.0f || p[15] < 0.0f || p[16] < 0.0f || p[16] > 1.0f) p[15] = p[16] = 0.0f;   /* (the eq's old values: now the sends, 0..1) */
    if (!lab_synth(p) || fd <= 0.0f) return;
    v->x[X_E2DEC] = (uint8_t)env_s_i(fd);          /* (kept with no filter sweep too: FM and sync follow it) */
    v->x[X_E2DEP] = (uint8_t)(int8_t)pl_clampi((int)pl_floorf(p[10] * (127.0f / 6.0f) + 0.5f), -127, 127);
    p[10] = p[12] = 0.0f;
}

static int acid(const float *p) { return lab_engine(p) && lab_model(p) == HORT_ACID; }
/* the filter type as the pages count it: low, band, high, bell, comb, the vowels U O A E I, lpg, the shelves, off. From
 * bell to the shelves they are in the sound's byte (5 .. 14) for every kind of voice; the others where the voice keeps its own filter */
static int ftype_of(const sound_t *v)
{
    const float *p = v->p;
    int t = v->x[X_FTYPE];
    if (t == 15) return 14;
    if (t >= 5) return t - 2;
    if (lab_synth(p)) { t = pl_clampi((int)(p[7] + 0.5f), 0, 3); return t < 3 ? t : 13; }
    if (lab_lxr(p)) t = lxr_ftype_kind(lxr_get(p, LXR_P_FTYPE));
    else if (acid(p)) t = t == 0 ? 1 : t == 4 ? 0 : t;
    else t = t <= 3 ? t : 0;
    return t ? t - 1 : 13;
}
static void ftype_put(sound_t *v, int o)
{
    static const uint8_t LXR_OF[3] = {0, 2, 1}, ACID_OF[15] = {0, 2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 4, 15},
                         X_OF[15] = {1, 2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 0, 15};
    float *p = v->p;
    const int syn = lab_synth(p), lxr = lab_lxr(p);
    if (!syn && !lxr) { v->x[X_FTYPE] = acid(p) ? ACID_OF[o] : X_OF[o]; return; }
    v->x[X_FTYPE] = (uint8_t)(o == 14 ? 15 : o >= 3 && o <= 12 ? o + 2 : 0);
    if (syn) p[7] = (float)(o < 3 ? o : 3);
    else lxr_put(p, LXR_P_FTYPE, o < 3 ? LXR_OF[o] : 7);
}

void env_view(const sound_t *v, envview_t *o)
{
    const float *p = v->p;
    float q;
    o->type = (uint8_t)ftype_of(v);
    o->oct = vcf_oct(v->x[X_ENV]);
    o->sus = (float)v->x[X_SUS] / 127.0f;
    o->rel = env_s(v->x[X_REL]);
    if (lab_synth(p)) {
        o->hz = p[8]; q = p[9]; o->oct = p[10]; o->atk = p[2]; o->dec = p[3];
    } else if (lab_lxr(p)) {
        const int a = lxr_get(p, LXR_P_ATTACK);
        o->hz = pl_clampf(lxr_cut_hz(lxr_get(p, LXR_P_CUTOFF), 44100.0f), 30.0f, 16000.0f);
        q = lxr_res_q(lxr_get(p, LXR_P_RESO));
        o->atk = a ? env_s(a) : 0.0f;
        o->dec = env_s(lxr_get(p, lxr_decay_param(lxr_kind(p))));
    } else if (lab_engine(p)) {
        const int a = attack_knob(lab_model(p));
        if (acid(p)) { o->hz = vcf_hz((int)p[4]); q = vcf_q((int)p[5]); o->oct = p[6] * (4.0f / 127.0f); }
        else { o->hz = vcf_hz(127 - v->x[X_CUT]); q = vcf_q(v->x[X_RES]); }
        o->atk = a < 0 ? atk_s(v->x[X_ATK]) : env_s(pl_clampi((int)p[2 + a], 0, 127)) - 0.005f;
        o->dec = env_s(pl_clampi((int)p[3], 0, 127));
    } else {
        o->hz = vcf_hz(127 - v->x[X_CUT]); q = vcf_q(v->x[X_RES]); o->atk = p[2]; o->dec = p[3];
    }
    o->res = pl_clampf(pl_log2f(pl_maxf(q, 0.5f) / 0.5f) / 4.585f, 0.0f, 1.0f);
}

static int classic(const float *p) { return !lab_synth(p) && !lab_lxr(p) && !lab_engine(p); }
/* ---- envelope 2: attack, decay, depth, where to. A classic drum, an LXR with a pitch envelope and Plaits have one of
 * their own (the noise's, the pitch's, the timbre's): that is where it goes unless it is sent elsewhere, and then the
 * knobs are theirs. Everything else, and a rerouted one, uses the sound's bytes */
static const char *const E2_NAME[E2_N] = {"off", "filt 1", "res 1", "filt 2", "res 2", "pitch", "level", "pan",
                                           "drive", "noise", "timbr", "harm", "morph",
                                           "eq hz", "eq db", "color", "sub", "amount", "rate"};
#define E2_NLIST 56                 /* the most places one sound's TO knob has */
static int lxr_has_pitch(const float *p) { return lxr_param(lxr_type(p), LXR_P_PAMOUNT)->label[0] != '-'; }
static int plaits_snd(const float *p) { return lab_plaits(p) >= 0; }
static int e2_own(const sound_t *v)                 /* is it on the voice's own envelope now? */
{
    const float *p = v->p;
    if (v->x[X_E2DEST]) return 0;
    if (classic(p)) return 1;
    if (lab_lxr(p)) return lxr_has_pitch(p);
    return plaits_snd(p) && knob_used(p, 7);
}
static int e2_usual(const float *p)                 /* where X_E2DEST 0 goes */
{
    if (classic(p)) return E2_NOISE;
    if (lab_synth(p)) return E2_CUT1;
    if (lab_lxr(p)) return lxr_has_pitch(p) ? E2_PITCH : E2_OFF;
    return plaits_snd(p) && knob_used(p, 7) ? E2_TIMBRE : E2_OFF;
}
#include "pl_e2live.h"
/* the voice's own knobs envelope 2 can move while a note sounds (X_E2DEST - E2_XKNOB) */
static int e2_knob_ok(const float *p, int j)
{
    if (lab_lxr(p)) {
        const lxr_param_t *q = lxr_param(lxr_type(p), j);
        if (j == LXR_P_COARSE || j == LXR_P_CUTOFF || j == LXR_P_RESO || j == LXR_P_DRIVE || j == LXR_P_FDRIVE ||
            j == LXR_P_VOLUME || j == LXR_P_PAN) return 0;    /* (pitch, filter 1, drive, level, pan have their own) */
        return q->label[0] != '-' && !q->names && ((E2_LIVE_LXR[lxr_type(p)] >> j) & 1u);
    }
    if (!lab_engine(p) || j < 2 || j >= HORT_NKNOB || !knob_used(p, j)) return 0;
    if (lab_plaits(p) >= 0) return j == 5 || j == 6;                    /* (2..4 have their own places) */
    return ((lab_model(p) == HORT_WTAB ? E2_LIVE_WTAB : E2_LIVE_HORT[lab_model(p)]) >> j) & 1;
}
/* the places the destination knob goes through, as codes (the usual one is stored as 0) */
static int e2_list(const float *p, uint8_t *out)
{
    const int nk = lab_lxr(p) ? LXR_NPARAM : lab_engine(p) ? HORT_NKNOB : 0;
    int d, n = 0;
    for (d = 0; d < E2_N; d++) {
        if (d == E2_EQHZ || d == E2_EQDB) continue;                     /* (the per sound eq is gone: a bell in a filter) */
        if (d == E2_NOISE && !classic(p) && !lab_synth(p)) continue;
        if (d >= E2_TIMBRE && d <= E2_MORPH && !plaits_snd(p)) continue;
        if ((d == E2_COLOR || d == E2_SUB) && !lab_synth(p)) continue;
        if ((d == E2_MODAMT || d == E2_MODRATE) && !classic(p)) continue;
        out[n++] = (uint8_t)d;
    }
    for (d = 0; d < nk && n < E2_NLIST; d++) if (e2_knob_ok(p, d)) out[n++] = (uint8_t)(E2_XKNOB + d);
    return n;
}
static int e2_dest(const sound_t *v)
{
    const int x = v->x[X_E2DEST];
    return x >= E2_XKNOB ? x : x && x <= E2_N ? x - 1 : e2_usual(v->p);
}
static int e2_at(const sound_t *v, const uint8_t *list, int n)
{
    int i, d = e2_dest(v);
    for (i = 0; i < n; i++) if (list[i] == d) return i;
    return 0;
}
static const char *e2_name(const float *p, int d)
{
    const char *l;
    if (d < E2_XKNOB) return E2_NAME[d < E2_N ? d : 0];
    d -= E2_XKNOB;
    if (lab_lxr(p))                                /* (the names that are two settings') */
        return d == LXR_P_PDECAY ? "p.dec" : d == LXR_P_PAMOUNT ? "p.amt" : d == LXR_P_CLEVEL ? "clk lv"
             : d == LXR_P_CPITCH ? "clk pt" : d < LXR_NPARAM ? lxr_param(lxr_type(p), d)->label : "off";
    if (!lab_engine(p) || d >= HORT_NKNOB) return "off";
    l = hort_knob(lab_model(p), d)->label;
    return lab_plaits(p) >= 0 && d == 6 ? "lpg" : l;
}
void env_view_e2(const sound_t *v, envview_t *o)
{
    const float *p = v->p;
    env_view(v, o);
    o->sus = 0.0f;
    o->rel = 0.005f;
    if (e2_own(v)) {
        if (classic(p)) { o->atk = p[11]; o->dec = p[12]; }
        else if (lab_lxr(p)) { o->atk = 0.0f; o->dec = env_s(lxr_get(p, LXR_P_PDECAY)); }
        else { o->atk = 0.0f; o->dec = env_s(pl_clampi((int)p[3], 0, 127)); }
    } else { o->atk = atk_s(v->x[X_E2ATK]); o->dec = env_s(v->x[X_E2DEC]); }
}
int env_e2_idle(const sound_t *v)
{
    const int d = e2_dest(v);
    envview_t o;
    if (d == E2_CUT1 || d == E2_RES1) {
        env_view(v, &o);
        return o.type == 13 && !lab_lxr(v->p) ? 1 : 0;   /* (an LXR's own filter is there either way) */
    }
    if ((d == E2_CUT2 || d == E2_RES2) && !classic(v->p)) return v->x[X_F2TYPE] == 0;
    return 0;
}
static void e2_text(const sound_t *v, int e, char *buf, int cap)
{
    const float *p = v->p;
    envview_t o;
    if (e == EV_E2DEST) { pl_strncpy(buf, e2_name(p, e2_dest(v)), (size_t)cap); return; }
    env_view_e2(v, &o);
    if (e2_own(v)) {
        if (classic(p)) {
            if (e == EV_E2DEP) g_fmt(buf, cap, "%d%%", (int)(p[13] * 100.0f + 0.5f));
            else fmt_ms(buf, cap, e == EV_E2ATK ? o.atk : o.dec);
        } else if (lab_lxr(p)) {
            if (e == EV_E2ATK) pl_strncpy(buf, "-", (size_t)cap);
            else g_fmt(buf, cap, "%d", lxr_get(p, e == EV_E2DEC ? LXR_P_PDECAY : LXR_P_PAMOUNT));
        } else {                                     /* Plaits: its time is the sound's DECAY */
            if (e != EV_E2DEP) pl_strncpy(buf, "-", (size_t)cap);
            else g_fmt(buf, cap, "%+d", (int)p[9]);
        }
        return;
    }
    if (e == EV_E2DEP) g_fmt(buf, cap, "%+d%%", (int)pl_floorf((float)(int8_t)v->x[X_E2DEP] * (100.0f / 127.0f) + 0.5f));
    else fmt_ms(buf, cap, e == EV_E2ATK ? o.atk : o.dec);
}
static float e2_frac(const sound_t *v, int e, int *bipolar)
{
    const float *p = v->p;
    envview_t o;
    uint8_t list[E2_NLIST];
    if (e == EV_E2DEST) { const int n = e2_list(p, list); return (float)e2_at(v, list, n) / (float)(n - 1); }
    env_view_e2(v, &o);
    if (e == EV_E2ATK) return o.atk < 0.002f ? 0.0f : pl_clampf(pl_log2f(o.atk / 0.002f) / 9.97f, 0.0f, 1.0f);
    if (e == EV_E2DEC) return pl_clampf(pl_log2f(pl_maxf(o.dec, 0.005f) / 0.005f) / 10.6f, 0.0f, 1.0f);
    if (e2_own(v)) {
        if (classic(p)) return p[13];
        if (lab_lxr(p)) return (float)lxr_get(p, LXR_P_PAMOUNT) / 127.0f;
        *bipolar = 1;
        return p[9] / 64.0f;
    }
    *bipolar = 1;
    return (float)(int8_t)v->x[X_E2DEP] / 127.0f;
}

/* filter 2's places: off, low, band, high, bell, low shelf, high shelf (the byte is the place) */
static int f2_of(const sound_t *v) { const int t = v->x[X_F2TYPE]; return t >= 1 && t <= 7 ? t : 0; }
void env_view2(const sound_t *v, envview_t *o)
{
    static const uint8_t AS[8] = {13, 0, 1, 2, 3, 11, 12, 14};   /* those places among filter 1's */
    const float *p = v->p;
    float q;
    env_view(v, o);
    if (classic(p)) {
        o->type = (uint8_t)pl_clampi((int)(p[7] + 0.5f), 0, 2);
        o->hz = p[8]; q = p[9]; o->oct = 0.0f;
    } else {
        o->type = AS[f2_of(v)];
        o->hz = vcf_hz(127 - v->x[X_F2CUT]); q = vcf_q(v->x[X_F2RES]); o->oct = vcf_oct(v->x[X_F2ENV]);
    }
    o->res = pl_clampf(pl_log2f(pl_maxf(q, 0.5f) / 0.5f) / 4.585f, 0.0f, 1.0f);
}

const char *env_label(const sound_t *v, int e)       /* what the knob does, for this sound's filter type */
{
    static const char *const N[8] = {"Cutoff", "Reso", "Type", "Env amt", "Attack", "Decay", "Sustain", "Release"};
    static const char *const N2[4] = {"Attack", "Decay", "Depth", "To"};
    if (e >= EV_E2ATK) return N2[(e - EV_E2ATK) & 3];
    if (e == EV_ENV2 && classic(v->p)) return "";                          /* (a drum's noise filter has none) */
    if (e == EV_RES || e == EV_RES2) {
        envview_t o;
        if (e == EV_RES2) env_view2(v, &o); else env_view(v, &o);
        if (o.type == 3 || o.type == 11 || o.type == 12) return "Gain";   /* the bell and the shelves */
        return "Reso";
    }
    return N[(e >= EV_CUT2 ? e - EV_CUT2 : e) & 7];
}

void env_text(const sound_t *v, int e, char *buf, int cap)
{
    static const char *const TYPE[15] = {"low", "band", "high", "bell", "comb", "form-u", "form-o", "form-a", "form-e",
                                          "form-i", "lpg", "lo shelf", "hi shelf", "off", "notch"};
    const float *p = v->p;
    envview_t o;
    if (e >= EV_E2ATK) { e2_text(v, e, buf, cap); return; }
    env_view(v, &o);
    if (e >= EV_CUT2) {                            /* filter 2: the same four, of its own */
        env_view2(v, &o);
        if (classic(p) && e == EV_ENV2) { buf[0] = 0; return; }
        e -= EV_CUT2;
    }
    if (lab_engine(p) && e == EV_DEC) { g_fmt(buf, cap, "%d", (int)p[3]); return; }     /* the engines' own units */
    if (lab_engine(p) && e == EV_ATK && attack_knob(lab_model(p)) >= 0) {
        g_fmt(buf, cap, "%d", (int)p[2 + attack_knob(lab_model(p))]);
        return;
    }
    switch (e) {
    case EV_CUT: fmt_hz(buf, cap, o.hz); break;
    case EV_RES:
        if (o.type == 3 || o.type == 11 || o.type == 12) g_fmt(buf, cap, "%+ddB", (int)pl_floorf((o.res - 0.5f) * 36.0f + 0.5f));
        else g_fmt(buf, cap, "%d%%", (int)(o.res * 100.0f + 0.5f));
        break;
    case EV_TYPE: pl_strncpy(buf, TYPE[o.type], (size_t)cap); break;
    case EV_ENV: {
        const int t = (int)pl_floorf(o.oct * 10.0f + 0.5f), a = t < 0 ? -t : t;
        if (!t) pl_strncpy(buf, "0", (size_t)cap);
        else g_fmt(buf, cap, "%c%d.%d", t < 0 ? '-' : '+', a / 10, a % 10);
        break;
    }
    case EV_ATK: fmt_ms(buf, cap, o.atk); break;
    case EV_DEC: fmt_ms(buf, cap, o.dec); break;
    case EV_SUS: g_fmt(buf, cap, "%d%%", (int)(o.sus * 100.0f + 0.5f)); break;
    default: fmt_ms(buf, cap, o.rel); break;
    }
}

float env_frac(const sound_t *v, int e, int *bipolar)
{
    envview_t o;
    int f2c = 0;                                     /* (the noise filter's second type knob has no off) */
    env_view(v, &o);
    *bipolar = 0;
    if (e >= EV_E2ATK) return e2_frac(v, e, bipolar);
    if (e >= EV_CUT2) {
        env_view2(v, &o);
        f2c = classic(v->p);
        if (f2c && e == EV_ENV2) return 0.0f;
        e -= EV_CUT2;
    }
    switch (e) {
    case EV_CUT: return pl_clampf(pl_log2f(o.hz / 30.0f) / 9.06f, 0.0f, 1.0f);
    case EV_RES: return o.res;
    case EV_TYPE: return (float)(f2c ? o.type : FT_POS(o.type)) / (f2c ? 13.0f : 14.0f);      /* off at the left, then low */
    case EV_ENV: *bipolar = 1; return pl_clampf(o.oct / 6.0f, -1.0f, 1.0f);
    case EV_ATK: return o.atk < 0.002f ? 0.0f : pl_clampf(pl_log2f(o.atk / 0.002f) / 9.97f, 0.0f, 1.0f);
    case EV_DEC: return pl_clampf(pl_log2f(pl_maxf(o.dec, 0.005f) / 0.005f) / 10.6f, 0.0f, 1.0f);
    case EV_SUS: return o.sus;
    default: return pl_clampf(pl_log2f(o.rel / 0.005f) / 9.64f, 0.0f, 1.0f);
    }
}

static int byte_add(uint8_t *b, int d) { *b = (uint8_t)pl_clampi(*b + d, 0, 127); return *b; }
static void lxr_add(float *p, int i, int d)
{
    const lxr_param_t *par = lxr_param(lxr_type(p), i);
    lxr_put(p, i, pl_clampi(lxr_get(p, i) + d, par->min, par->max));
}
static void knob_add(float *p, int k, int d)
{
    const hort_knob_t *h = hort_knob(lab_model(p), k - 2);
    p[k] = (float)pl_clampi((int)pl_floorf(p[k] + 0.5f) + d, h->min, h->max);
}

static void f2_set(sound_t *v, int e, int d)
{
    float *p = v->p;
    if (classic(p)) {                              /* the noise filter */
        const int k = e == EV_CUT2 ? 8 : e == EV_RES2 ? 9 : 7;
        if (e == EV_ENV2) return;
        if (k == 7) p[7] = (float)pl_clampi((int)(p[7] + 0.5f) + (d > 0 ? 1 : -1), 0, 2);
        else p[k] = step_val(&LABP[k], p[k], d);
        return;
    }
    if (e == EV_TYPE2) {
        v->x[X_F2TYPE] = (uint8_t)pl_clampi(f2_of(v) + (d > 0 ? 1 : -1), 0, 7);
        return;
    }
    if (!v->x[X_F2TYPE]) v->x[X_F2TYPE] = 1;       /* on: low */
    if (e == EV_CUT2) byte_add(&v->x[X_F2CUT], -d);
    else if (e == EV_RES2) byte_add(&v->x[X_F2RES], d);
    else v->x[X_F2ENV] = (uint8_t)(int8_t)pl_clampi((int8_t)v->x[X_F2ENV] + 2 * d, -127, 127);
}

static void e2_set(sound_t *v, int e, int d)
{
    float *p = v->p;
    if (e == EV_E2DEST) {
        uint8_t list[E2_NLIST];
        const int n = e2_list(p, list), to = list[pl_clampi(e2_at(v, list, n) + (d > 0 ? 1 : -1), 0, n - 1)];
        const int away = to != e2_usual(p);
        if (away && to != E2_OFF && !v->x[X_E2DEC]) v->x[X_E2DEC] = (uint8_t)env_s_i(0.2f);   /* to start: 200 ms, half way */
        if (away && to != E2_OFF && !v->x[X_E2DEP] && !lab_synth(p)) v->x[X_E2DEP] = 64;
        v->x[X_E2DEST] = (uint8_t)(!away ? 0 : to >= E2_XKNOB ? to : to + 1);
        return;
    }
    if (e2_own(v)) {
        if (classic(p)) {
            const int k = e == EV_E2ATK ? 11 : e == EV_E2DEC ? 12 : 13;
            p[k] = step_val(&LABP[k], p[k], d);
        } else if (lab_lxr(p)) {
            if (e != EV_E2ATK) lxr_add(p, e == EV_E2DEC ? LXR_P_PDECAY : LXR_P_PAMOUNT, d);
        } else if (e == EV_E2DEP) knob_add(p, 9, d);
        return;
    }
    if (e == EV_E2ATK) byte_add(&v->x[X_E2ATK], 2 * d);
    else if (e == EV_E2DEC) byte_add(&v->x[X_E2DEC], 2 * d);
    else v->x[X_E2DEP] = (uint8_t)(int8_t)pl_clampi((int8_t)v->x[X_E2DEP] + 2 * d, -127, 127);
}

void env_set(int ch, int snd, int e, int d)
{
    sound_t *v = &KIT(ch, snd);
    const sound_t was = *v;
    float *p = v->p;
    const int syn = lab_synth(p), lxr = lab_lxr(p), eng = lab_engine(p), ac = acid(p);
    const int plain = !syn && !lxr && !ac;         /* the filter in the sound's bytes */
    if (e >= EV_CUT2) {
        if (e >= EV_E2ATK) e2_set(v, e, d); else f2_set(v, e, d);
        if (pl_memcmp(&was, v, sizeof was)) lab_changed(ch, snd);
        return;
    }
    if (plain && (e == EV_CUT || e == EV_RES || e == EV_ENV) && !v->x[X_FTYPE]) v->x[X_FTYPE] = 1;   /* on: low */
    switch (e) {
    case EV_CUT:
        if (syn) p[8] = pl_clampf(p[8] * pl_exp2f((float)d / 12.0f), 30.0f, 16000.0f);
        else if (lxr) lxr_add(p, LXR_P_CUTOFF, d);
        else if (ac) knob_add(p, 4, d);
        else byte_add(&v->x[X_CUT], -d);
        break;
    case EV_RES:
        if (syn) p[9] = pl_clampf(p[9] * pl_exp2f((float)d / 8.0f), 0.5f, 12.0f);
        else if (lxr) lxr_add(p, LXR_P_RESO, d);
        else if (ac) knob_add(p, 5, d);
        else byte_add(&v->x[X_RES], d);
        break;
    case EV_TYPE: {                                /* places: off, low .. (a drum has no comb, place 5: its line is RAM) */
        int at = pl_clampi(FT_POS(ftype_of(v)) + (d > 0 ? 1 : -1), 0, 14);
        if (ch == TRK_PERC && at == 5) at = pl_clampi(at + (d > 0 ? 1 : -1), 0, 13);
        ftype_put(v, FT_PLACE(at));
        break;
    }
    case EV_ENV:
        if (syn) p[10] = pl_clampf(p[10] + 0.25f * (float)d, -4.0f, 6.0f);
        else if (ac) knob_add(p, 6, d);
        else v->x[X_ENV] = (uint8_t)(int8_t)pl_clampi((int8_t)v->x[X_ENV] + 2 * d, -127, 127);
        break;
    case EV_ATK:
        if (lxr) lxr_add(p, LXR_P_ATTACK, d);
        else if (eng) {
            if (attack_knob(lab_model(p)) >= 0) knob_add(p, 2 + attack_knob(lab_model(p)), d);
            else byte_add(&v->x[X_ATK], 2 * d);
        } else p[2] = step_val(&(syn ? LABP_S : LABP)[2], p[2], d);
        break;
    case EV_DEC:
        if (lxr) lxr_add(p, lxr_decay_param(lxr_kind(p)), d);
        else if (eng) knob_add(p, 3, d);
        else p[3] = step_val(&(syn ? LABP_S : LABP)[3], p[3], d);
        break;
    case EV_SUS:
        if (!v->x[X_SUS] && d > 0 && !v->x[X_REL]) v->x[X_REL] = 50;   /* a release to start with, ~70 ms */
        byte_add(&v->x[X_SUS], 2 * d);
        break;
    default: byte_add(&v->x[X_REL], 2 * d); break;
    }
    if (pl_memcmp(&was, v, sizeof was)) lab_changed(ch, snd);
}

/* what a lock on control e of this sound is */
int env_target(const float *p, int e)
{
    if (e >= EV_E2ATK) {
        const sound_t *v = &KIT(Q.cur, CH[Q.cur].last.snd & 3);      /* (its destination byte decides) */
        if (e != EV_E2DEST && e2_own(v)) {
            if (classic(p)) return e == EV_E2ATK ? LT_NATK : e == EV_E2DEC ? LT_FDECAY : LT_SYN + SY_NOISE;
            if (lab_lxr(p)) return e == EV_E2ATK ? LKT_NONE : LT_LXR + (e == EV_E2DEC ? LXR_P_PDECAY : LXR_P_PAMOUNT);
            return e == EV_E2DEP ? LT_ENG + 5 : LKT_NONE;
        }
        return LT_E2ATK + (e - EV_E2ATK);
    }
    const int own = lab_synth(p) || lab_lxr(p) || acid(p);   /* its CUTOFF and RESO are the filter's */
    switch (e) {
    case EV_CUT: return own ? LT_CUTOFF : LT_VCUT;
    case EV_RES: return own ? LT_SYN + SY_RESO : LT_VRES;
    case EV_TYPE: return LT_VTYPE;
    case EV_ENV: return LT_SYN + SY_FENV;
    case EV_ATK: return LT_ATTACK;
    case EV_DEC: return LT_VDEC;
    case EV_SUS: return LT_SUS;
    case EV_CUT2: return classic(p) ? LT_CUTOFF : LT_F2CUT;
    case EV_RES2: return classic(p) ? LT_SYN + SY_RESO : LT_F2RES;
    case EV_TYPE2: return classic(p) ? LT_FTYPE : LT_F2TYPE;
    case EV_ENV2: return classic(p) ? LKT_NONE : LT_F2ENV;
    default: return LT_REL;
    }
}
/* the TYPE switch a lock walks (11 places, as the knob): where this sound is */
int env_ftype_at(const sound_t *v) { return FT_POS(ftype_of(v)); }       /* its place on the knob: off first */
int env_f2type_at(const sound_t *v) { return f2_of(v); }
