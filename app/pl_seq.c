/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the sequencer, the punch-in effects, sounds and undo. A port of PlayLoop's
 * main.lua (the parts that are not drawing). Notes are scheduled ahead of the engine's clock and
 * played sample-accurately by pl_engine.c. */
#include "pl_app.h"
#include "pl_port.h"
#include "pl_gfx.h"

static void fxq_push(uint32_t t, uint16_t bits);

song_t S PL_POOL;
chan_t CH[NLANE];
static struct { int8_t mode, quiet; int start; } TH[NLANE] PL_POOL;
static int8_t G_ap[NLANE] PL_POOL, G_quiet[NLANE] PL_POOL;   /* the punch-in's anchor, worked out for all tracks at once */   /* each track's roll/repeat/half: since when (1.5);
                                                   quiet: a punch-in's roll or repeat leaves it out (2.1.1) */
settings_t SET;
sound_t USER[NUSER] PL_POOL;
/* a note that fires: what the LFOs do to it (seq_trigger reads HM while hm_on) */
typedef struct { float vol, pit, pan, dec, tone, ds, vs, fx[3]; uint8_t sk[ENG_NMOD]; int8_t sv[ENG_NMOD]; } hitmod_t;   /* sk: EM_* codes, sv -100..100 */
static hitmod_t HM PL_POOL;
static uint8_t hm_on PL_POOL;
uint8_t user_used[NUSER];
seq_t Q;
pl_rng_t RNG = {0x2545F491u};

const int8_t RATCHETS[5] = {1, 2, 3, 4, 6};
/* in knob order. A mask is read from its low bit: *--* is 1 + 8 */
const int8_t SUBS[NSUBS][2] = {
    {1, 0},
    {2, 1}, {2, 2},                                                    /* *-    -*                      */
    {3, 1}, {3, 2}, {3, 4}, {3, 3}, {3, 5}, {3, 6},                    /* *--  -*-  --*  **-  *-*  -**  */
    {4, 1}, {4, 2}, {4, 4}, {4, 8},                                    /* *---  -*--  --*-  ---*        */
    {4, 3}, {4, 6}, {4, 12}, {4, 9},                                   /* **--  -**-  --**  *--*        */
    {4, 7}, {4, 11}, {4, 13}, {4, 14},                                 /* ***-  **-*  *-**  -***        */
};
static const int8_t DEF_VOL[NTRK] = {7, 6, 5, 5};
static const int8_t KIT_TO[NTRK][4] = {{2, 3, 0, 1}, {1, 0, 3, 2}, {1, 3, 0, 0}, {2, 3, 0, 1}};
static const int8_t SKIPS[5] = {-2, -1, 1, 2, 4};

/* ------------------------------------------------------------ steps */

step_t step_default(int ch)
{
    step_t s;
    s.on = 1;
    s.vol = DEF_VOL[ch & 3];
    s.len = 6; s.pit = 0; s.bnd = 4; s.bln = 6; s.snd = 0;
    s.dly = 0; s.pan = 0; s.met = 1; s.mph = 0; s.prob = 100; s.rat = 1;
    return s;
}

int cond_index(const step_t *st)
{
    int c;
    for (c = 0; c < NSUBS; c++)
        if (SUBS[c][0] == st->met && SUBS[c][1] == st->mph) return c;
    return 0;
}
void cond_set(step_t *st, int c)
{
    c = pl_clampi(c, 0, NSUBS - 1);
    st->met = SUBS[c][0];
    st->mph = SUBS[c][1];
}
void sub_text(const step_t *st, char *s)
{
    int k, n = st->met > 1 ? st->met : 0;
    for (k = 0; k < n; k++) s[k] = (st->mph >> k) & 1 ? '*' : '-';
    s[n] = 0;
}

void step_place(int idx) { step_put(idx, 1); }
void step_put(int idx, int sound)                /* (sound 0: just set it, nothing is heard) */
{
    step_t st = CH[Q.cur].last;
    undo_touch(U_TRACK, CL.row[cur_lane()], cur_lane());
    st.on = 1;
    st.dly = 0; st.met = 1; st.mph = 0; st.prob = 100; st.rat = 1;
    if (Q.cur == TRK_PERC) st.snd = (int8_t)(cur_lane() - TRK_PERC);
    *trk_step_w(&TRK(cur_lane()), idx) = st;
    if (sound && !Q.playing) seq_trigger(cur_lane(), &st, eng_now(), 1.0f);
}

/* ------------------------------------------------------------ parameter locks */

int lk_at(int slot, int i) { return S.pat[slot].lk[i].at | ((S.pat[slot].lkhi[i >> 2] >> ((i & 3) * 2)) & 3) << 8; }
void lk_put(int slot, int i, int at)
{
    uint8_t *h = &S.pat[slot].lkhi[i >> 2];
    S.pat[slot].lk[i].at = (uint8_t)at;
    *h = (uint8_t)((*h & ~(3 << ((i & 3) * 2))) | ((at >> 8) & 3) << ((i & 3) * 2));
}
static void lk_drop(int slot, int i)
{
    lk_put(slot, i, 0);
    pl_memset(&S.pat[slot].lk[i], 0, sizeof(plock_t));
}

static int lk_find(int slot, int at, int tgt)
{
    int i;
    for (i = 0; i < NLOCK; i++)
        if (lk_at(slot, i) == at && (tgt >= LK_NUM ? S.pat[slot].lk[i].tgt >= LK_NUM : S.pat[slot].lk[i].tgt == tgt)) return i;
    return -1;
}

int lk_get(int slot, int lane, int step, int tgt)
{
    const int i = lk_find(slot, LK_AT(lane, step), tgt);
    return i >= 0 ? S.pat[slot].lk[i].val : 0;
}

int lk_set(int slot, int lane, int step, int tgt, int val)
{
    const int at = LK_AT(lane, step);
    int i = lk_find(slot, at, tgt), k;
    if (!val && tgt < LK_SRC) { if (i >= 0) lk_drop(slot, i); return 0; }
    for (k = 0; i < 0 && k < NLOCK; k++) if (!lk_at(slot, k)) i = k;
    if (i < 0) return -1;
    lk_put(slot, i, at);
    S.pat[slot].lk[i].tgt = (uint8_t)tgt; S.pat[slot].lk[i].val = (int8_t)val;
    return 0;
}

int lk_any(int slot, int lane, int step)
{
    int i;
    for (i = 0; i < NLOCK; i++) if (lk_at(slot, i) == LK_AT(lane, step)) return 1;
    return 0;
}

void lk_clear_step(int slot, int lane, int step)
{
    int i;
    for (i = 0; i < NLOCK; i++) if (lk_at(slot, i) == LK_AT(lane, step)) lk_drop(slot, i);
}

void lk_clear_lane(int slot, int lane)
{
    int i;
    for (i = 0; i < NLOCK; i++)
        if (lk_at(slot, i) && (lk_at(slot, i) - 1) / MAXSTEPS == lane) lk_drop(slot, i);
}

void lk_move(int slot, int from, int dst, int to, int step)
{
    int i, k = 0;
    lk_clear_step(dst, to, step);
    for (i = 0; i < NLOCK; i++) {
        if (lk_at(slot, i) != LK_AT(from, step)) continue;
        if (dst == slot) lk_put(slot, i, LK_AT(to, step));
        else {                                   /* into another row's table */
            while (k < NLOCK && lk_at(dst, k)) k++;
            if (k < NLOCK) { S.pat[dst].lk[k] = S.pat[slot].lk[i]; lk_put(dst, k, LK_AT(to, step)); }
            lk_drop(slot, i);
        }
    }
}

/* a step's locks again on another step of the same lane (the other's own go; as many as there is room for) */
void lk_copy_step(int slot, int lane, int from, int to)
{
    int i, k;
    lk_clear_step(slot, lane, to);
    for (i = 0; i < NLOCK; i++) {
        if (lk_at(slot, i) != LK_AT(lane, from)) continue;
        for (k = 0; k < NLOCK && lk_at(slot, k); k++) {}
        if (k == NLOCK) return;
        S.pat[slot].lk[k] = S.pat[slot].lk[i];
        lk_put(slot, k, LK_AT(lane, to));
    }
}

/* the steps [0, n) of a lane repeated at n: their locks too (as many as there is room for) */
void lk_double(int slot, int lane, int n)
{
    int i, k;
    for (i = 0; i < NLOCK; i++) {
        const int at = lk_at(slot, i), step = at ? (at - 1) % MAXSTEPS : 0;
        if (!at || (at - 1) / MAXSTEPS != lane || step < n || step >= 2 * n) continue;
        lk_drop(slot, i);                          /* (the copy takes the hidden steps' place) */
    }
    for (i = 0; i < NLOCK; i++) {
        const int at = lk_at(slot, i), step = at ? (at - 1) % MAXSTEPS : 0;
        if (!at || (at - 1) / MAXSTEPS != lane || step >= n || step + n >= MAXSTEPS) continue;
        for (k = 0; k < NLOCK; k++) if (!lk_at(slot, k)) break;
        if (k == NLOCK) return;
        S.pat[slot].lk[k] = S.pat[slot].lk[i];
        lk_put(slot, k, at + n);
    }
}

void lk_gc(int slot)
{
    int i;
    for (i = 0; i < NLOCK; i++) {
        const int at = lk_at(slot, i);
        if (at && !trk_step(&S.pat[slot].t[(at - 1) / MAXSTEPS], (at - 1) % MAXSTEPS)->on) lk_drop(slot, i);
    }
}

int lk_sound(int slot, int lane, int step)
{
    const int a = lk_find(slot, LK_AT(lane, step), LK_SRC), b = lk_find(slot, LK_AT(lane, step), LK_NUM);
    const plock_t *src, *num;
    if (a < 0 || b < 0) return -1;
    src = &S.pat[slot].lk[a]; num = &S.pat[slot].lk[b];
    return lab_ref_find((uint8_t)src->val, (num->tgt - LK_NUM) * 256 + (uint8_t)num->val);
}

int lk_set_sound(int slot, int lane, int step, int idx)
{
    const int at = LK_AT(lane, step);
    int src, num;
    const int a = lk_find(slot, at, LK_SRC), b = lk_find(slot, at, LK_NUM);
    if (a >= 0) lk_drop(slot, a);
    if (b >= 0) lk_drop(slot, b);
    if (idx < 0 || lab_ref(idx, &src, &num)) return 0;
    if (lk_set(slot, lane, step, LK_SRC, (int8_t)src)) return -1;
    if (lk_set(slot, lane, step, LK_NUM + (num >> 8 & 3), (int8_t)(num & 255))) { lk_set_sound(slot, lane, step, -1); return -1; }
    return 0;
}

static int8_t lk_step = -1;
void seq_lock_step(int step) { lk_step = (int8_t)step; }

/* ------------------------------------------------------------ effects */

int fx_list_index(int k, float a)
{
    const fxdef_t *d = &FXDEF[k];
    if (k == FX_ECHO) a = (a - 0.5f) * 2.0f;
    return pl_clampi((int)(a * d->nlist), 0, d->nlist - 1);
}

float fx_value_of(int k, float a)
{
    const fxdef_t *d = &FXDEF[k];
    if (a > fx_amt_max(k)) a = fx_amt_max(k);   /* (a song or a lane from before may hold more) */
    if (k == FX_ECHO && a < 0.5f)                /* free time: minus its ms */
        return -ECHO_MS0 * pl_powf(ECHO_MS1 / ECHO_MS0, (0.5f - pl_maxf(a, 0.0f)) * 2.0f);
    if (d->kind == 0) return d->list[fx_list_index(k, a)];
    if (d->kind == 2) return d->lo * pl_powf(d->hi / d->lo, a);
    return d->lo + a * (d->hi - d->lo);
}

float fx_value(int k)
{
    return fx_value_of(k, Q.fx_live[k] ? S.fxamt[k] : Q.fx_use[k]);
}

static float fx_default_amt(int k)
{
    const fxdef_t *d = &FXDEF[k];
    int i;
    if (d->kind == 0) {
        int idx = 0;
        for (i = 0; i < d->nlist; i++) if (d->list[i] == d->def) idx = i;
        if (k == FX_ECHO) return echo_amt(idx);
        return ((float)idx + 0.5f) / (float)d->nlist;
    }
    if (d->kind == 2) return pl_log2f(d->def / d->lo) / pl_log2f(d->hi / d->lo);
    return (d->def - d->lo) / (d->hi - d->lo);
}

void fx_text(int k, char *buf, int cap)
{
    const fxdef_t *d = &FXDEF[k];
    float a = Q.fx_live[k] ? S.fxamt[k] : Q.fx_use[k], v = fx_value_of(k, a);
    char t[16];
    if (k == FX_ECHO && v < 0.0f) { g_fmt(buf, cap, "%dms", (int)(0.5f - v)); return; }
    if (d->txt) { pl_strncpy(buf, d->txt[fx_list_index(k, a)], (size_t)cap); return; }
    if (d->bi) {                         /* filter: low pass left of the middle, high pass right */
        if (v < -4.0f) g_fmt(buf, cap, "low %d", (int)(-v));
        else if (v > 4.0f) g_fmt(buf, cap, "high %d", (int)v);
        else pl_strncpy(buf, "off", (size_t)cap);
        return;
    }
    if (d->dec1) {
        int t10 = (int)(v * 10.0f + 0.5f);
        g_fmt(buf, cap, "%d.%d%s", t10 / 10, t10 % 10, d->unit);
        return;
    }
    {
        int iv = (int)(v < 0.0f ? v - 0.5f : v + 0.5f);
        if (d->sign) g_fmt(t, sizeof t, "%+d", iv); else g_itoa(iv, t);
        g_fmt(buf, cap, "%s%s", t, d->unit);
    }
}

int fx_bend(int k, float delta)
{
    float before = fx_value_of(k, S.fxamt[k]);
    S.fxamt[k] = pl_clampf(pl_minf(S.fxamt[k], fx_amt_max(k)) + delta, 0.0f, fx_amt_max(k));
    return FXDEF[k].kind == 0 && fx_value_of(k, S.fxamt[k]) != before;
}

void echo_turn(int d)
{
    float a = S.fxamt[FX_ECHO];
    if (a >= 0.5f) {                     /* a note value a click; left of the shortest, free time */
        const int i = fx_list_index(FX_ECHO, a) + (d > 0 ? 1 : -1);
        a = i < 0 ? 0.5f - 1.0f / 255.0f : echo_amt(pl_mini(i, ECHO_N - 1));
    } else {
        a += (float)((d > 1 || d < -1) ? d * 4 : d) / 128.0f;
        if (a >= 0.5f) a = echo_amt(0);
    }
    S.fxamt[FX_ECHO] = pl_clampf(a, 0.0f, 1.0f);
}

uint16_t fx_engine_mask(uint16_t bits)
{
    uint16_t m = 0;
    int k;
    for (k = 0; k < NFX; k++)
        if ((bits >> k) & 1u) m |= FXDEF[k].eng;
    return m;
}

/* ------------------------------------------------------------ sound */

/* ------------------------------------------------------------ an outside MIDI clock (2.0)
 * Sync FOLLOW / BT FOLLOW: start, stop and the tempo come from outside (USB, or the Bluetooth link). The ticks'
 * times (samples, as they came) are followed by a small phase-locked loop: X.p where the last tick should have been,
 * X.t a tick's length (first the mean of the first 24, as FOMAJAM's clock.c; then each tick's error moves the
 * place a tenth and the length a little), so the bursts Bluetooth hands them over in average out. Each step is scheduled where its tick lies on that line (the
 * step k is tick 6k), never more than a quarter step off the plain tempo; a second without a tick: on at the last
 * tempo. The sound is never stretched, only the steps placed. */
static struct {
    uint8_t live;                        /* ticks are coming */
    uint32_t n, k, last;                 /* ticks since the start; how many were averaged; the last one's time */
    float t, p;                          /* a tick's length (samples); where tick n lies (from base) */
    uint32_t base;                       /* the outside start's time */
    uint32_t lost;                       /* ticks the last gap was counted as lost (taken back if the next is long too) */
    uint32_t spp;                        /* a Song Position Pointer: that step + 1, for the start or continue to come */
} X PL_POOL;                             /* (main loop only: the pool, RAM is short) */

static void start_here(void);
static void locate(uint32_t step);
void seq_clock_locate(uint32_t step) { if (seq_following()) X.spp = step + 1u; }
int seq_following(void) { return SET.sync == 3 || SET.sync == 5; }
float seq_ext_bpm(void) { return seq_following() && X.live && X.k >= 2u && X.t > 0.0f ? eng_sr() * 60.0f / (X.t * 24.0f) : 0.0f; }

float seq_step_samples(void)
{
    if (seq_following() && X.k >= 2u && X.t > 0.0f) return X.t * 6.0f;   /* (the last tempo, also when it stopped coming) */
    return eng_sr() * 60.0f / (float)S.bpm / 4.0f;
}

void seq_clock_in(uint8_t st, uint32_t at)
{
    if (!seq_following()) { X.live = 0; X.k = 0; return; }
    if (st == 0xF8u) {
        int32_t d = (int32_t)(at - X.last);
        float rel = (float)(int32_t)(at - X.base);
        uint32_t m = 1u;                 /* how many ticks this one stands for (1: none lost) */
        X.n++;
        if (SET.sync == 3 && X.live && X.k >= 24u && X.t > 0.0f && d >= 0 && (float)d < eng_sr()) {
            /* MIDI IN (stamped as they came): a clean gap of two ticks or more, on a steady tempo, is ticks lost
             * on the way (an overrun). Counted, so the steps stay on the leader's ticks; uncounted, each lost tick
             * put every step after it one tick late, for good (1.4.3: "drifting"). The gap and the place must both
             * say the same whole number; and the next gap must be a plain one, else it was the tempo that
             * dropped: the count is taken back and the tempo learnt anew. (Bluetooth: bursts, not counted.) */
            float g = (float)d / X.t, q = (rel - X.p) / X.t;
            if (X.lost && g >= 1.6f) {
                X.n -= X.lost;
                X.k = 0;
            } else if (g >= 1.6f) {
                uint32_t r = (uint32_t)(g + 0.5f);
                float dg = g - (float)r, dq = q - (float)r;
                if (r <= 96u && dg < 0.3f && dg > -0.3f && dq < 0.35f && dq > -0.35f) {
                    m = r;
                    X.n += m - 1u;
                }
            }
        }
        X.lost = m - 1u;
        if (X.live && d >= 0 && (float)d < eng_sr() && (X.t <= 0.0f || (float)d < X.t * (3.0f + (float)(m - 1u)))) {
            /* Repeated timestamps (Bluetooth bursts) can end the learning at a zero tick: a plain positive gap then
             * starts it anew, else the loop stays on zero for good (PR #3, zentreq). Any source: only a stuck clock. */
            if (X.t <= 0.0f && d > 0) X.k = 0;
            if (X.k < 24u) {             /* the first 24: their mean, the place as it came */
                X.k++;
                X.t += ((float)d / (float)m - X.t) / (float)X.k;
                X.p = rel;
            } else {                     /* then the loop */
                float pred = X.p + X.t * (float)m, e = rel - pred;
                if (e > X.t * 12.0f || e < -X.t * 12.0f) X.p = rel;   /* (half a beat off: taken as it is) */
                else { X.p = pred + e * 0.1f; X.t += e * 0.002f; }
            }
        } else {
            X.k = 0;
            X.t = X.t > 0.0f ? X.t : 0.0f;
            X.p = rel;
        }
        X.live = 1;
        X.last = at;
    } else if (st == 0xFAu || st == 0xFBu) {   /* start; continue: from a Song Position Pointer, else the top too */
        const uint32_t from = st == 0xFBu && X.spp ? X.spp - 1u : 0u;
        X.spp = 0;
        X.base = at;
        X.n = from * 6u;                         /* (6 ticks a step) */
        X.lost = 0;
        X.p = -(X.t > 0.0f ? X.t : 0.0f);        /* the first tick comes with the start: tick n + 1 at base */
        if (from) locate(from);
        else start_here();
        Q.next_sample = at;                      /* the first step at once (it is due) */
    } else if (st == 0xFCu) {
        if (Q.playing) seq_stop();
    }
}

/* the time of the step after this one: on the outside clock's line while it comes */
static uint32_t ext_step_time(uint32_t prev, float plain)
{
    float want, d;
    if (!seq_following() || !X.live || X.k < 2u || X.t <= 0.0f) return 0u;
    if ((int32_t)(eng_now() - X.last) > (int32_t)eng_sr()) { X.live = 0; X.k = 0; return 0u; }   /* gone */
    want = X.p + ((float)(Q.tick_count * 6u + 1u) - (float)X.n) * X.t;   /* (tick_count: the step to come) */
    d = want - (float)(int32_t)(prev - X.base);
    d = pl_clampf(d, plain * 0.75f, plain * 1.25f);
    return pl_f2u(d < 1.0f ? 1.0f : d);
}

/* Plaits' CHORD, STRMCH and CHIP: HARM picks the chord, so an LFO on it takes the nearest one that stays in key.
 * (TONE turns the same knob: on these the LFOs leave it alone) */
static void chord_in_key(int lane, const float *p, int pit, float *tone, float own_tone)
{
    const int e = lab_plaits(p);
    int j;
    if (e != 6 && e != 22 && e != 23) return;
    *tone = own_tone;
    for (j = 0; j < ENG_NMOD; j++) {
        int knob, to;
        if (HM.sk[j] != EM_KNOB) continue;
        knob = (int)p[4];
        to = rnd_chord_snap(lane, pit, pl_clampi(knob + (int)pl_floorf((float)HM.sv[j] * (0.005f * 127.0f) + 0.5f), 0, 127));
        HM.sv[j] = (int8_t)(to < 0 ? 0 : pl_clampi((int)pl_floorf((float)(to - knob) * (100.0f / 63.5f) + 0.5f), -100, 100));
    }
}

/* which of the track's steps st is (-1: none, a copy) */
static int step_of(const track_t *t, const step_t *st)
{
    int k;
    if (st->on) for (k = 0; k < MAXSTEPS; k++) if (trk_step(t, k) == st) return k;
    return -1;
}

static uint8_t hit_hold;                          /* the keyboard's note lasts as long as the key is down */
void seq_trigger(int i, const step_t *st, uint32_t when, float vm)
{
    float pit = (float)st->pit, dec = pl_powf(1.3f, (float)(st->len - 6)), amt = (float)st->bnd / 4.0f, xfm = 0.0f;
    const int trk = lane_trk(i), snd = lane_snd(i);   /* i: the lane */
    const shape_t *k = &SHAPE(trk, snd);
    float tune = k->tune, dk = k->dec, tone = k->tone, m = 0.0f;   /* morph: the punch-in and LFOs only */
    int to = trk == TRK_PERC ? k->to : snd;      /* (one sound: nothing to morph to) */
    const int row = CL.row[i];
    const pattern_t *pat = &S.pat[row];
    /* the step's locks: the scheduler says which step (an EVOLVE take is a copy), else the pointer does */
    const int step = lk_step >= 0 ? lk_step : step_of(&pat->t[i], st);
    const int sref = step >= 0 ? lk_sound(row, i, step) : -1;
    float lp[ENG_NPARAM];
    uint8_t lx[ENG_NX];
    const float *vp = KIT(trk, snd).p;           /* the sound this note plays */
    if (sref >= 0) { lab_list_params(sref, lp, lx); vp = lp; to = snd; }
    if (step >= 0) tone = pl_clampf(tone + (float)lk_get(row, i, step, LT_TONE) * 0.2f, -10.0f, 10.0f);
    if (Q.fx_on[FX_HALF]) { pit += fx_value(FX_HALF); dec *= 2.0f; }
    if (Q.fx_on[FX_FM]) xfm = fx_value(FX_FM) / 100.0f;
    if (Q.fx_on[FX_PITCH]) pit += pl_floorf(fx_value(FX_PITCH) + 0.5f);   /* every voice up or down */
    if (Q.fx_on[FX_MORPH]) m = fx_value(FX_MORPH) / 100.0f;               /* the punch-in */
    if (hm_on) {                                 /* the LFOs on this note */
        {   /* an LFO on the pitch: B S M and the tuned perc stay in the pattern's key */
            const int off = (int)pl_floorf(HM.pit + 0.5f);
            const int tonal = i < TRK_PERC || i == TRK_PERC + 3 || lab_synth(vp);
            if (off) pit += (float)(tonal ? rnd_key_snap(i, st->pit, off) - st->pit : off);
        }
        dec *= pl_exp2f(HM.dec);
        tone = pl_clampf(tone + HM.tone, -10.0f, 10.0f);
        if (HM.fx[0] >= 0.0f) xfm = fx_value_of(FX_FM, HM.fx[0]) / 100.0f;
        if (HM.fx[1] >= 0.0f) pit += pl_floorf(fx_value_of(FX_PITCH, HM.fx[1]) + 0.5f);
        if (HM.fx[2] >= 0.0f) m = fx_value_of(FX_MORPH, HM.fx[2]) / 100.0f;
    }
    if (m > 0.0f && to != snd && lab_synth(KIT(trk, snd).p) && !lab_synth(KIT(trk, to & 3).p)) {
        /* a synth towards a drum morphs to its own open take (pl_engine.c): its tune stays, no drift */
    } else if (m > 0.0f && to != snd) {
        const shape_t *b = &SHAPE(trk, to & 3);
        tune += (b->tune - tune) * m;
        dk += (b->dec - dk) * m;
        tone += (b->tone - tone) * m;
    } else {
        m = 0.0f;
    }
    {
        float v = (float)st->vol / 8.0f, pan = (float)st->pan / 4.0f;
        if (hm_on) {
            v = pl_clampf(((float)st->vol + HM.vol) / 8.0f, 0.0f, 1.0f);
            pan = pl_clampf(pan + HM.pan, -1.0f, 1.0f);
            if (v < 0.02f) return;                 /* turned all the way down */
        }
#ifdef PL_SIM
        { extern void sim_hit(int ch, uint32_t when, float vol, float pit, float pan, float xfm, float morph); sim_hit(i, when, v, pit, pan, xfm, m); }
#endif
        {
            int ds = 0, vs = 0;
            if (step >= 0) { ds = lk_get(row, i, step, LT_DSEND); vs = lk_get(row, i, step, LT_VERB); }
            if (hm_on) {
                chord_in_key(i, vp, st->pit + (int)pl_floorf(HM.pit + 0.5f), &tone, k->tone);
                eng_hit_mod(HM.sk, HM.sv);
                ds += (int)HM.ds; vs += (int)HM.vs;
            }
            eng_hit_locks(step >= 0 && lk_any(row, i, step) ? LK_AT(i, step) : 0, sref,
                          pl_clampi(ds, -100, 100), pl_clampi(vs, -100, 100));
            eng_hit_len(st->len | (hit_hold ? 0x80 : 0));
        }
        eng_trigger(i, snd, when, v * pl_exp2f(0.5f * pl_log2f(v)) * vm /* (vol/8)^1.5 */,
                    pit + tune, dec * pl_powf(1.2f, dk), amt, pl_powf(1.3f, (float)(st->bln - 6)),
                    pan, xfm, tone / 10.0f, to, m, row);
    }
}

static int8_t hit_vol;                           /* a velocity pad's hit: its volume 1..8 (0: the track's own) */
void seq_hit_vol(int v) { hit_vol = (int8_t)(v < 0 ? 0 : v > 8 ? 8 : v); }
/* the step the keyboard just recorded: its length is how long the key stays down */
static struct { int8_t lane; int8_t slot; int16_t pos; uint32_t t; } live_note = { -1, 0, 0, 0 };
void seq_hit_hold(int on) { hit_hold = (uint8_t)on; }
int seq_release(int ch, int snd)
{
    static const float L[12] = {0.25f, 0.4f, 0.55f, 0.7f, 0.85f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f};
    const int lane = lane_of(ch, snd);
    int k, best = 5;
    float held, bd = 1e9f;
    eng_release(lane);
    if (live_note.lane != lane) return 0;
    live_note.lane = -1;
    held = (float)(int32_t)(eng_now() - live_note.t) / seq_step_samples();
    for (k = 0; k < 12; k++) { const float d = pl_absf(L[k] - held); if (d < bd) { bd = d; best = k; } }
    trk_step_w(&S.pat[live_note.slot].t[lane], live_note.pos)->len = (int32_t)(best + 1);
    return 1;
}
static int8_t hit_pit = SEQ_NO_PIT;              /* the keyboard's note (semitones, SEQ_NO_PIT: the track's own) */
void seq_hit_pit(int p) { hit_pit = (int8_t)(p == SEQ_NO_PIT ? SEQ_NO_PIT : pl_clampi(p, -KEYS_RANGE, KEYS_RANGE)); }

void seq_audition(int ch, int snd)
{
    step_t st = CH[ch].last;
    st.snd = (int8_t)snd;
    if (hit_vol) st.vol = hit_vol;
    if (hit_pit != SEQ_NO_PIT) st.pit = hit_pit;
    if (ch != TRK_PERC) st.snd = 0;
    seq_trigger(lane_of(ch, snd), &st, eng_now(), 1.0f);
}

/* the engine reads the sounds straight from S.kit when a note fires (eng_set_kit_source): an edit is heard
 * on the next hit. These stay as the places where a sound changes. */
void kit_send(int ch, int snd) { (void)ch; (void)snd; }
void kit_send_slot(int n) { (void)n; }
void kit_send_all(void)
{
    eng_set_kit_source(S.kit, (int)sizeof(sound_t), (int)((const char *)S.kit[0][0][0].p - (const char *)&S.kit[0][0][0]));
    eng_set_lock_source(S.pat[0].lk, (int)sizeof(pattern_t), NLOCK, LT_SYN, LT_DSEND, LT_VCUT, lab_list_params);
}

/* pattern n comes up (played, shown or selected): one without a kit of its own takes a copy of the kit
 * in use, the way PlayLoop 1.1 carries the kit to an empty pattern */
void seq_enter_slot(int n, int before)
{
    if (n < 0 || n >= SLOTS || S.kown[n]) return;
    if (before < 0 || before >= SLOTS || before == n) before = 0;
    pl_memcpy(S.kit[n], S.kit[before], sizeof S.kit[n]);
    pl_memcpy(S.shape[n], S.shape[before], sizeof S.shape[n]);
    S.mx[n] = S.mx[before];
    pl_memcpy(S.lfo[n], S.lfo[before], sizeof S.lfo[n]);
    pl_memcpy(S.mtx[n], S.mtx[before], sizeof S.mtx[n]);
    S.kown[n] = 1;
    kit_send_slot(n);
}

uint32_t seq_swing_of(uint32_t tick)
{
    if (!(tick & 1u) || MX.swing <= 50) return 0;
    return pl_f2u((float)(MX.swing - 50) / 50.0f * seq_step_samples());
}

sound_t lab_factory(int n)
{
    sound_t v;
    int k;
    n = pl_clampi(n, 0, LAB_NF - 1);
    {
        const factory_t f = lab_f(n);
        for (k = 0; k < NAME_N; k++) v.name[k] = 0;     /* (all of it: sounds are compared and hashed whole) */
        pl_strncpy(v.name, f.name, NAME_N);
        for (k = 0; k < ENG_NPARAM; k++) v.p[k] = f.p[k];
        for (k = 0; k < ENG_NX; k++) v.x[k] = 0;
        lab_x(n, v.x);
    }
    snd_convert(&v);
    return v;
}

int lab_family(char f) { return f == 'K' ? 0 : f == 'S' ? 1 : f == 'H' ? 2 : f == 'T' ? LAB_TONE : 3; }
int lab_first(int fam)
{
    int n;
    for (n = 0; n < LAB_NF; n++)
        if (lab_family(lab_f(n).fam) == fam) return n;
    return 0;
}

int lab_home(int ch, int snd) { return ch == TRK_PERC ? lab_first(snd & 3) : lab_first(ch) + snd; }

void kit_default(void)                   /* the factory kit in every pattern; only the first owns it */
{
    int i, s, n;
    for (i = 0; i < NTRK; i++)
        for (s = 0; s < 4; s++) {
            S.kit[0][i][s] = lab_factory(lab_home(i, s));
            S.shape[0][i][s].tune = 0; S.shape[0][i][s].dec = 0; S.shape[0][i][s].tone = 0;
            S.shape[0][i][s].to = KIT_TO[i][s];
        }
    for (n = 1; n < SLOTS; n++) {
        pl_memcpy(S.kit[n], S.kit[0], sizeof S.kit[0]);
        pl_memcpy(S.shape[n], S.shape[0], sizeof S.shape[0]);
    }
    pl_memset(S.kown, 0, sizeof S.kown);
    S.kown[0] = 1;
}

static uint32_t mix_key PL_POOL;         /* whose mixes the engine has (clips_key) */
static uint8_t mix_sent PL_POOL;

int mix_verb(void) { return S.mix.verb <= 100 ? S.mix.verb : -(pl_clampi(S.mix.verb, 101, 200) - 100); }

int bm_hz(int v)                                  /* (120 to 150 Hz is the usual choice) */
{
    if (v <= 0) return 0;
    return (int)(40.0f * pl_exp2f(2.9069f * (float)(pl_mini(v, BM_N - 1) - 1) / (float)(BM_N - 2)) + 0.5f);   /* 40 * 7.5 ^ (0..1) */
}
void mix_send(void)
{
    mix_key = clips_key(); mix_sent = 1;
    float v = (float)S.mix.vol / 80.0f;
    int c;
    eng_set_mix(v > 0.0f ? pl_powf(v, 1.6f) : 0.0f, S.mix.comp / 100.0f, S.mix.drive / 100.0f, (float)mix_verb() / 100.0f);
    {   /* Tone, a DJ filter in the loops: the middle as they were, left darker, right opens up and cuts the lows */
        const float d = (float)((int)S.space.dtone - 50), vt = (float)((int)S.space.vtone - 50);
        const float dh = d > 0.0f ? d * d / 2500.0f : 0.0f, vh = vt > 0.0f ? vt * vt / 2500.0f : 0.0f;
        eng_set_space((float)S.space.dfb / 100.0f, 0.4f + d * (d < 0.0f ? 0.007f : 0.0116f), 0.3f * dh,
                      S.space.vdec ? verb_rt(S.space.vdec, mix_verb() < 0) : 0.0f, vt * 0.008f, 0.35f * vh);
    }
    {
        const comp_t *cp = &S.comp;
        eng_set_comp(comp_atk_ms(COMP_ATK_DEF + cp->atk), comp_rel_ms(COMP_REL_DEF + cp->rel), (float)cp->gain);
    }
    eng_set_mfx(S.mfx);
    eng_set_stereo(ENG_NCH, (float)S.mix.width / 100.0f, (float)S.mix.stz / 100.0f);
    eng_set_bassmono((float)bm_hz(S.mix.bmono));
    eng_set_echo_level((float)S.space.damt / 100.0f);
    eng_set_verb_level((float)S.space.vsend / 100.0f);
    for (c = 0; c < TRK_PERC; c++) {
        const tmix_t *t = &LMX(c).tmix[c];
        float g = (float)t->lev / 100.0f;
        eng_set_track(c, g > 0.0f ? pl_powf(g, 1.6f) : 0.0f, (float)t->pan / 8.0f, t->drive / 100.0f, t->verb / 100.0f);
        eng_set_delay_send(c, t->dly / 100.0f);
        eng_set_stereo(c, t->width / 100.0f, t->stz / 100.0f);
    }
    for (c = 0; c < 4; c++) {                /* P1..P4: their own on top of P's (of the clip's row) */
        const pmix_t *mx = &LMX(TRK_PERC + c);
        const tmix_t *a = &mx->tmix[TRK_PERC], *b = &mx->pmix[c];
        float g = (float)a->lev * (float)b->lev / 10000.0f;
        eng_set_track(TRK_PERC + c, g > 0.0f ? pl_powf(g, 1.6f) : 0.0f,
                      (float)b->pan / 8.0f,                 /* (D as a whole has no pan: each drum its own) */
                      (float)pl_clampi(a->drive + b->drive, 0, 100) / 100.0f,
                      (float)a->verb * (float)b->verb / 10000.0f);
        eng_set_delay_send(TRK_PERC + c, (float)pl_clampi(a->dly + b->dly, 0, 100) / 100.0f);
        eng_set_stereo(TRK_PERC + c, (float)a->width * (float)b->width / 10000.0f, (float)pl_clampi(a->stz + b->stz, 0, 100) / 100.0f);
    }
    for (c = 0; c < NLANE; c++) eng_set_slide(c, (float)LMX(c).slide[c] / 100.0f);
}

void tmix_default(void)
{
    int n, c;
    pl_memset(S.mx, 0, sizeof S.mx);                  /* centre, no drive, no delay, no slide */
    for (n = 0; n < SLOTS; n++) {
        for (c = 0; c < NTRK; c++) { S.mx[n].tmix[c].lev = 100; S.mx[n].tmix[c].verb = 100; S.mx[n].tmix[c].width = 100; }
        for (c = 0; c < 4; c++) { S.mx[n].pmix[c].lev = 100; S.mx[n].pmix[c].verb = 100; S.mx[n].pmix[c].width = 100; }
        S.mx[n].swing = 50;
    }
}

/* ------------------------------------------------------------ LFOs (1.5)
 * One for all tracks (0) and one per track (1..4). The wave runs on the step count, so it stays on the beat and
 * on an outside clock; it is read when a note fires (level, pitch, pan, delay, decay, tone, chance and the effects
 * that act on the notes: FM, PITCH, MORPH; a track's own LFO only on that track), at each step for the effects that
 * switch (REPEAT, ROLL, HALF, SKIP, REVERSE, TAPE, ECHO, SPEW, SWEEP: on in the top of the wave, the depth says how
 * often, at their own setting) and all the time for the ones that sweep (FILTER, CRUSH, FUZZ, RING: the LFO moves
 * the amount itself, the depth says how far). A punch-in held by hand wins. */
const uint8_t LFO_RATE[NLRATE] = {1, 2, 4, 8, 16, 32, 64, 128};

void lfo_default(void)
{
    int i;
    for (i = 0; i < SLOTS * NLFOS; i++) { lfo_t *l = &S.lfo[i / NLFOS][i % NLFOS]; l->shape = LS_SINE; l->rate = 4; l->tgt = LT_OFF; l->dep = 50; }
    pl_memset(S.mtx, 0, sizeof S.mtx);
}
/* which row's LFO n is shown and edited: a part's from the clip it plays, D's from the picked drum's, the one for
 * all tracks from the row last launched */
static int lfo_row(int n)
{
    const int m = LFO_OF(n);
    return m == 0 ? Q.cur_slot : m < LFO_DRUM - 1 ? CL.row[m - 1] : m == LFO_DRUM - 1 ? CL.row[lane_of(TRK_PERC, CH[TRK_PERC].last.snd)]
           : CL.row[TRK_PERC + m - LFO_DRUM];
}
lfo_t *lfo_cur(int n) { return &S.lfo[lfo_row(n)][n]; }
void d_spread(int lfo)
{
    const int from = CL.row[lane_of(TRK_PERC, CH[TRK_PERC].last.snd)];
    int c, q;
    for (c = 0; c < 4; c++) {
        const int to = CL.row[TRK_PERC + c];
        if (!lfo) S.mx[to].tmix[TRK_PERC] = S.mx[from].tmix[TRK_PERC];
        else for (q = 0; q < NLFOSET; q++) S.lfo[to][TRK_PERC + 1 + q * NLFO] = S.lfo[from][TRK_PERC + 1 + q * NLFO];
    }
}
static int lfo_on(const lfo_t *l) { return l->tgt != LT_OFF && l->dep != 0; }
int lfo_any(void) { int n; for (n = 0; n < NLFOS; n++) if (lfo_on(lfo_cur(n))) return 1; return 0; }
/* a drum lane has three: the one for all, D's, and its own */
static int lfo_drum(int lane) { return lane >= TRK_PERC ? LFO_DRUM + lane - TRK_PERC : -1; }
int lfo_of_lane(int lane)
{
    const lfo_t *r = S.lfo[CL.row[lane]];
    int b;
    for (b = 0; b < NLFOS; b += NLFO)
        if (lfo_on(&r[b]) || lfo_on(&r[b + lane_trk(lane) + 1]) || (lfo_drum(lane) >= 0 && lfo_on(&r[b + lfo_drum(lane)]))) return 1;
    return 0;
}

static float lfo_rnd(uint32_t a)                 /* the same for the same a: S+H repeats as the music does */
{
    a = a * 2654435761u ^ 0x9E3779B9u;
    a ^= a >> 15; a *= 0x2C1B3C6Du; a ^= a >> 12; a *= 0x297A2D39u; a ^= a >> 15;
    return (float)(a & 0xFFFFu) / 32767.5f - 1.0f;
}

static float wave_of(const lfo_t *l, int n, float pos)
{
    float ph = pos / (float)LFO_RATE[l->rate % NLRATE], c = pl_floorf(ph), f = ph - c;
    uint32_t k = (uint32_t)(int32_t)c + (uint32_t)n * 7919u;
    switch (l->shape) {
    case LS_SINE: return pl_fsin01(f);
    case LS_TRI: return f < 0.25f ? f * 4.0f : f < 0.75f ? 2.0f - f * 4.0f : f * 4.0f - 4.0f;
    case LS_RAMP: return 1.0f - 2.0f * f;
    case LS_SQUARE: return f < 0.5f ? 1.0f : -1.0f;
    case LS_STEP: return f < 0.5f ? 0.0f : 1.0f;
    case LS_SH: return lfo_rnd(k);
    case LS_DRIFT: {
        float a = lfo_rnd(k), b = lfo_rnd(k + 1u), u = f * f * (3.0f - 2.0f * f);
        return a + (b - a) * u;
    }
    default: return lfo_rnd((uint32_t)(int32_t)pl_floorf(pos) * 31u + (uint32_t)n * 7919u + 17u);   /* per hit */
    }
}

float lfo_wave(int n, float pos) { return wave_of(lfo_cur(n), n, pos); }

float seq_pos_now(void)
{
    float dur;
    if (!Q.playing) return -1.0f;
    dur = seq_step_samples();
    if (dur < 1.0f) return -1.0f;
    return (float)Q.tick_count - (float)(int32_t)(Q.next_sample - eng_now()) / dur;
}

/* a track's own LFO aims only at what can be done on one track: the notes, the sound, and of the effects REPEAT,
 * ROLL, SKIP (its steps), FM (its notes) and on D also MORPH (the others have one sound: nothing to morph to).
 * The rest works on the whole mix: the LFO for all tracks. The PITCH punch-in is not offered: it is PITCH. */
int lfo_tgt_ok(int n, int t)
{
    int k = t - LT_FX;
    if (t < 0 || t >= NLTGT) return 0;
    if (t < LT_FX || t >= LT_SYN) return 1;
    if (k == FX_PITCH) return 0;
    n = LFO_OF(n);
    if (n == 0) return 1;
    return k == FX_REP || k == FX_ROLL || k == FX_SKIP || k == FX_FM || (k == FX_MORPH && (n == TRK_PERC + 1 || n >= LFO_DRUM));
}

/* has this sound the thing target t moves? Each thing is offered once: what a voice already has under a shared
 * name (cutoff, drive ..) is not offered again as a knob, and TONE only where it is more than one of those */
static int snd_has(const sound_t *v, int t)
{
    const float *p = v->p;
    const int syn = lab_synth(p), eng = lab_engine(p), lxr = lab_lxr(p), drum = !syn && !eng && !lxr;
    const int m = eng ? lab_model(p) : 0, lt = lxr ? lxr_type(p) : 0;
    int role = HR_NONE, k;
    if (t == LT_TONE) return drum;
    if (t == LT_SUS || t == LT_REL) return 1;
    if (t == LT_VDEC) return 0;                  /* (the LFOs have DECAY; this one is the locks') */
    if (t >= LT_E2ATK) return t == LT_E2DEST || v->x[X_E2DEST] != 0 || (syn && (v->x[X_E2DEP] || v->x[X_E2DEC]));
    if (t >= LT_F2CUT) return !drum;             /* (a drum's: its noise filter, under CUTOFF) */
    if (t >= LT_VCUT) {                          /* the common filter where it is not the sound's CUTOFF / RESO */
        const int plain = !syn && !lxr && !(eng && m == HORT_ACID);
        return t == LT_VTYPE || plain;
    }
    if (t < LT_SYN || t == LT_DSEND || t == LT_VERB) return 1;
    if (t >= LT_ENG && t < LT_CUTOFF) {
        k = t - LT_ENG + 2;
        return eng && hort_knob(m, k)->label[0] != '-' && hort_knob_role(m, k) == HR_NONE;
    }
    if (t >= LT_LXR) {
        k = t - LT_LXR;
        if (!lxr || lxr_param(lt, k)->label[0] == '-') return 0;
        if (k == LXR_P_FM1 && lxr_is_noise(lt)) return 0;                       /* NOISE */
        return !(k == LXR_P_COARSE || k == LXR_P_DECAY || k == LXR_P_ATTACK || k == LXR_P_CUTOFF ||
                 k == LXR_P_RESO || k == LXR_P_FTYPE || k == LXR_P_DRIVE || k == LXR_P_VOLUME || k == LXR_P_PAN);
    }
    switch (t) {
    case LT_SYN + SY_NOISE: role = HR_NOISE; if (lxr) return lxr_is_noise(lt); break;
    case LT_SYN + SY_RESO: role = HR_RESO; if (lxr) return 1; break;
    case LT_SYN + SY_DRIVE: role = HR_DRIVE; if (lxr || (eng && !hort_has_drive(m))) return 1; break;
    case LT_CUTOFF: role = HR_CUTOFF; if (lxr) return 1; break;
    case LT_ATTACK: return 1;                 /* (an engine without the knob: the envelope's) */
    case LT_FTYPE: return drum;
    case LT_FDECAY: return drum;
    case LT_SYN + SY_FENV: return 1;
    case LT_EQHZ: case LT_EQDB: return 1;
    case LT_DMOD: case LT_RATE: case LT_AMOUNT: case LT_SHAPE: case LT_NATK: return drum;
    default: return syn;                                    /* MACHINE, COLOR, SUB, GLIDE, F.ENV */
    }
    if (eng)
        for (k = 2; k < HORT_NKNOB; k++) if (hort_knob_role(m, k) == role) return 1;
    return syn || drum;
}
int lfo_tgt_shown(int n, int t)
{
    int i, s;
    if (!lfo_tgt_ok(n, t)) return 0;
    if (t != LT_TONE && t < LT_SYN) return 1;
    n = LFO_OF(n);
    for (i = 0; i < NTRK; i++) {
        int from = 0, to = i == TRK_PERC ? 4 : 1;
        if (n >= LFO_DRUM) { if (i != TRK_PERC) continue; from = n - LFO_DRUM; to = from + 1; }
        else if (n > 0 && i != n - 1) continue;
        for (s = from; s < to; s++) if (snd_has(&KIT(i, s), t)) return 1;
    }
    return 0;
}

/* the list the TARGET knob goes through: the notes, the sound along its signal path, the punch-ins */
static int tgt_at(int i)
{
    static const uint8_t SOUND[] = {LT_CUTOFF, LT_SYN + SY_RESO, LT_SYN + SY_FENV, LT_FDECAY, LT_FTYPE, LT_ATTACK,
                                    LT_SYN + SY_MACHINE, LT_SYN + SY_COLOR, LT_SYN + SY_SUB, LT_SYN + SY_NOISE,
                                    LT_SYN + SY_GLIDE, LT_DMOD, LT_RATE, LT_AMOUNT, LT_SHAPE, LT_NATK};
    static const uint8_t ENV[] = {LT_VCUT, LT_VRES, LT_VTYPE, LT_F2CUT, LT_F2RES, LT_F2TYPE, LT_F2ENV, LT_SUS, LT_REL, LT_VDEC,
                                  LT_E2ATK, LT_E2DEC, LT_E2DEP, LT_E2DEST};
    static const uint8_t OUT_[] = {LT_SYN + SY_DRIVE, LT_EQHZ, LT_EQDB, LT_DSEND, LT_VERB};
    const int ns = (int)sizeof SOUND, ne = (int)sizeof ENV, no = (int)sizeof OUT_, nx = 6 + LXR_NPARAM;
    if (i < LT_FX) return i;
    i -= LT_FX;
    if (i < ns) return SOUND[i];
    i -= ns;
    if (i < ne) return ENV[i];
    i -= ne;
    if (i < nx) return i < 6 ? LT_ENG + i : LT_LXR + i - 6;
    i -= nx;
    if (i < no) return OUT_[i];
    return LT_FX + i - no;
}
int lfo_tgt_pos(int t) { int i; for (i = 0; i < NLTGT; i++) if (tgt_at(i) == t) return i; return 0; }
int lfo_tgt_next(int n, int t, int dir)
{
    int i = lfo_tgt_pos(t);
    for (i += dir; i >= 0 && i < NLTGT; i += dir) if (lfo_tgt_shown(n, tgt_at(i))) return tgt_at(i);
    return -1;
}

static int fx_sweeps(int k) { return k == FX_FILTER || k == FX_PITCH || k == FX_CRUSH || k == FX_FUZZ || k == FX_RING || k == FX_FM || k == FX_MORPH; }
static int fx_on_notes(int k) { return k == FX_FM || k == FX_PITCH || k == FX_MORPH; }

/* LFO n on effect k at pos: on or off, and the amount (0..1) */
static int lfo_fx(const lfo_t *l, int n, int k, float pos, float *amt)
{
    float w = wave_of(l, n, pos), d = (float)l->dep / 100.0f, ad = d < 0.0f ? -d : d, u;
    if (k == FX_FILTER || k == FX_PITCH) { *amt = 0.5f + 0.5f * w * d; return 1; }   /* (the middle: none) */
    if (l->shape == LS_STEP) u = d < 0.0f ? 1.0f - w : w;
    else u = ((d < 0.0f ? -w : w) + 1.0f) * 0.5f;
    if (fx_sweeps(k)) { *amt = u * ad; return *amt > 0.01f; }
    *amt = S.fxamt[k];
    return u > 1.0f - ad;
}

/* the effects an LFO switches at this step (and where they sweep the notes: none, those are per hit) */
static int lfo_step_fx(int k, float pos, float *amt)
{
    int n, on = 0;
    if (fx_sweeps(k) && k != FX_HALF) return 0;
    for (n = 0; n < NLFOS; n += NLFO)            /* the LFOs for all tracks (a track's own: its steps, in tick) */
        if (lfo_on(&CUR_LFO[n]) && CUR_LFO[n].tgt == LT_FX + k && lfo_fx(&CUR_LFO[n], n, k, pos, amt)) on = 1;
    return on;
}


/* A track's (or one drum's) own LFOs count from the bar line nearest its last unmute, a long one coming in where
 * it is expected: unmuted in a bar's second half, from the next line (until then they hold its start), else from
 * the line just passed. So a little early and a little late sound the same. The LFOs for all tracks run on
 * (they are shared). Only LFOs longer than a bar can tell. */
#define LFO_EARLY (STEPS / 2)            /* steps before a bar line that count as it: the nearest line */
static uint32_t lfo_zt[NTRK] PL_POOL, lfo_zl[NLANE] PL_POOL;
static uint8_t lfo_wt[NTRK] PL_POOL, lfo_wl[NLANE] PL_POOL;   /* muted at the last step */

static void lfo_unmutes(int restart)     /* restart: playback starts, every LFO from 0 */
{
    const uint32_t bar = (Q.tick_count + LFO_EARLY) / STEPS * STEPS;     /* (tick_count: the step to come) */
    int i;
    for (i = 0; i < NTRK; i++) {
        if (restart) lfo_zt[i] = 0;
        else if (lfo_wt[i] && !CH[i].mute) lfo_zt[i] = bar;
        lfo_wt[i] = (uint8_t)(CH[i].mute != 0);
    }
    for (i = 0; i < NLANE; i++) {
        if (restart) lfo_zl[i] = 0;
        else if (lfo_wl[i] && !lane_silent(i)) lfo_zl[i] = bar;
        lfo_wl[i] = (uint8_t)(lane_silent(i) != 0);
    }
}

uint32_t seq_lfo_zero(int n)
{
    const int m = LFO_OF(n);
    return m == 0 ? 0u : m < LFO_DRUM ? lfo_zt[m - 1] : lfo_zl[TRK_PERC + m - LFO_DRUM];
}

/* where LFO n is at step at: its own count, held at the start until it begins */
static float lfo_pos(int n, float at)
{
    const float p = at - (float)seq_lfo_zero(n);
    return p < 0.0f ? 0.0f : p;
}

/* ---- the matrix: slot i of a lane's clip; the lane the LFO page's pick means; the targets the TARGET knob walks
 * (those of an LFO on a value of the sound, not the punch-in effects); and a slot's source at this note */
mtx_t *mtx_at(int lane, int i) { return &S.mtx[CL.row[lane]][lane][i]; }
int mtx_lane(int n)
{
    const int m = LFO_OF(n);
    return m == 0 ? 0 : m < TRK_PERC + 1 ? m - 1 : m == TRK_PERC + 1 ? lane_of(TRK_PERC, CH[TRK_PERC].last.snd) : TRK_PERC + m - LFO_DRUM;
}
static int mtx_n(int lane) { return lane < TRK_PERC ? lane + 1 : LFO_DRUM + lane_snd(lane); }   /* (the LFO number of the lane's own) */
int mtx_tgt_next(int lane, int t, int dir)
{
    int i;
    for (i = lfo_tgt_pos(t) + dir; i >= 0 && i < NLTGT; i += dir) {
        const int u = tgt_at(i);
        if (!(u >= LT_FX && u < LT_SYN) && lfo_tgt_shown(mtx_n(lane), u)) return u;
    }
    return -1;
}
int mtx_lane_any(int lane)
{
    int i;
    for (i = 0; i < NMTX; i++) if (mtx_at(lane, i)->tgt != LT_OFF && mtx_raw(mtx_at(lane, i)) != 0) return 1;
    return 0;
}
static float mtx_src(int src, int lane, const step_t *st, float at)
{
    const int q = mtx_n(lane) + (src == MS_LFO2 ? NLFO : 0);
    switch (src) {
    case MS_LFO1: case MS_LFO2: {
        const lfo_t *l = &S.lfo[CL.row[lane]][q];
        return l->shape == LS_HIT ? (float)pl_rng_range(&RNG, -1000, 1000) / 1000.0f : wave_of(l, q, lfo_pos(q, at));
    }
    case MS_VEL: return pl_clampf((float)st->vol / 8.0f, 0.0f, 1.0f);
    case MS_NOTE: return pl_clampf((float)st->pit / 24.0f, -1.0f, 1.0f);
    default: return (float)pl_rng_range(&RNG, -1000, 1000) / 1000.0f;
    }
}

/* the value t of the sound moves by m (-1..1) for this note: the sound's own (a slot of HM.sk), or the note's */
static void hit_apply(int t, float m, int *ns, float *p, float *dl)
{
    if ((t >= LT_SYN && t < LT_DSEND) || t >= LT_VCUT) {
        if (*ns < ENG_NMOD) {
            HM.sk[*ns] = (uint8_t)(t >= LT_VCUT ? EM_VCUT + t - LT_VCUT : t - LT_SYN + 1);
            HM.sv[(*ns)++] = (int8_t)pl_clampi((int)(m * 100.0f), -100, 100);
        }
        return;
    }
    switch (t) {
    case LT_LEVEL: HM.vol += m * 8.0f; break;
    case LT_PITCH: HM.pit += m * 12.0f; break;
    case LT_PAN: HM.pan += m; break;
    case LT_DELAY: *dl += m * 8.0f; break;
    case LT_DECAY: HM.dec += m * 2.0f; break;
    case LT_TONE: HM.tone += m * 10.0f; break;
    case LT_DSEND: HM.ds += m * 100.0f; break;
    case LT_VERB: HM.vs += m * 100.0f; break;
    default: *p += m * 100.0f; break;           /* LT_CHANCE */
    }
}

static void lfo_hit(int lane, const step_t *st, float at, int *prob, int *dly)
{
    const int which[3] = {0, lane_trk(lane) + 1, lfo_drum(lane)};
    static const uint8_t NOTE_FX[3] = {FX_FM, FX_PITCH, FX_MORPH};
    int i, n, ns = 0;
    float p = (float)*prob, dl = (float)*dly;
    HM.vol = HM.pit = HM.pan = HM.dec = HM.tone = HM.ds = HM.vs = 0.0f;
    HM.fx[0] = HM.fx[1] = HM.fx[2] = -1.0f;
    pl_memset(HM.sk, 0, sizeof HM.sk);
    for (i = 0; i < 3 * NLFOSET; i++) {            /* LFO 1 of all, the track, the drum; then LFO 2 of each, and so on */
        const lfo_t *l;
        float m, pos;
        n = which[i % 3];
        if (n < 0) continue;
        n += i / 3 * NLFO;
        l = &S.lfo[CL.row[lane]][n];
        if (!lfo_on(l)) continue;
        pos = lfo_pos(n, at);
        if (l->tgt >= LT_FX && l->tgt < LT_SYN) {
            int k = l->tgt - LT_FX, j;
            float a;
            for (j = 0; j < 3; j++)
                if (NOTE_FX[j] == k && (lfo_fx(l, n, k, pos, &a) || k == FX_MORPH)) HM.fx[j] = a;   /* MORPH: its low
                     * end too (2.0.1 let the knob's morph through there: a jump at the bottom of each wave) */
            continue;
        }
        m = (l->shape == LS_HIT ? (float)pl_rng_range(&RNG, -1000, 1000) / 1000.0f : wave_of(l, n, pos)) * (float)l->dep / 100.0f;
        hit_apply(l->tgt, m, &ns, &p, &dl);
    }
    for (i = 0; i < NMTX; i++) {                   /* the matrix of the lane's clip */
        const mtx_t *x = mtx_at(lane, i);
        if (x->tgt == LT_OFF || mtx_raw(x) == 0) continue;
        hit_apply(x->tgt, mtx_src(x->src, lane, st, at) * (float)mtx_raw(x) / 31.0f, &ns, &p, &dl);
    }
    *prob = pl_clampi((int)(p + 0.5f), 0, 100);
    *dly = pl_clampi((int)pl_floorf(dl + 0.5f), pl_mini(*dly, 0), 7);   /* (an LFO only delays: early is the step's own) */
    hm_on = 1;
}

/* ------------------------------------------------------------ patterns */

int pattern_has_notes(int slot)
{
    int i, s;
    for (i = 0; i < NLANE; i++)
        for (s = 0; s < MAXSTEPS; s++)
            if (trk_step(&S.pat[slot].t[i], s)->on) return 1;
    return 0;
}

static void track_init(track_t *t)
{
    pl_memset(t, 0, sizeof *t);
    t->len = STEPS;
    t->div = 1;
}

void pattern_clear(int slot)
{
    int i;
    for (i = 0; i < NLANE; i++) track_init(&S.pat[slot].t[i]);
    pl_memset(S.pat[slot].fx, 0, sizeof S.pat[slot].fx);
    pl_memset(S.pat[slot].lk, 0, sizeof S.pat[slot].lk);
    pl_memset(S.pat[slot].lkhi, 0, sizeof S.pat[slot].lkhi);
}

void p_split(pattern_t *p)               /* P1's lane may hold notes of any of P's sounds: each to its own */
{
    const int len = p->t[TRK_PERC].len, div = p->t[TRK_PERC].div;
    int k, s;
    for (k = 1; k < 4; k++) {
        track_init(&p->t[TRK_PERC + k]);
        p->t[TRK_PERC + k].len = (uint8_t)len;
        p->t[TRK_PERC + k].div = (uint8_t)div;
    }
    for (s = 0; s < STEPS; s++) {
        step_t *st = &p->t[TRK_PERC].s0[s];
        k = st->snd & 3;
        if (!st->on) st->snd = 0;
        else if (k) { p->t[TRK_PERC + k].s0[s] = *st; st->on = 0; st->snd = 0; }
    }
}

/* a song from before B, S and M had one sound: in each pattern the sound a track played (the most, if several)
 * moves to its slot 1, so it sounds as it did */
void one_sound(int slot)
{
    int t, s, k, best;
    for (t = 0; t < TRK_PERC; t++) {
        track_t *tr = &S.pat[slot].t[t];
        int n[4] = {0, 0, 0, 0};
        for (s = 0; s < STEPS; s++) if (tr->s0[s].on) n[tr->s0[s].snd & 3]++;
        for (best = 0, k = 1; k < 4; k++) if (n[k] > n[best]) best = k;
        if (best) {
            const sound_t v = S.kit[slot][t][0];
            const shape_t sh = S.shape[slot][t][0];
            S.kit[slot][t][0] = S.kit[slot][t][best]; S.kit[slot][t][best] = v;
            S.shape[slot][t][0] = S.shape[slot][t][best]; S.shape[slot][t][best] = sh;
            S.kown[slot] = 1;
        }
        for (s = 0; s < STEPS; s++) tr->s0[s].snd = 0;
    }
}

void pattern_copy(int dst, int src)      /* the notes, the kit and the mix */
{
    S.pat[dst] = S.pat[src];
    S.mx[dst] = S.mx[src];
    pl_memcpy(S.lfo[dst], S.lfo[src], sizeof S.lfo[dst]);
    pl_memcpy(S.mtx[dst], S.mtx[src], sizeof S.mtx[dst]);
    pl_memcpy(S.kit[dst], S.kit[src], sizeof S.kit[dst]);
    pl_memcpy(S.shape[dst], S.shape[src], sizeof S.shape[dst]);
    S.kown[dst] = S.kown[src];
    kit_send_slot(dst);
}

void track_clear(int slot, int ch)
{
    trk_wipe(&S.pat[slot].t[ch]);
}

int clip_has_notes(int row, int lane)
{
    const track_t *t = &S.pat[row].t[lane];
    int s;
    for (s = 0; s < MAXSTEPS; s++) if (trk_step(t, s)->on) return 1;
    return 0;
}
void clip_clear(int row, int lane)
{
    lk_clear_lane(row, lane);
    track_clear(row, lane);
}
void clip_pack(clip_t *c, int row, int lane)
{
    const int trk = lane_trk(lane), snd = lane_snd(lane), n = lane < TRK_PERC ? lane + 1 : LFO_DRUM + snd;
    int q;
    pl_memset(c, 0, sizeof *c);
    pl_memcpy(&c->t, &S.pat[row].t[lane], sizeof c->t);
    pl_memcpy(c->lk, S.pat[row].lk, sizeof c->lk);
    pl_memcpy(c->lkhi, S.pat[row].lkhi, sizeof c->lkhi);
    pl_memcpy(&c->v, &S.kit[row][trk][snd], sizeof c->v);
    c->sh = S.shape[row][trk][snd];
    c->m = lane < TRK_PERC ? S.mx[row].tmix[lane] : S.mx[row].pmix[snd];
    c->slide = S.mx[row].slide[lane];
    c->row = (uint8_t)row;
    c->kown = S.kown[row];
    for (q = 0; q < NLFOSET; q++) c->lfo[q] = S.lfo[row][n + q * NLFO];
    pl_memcpy(c->mtx, S.mtx[row][lane], sizeof c->mtx);
}
/* into row c->row; the other parts there keep their locks. 0: no room for them all */
static int clip_put(const clip_t *c, int row, int lane)
{
    const int trk = lane_trk(lane), snd = lane_snd(lane), n = lane < TRK_PERC ? lane + 1 : LFO_DRUM + snd;
    int q, i, k = 0, ok = 1;
    S.pat[row].t[lane] = c->t;
    lk_clear_lane(row, lane);
    for (i = 0; i < NLOCK; i++) {
        const int at = c->lk[i].at | ((c->lkhi[i >> 2] >> ((i & 3) * 2)) & 3) << 8;
        if (!at || (at - 1) / MAXSTEPS != lane) continue;
        while (k < NLOCK && lk_at(row, k)) k++;
        if (k == NLOCK) { ok = 0; break; }
        S.pat[row].lk[k] = c->lk[i];
        lk_put(row, k, at);
    }
    S.kit[row][trk][snd] = c->v;
    S.shape[row][trk][snd] = c->sh;
    if (lane < TRK_PERC) S.mx[row].tmix[lane] = c->m; else S.mx[row].pmix[snd] = c->m;
    S.mx[row].slide[lane] = c->slide;
    for (q = 0; q < NLFOSET; q++) S.lfo[row][n + q * NLFO] = c->lfo[q];
    pl_memcpy(S.mtx[row][lane], c->mtx, sizeof c->mtx);
    return ok;
}
void clip_unpack(const clip_t *c, int lane)
{
    (void)clip_put(c, c->row, lane);
    S.kown[c->row] = c->kown;
}
/* lane sl's clip of row src as lane dl's of row dst, but for its notes (the caller copies those: a drum's steps name its sound):
 * the sound, shape, mix, LFOs, matrix and locks go along. 0: no room for its locks */
int clip_lane_move(int dst, int dl, int src, int sl)
{
    clip_t c;
    track_t keep;
    int i, ok;
    seq_enter_slot(dst, src);
    clip_pack(&c, src, sl);
    for (i = 0; i < NLOCK; i++) {                         /* (the locks' places carry the lane) */
        const int at = c.lk[i].at | ((c.lkhi[i >> 2] >> ((i & 3) * 2)) & 3) << 8;
        int to;
        if (!at || (at - 1) / MAXSTEPS != sl) continue;
        to = at + (dl - sl) * MAXSTEPS;
        c.lk[i].at = (uint8_t)(to & 255);
        c.lkhi[i >> 2] = (uint8_t)((c.lkhi[i >> 2] & ~(3 << ((i & 3) * 2))) | ((to >> 8) & 3) << ((i & 3) * 2));
    }
    keep = S.pat[dst].t[dl];
    ok = clip_put(&c, dst, dl);
    S.pat[dst].t[dl] = keep;
    return ok;
}
static void lane_mute(int l, int on);
/* the clips at (row ra, lane la) and (row rb, lane lb) have changed places: a part that was playing one carries on with it where it went, from the
 * step it was at, and one waiting to come in waits with it. A part left with the other's clip, which was not playing, goes quiet (a stopped part) */
void clip_follow(int la, int ra, int lb, int rb)
{
    int pa, pb, qa, qb, na, nb;
    if (la == lb) {
        if (CL.row[la] == ra) CL.row[la] = (uint8_t)rb; else if (CL.row[la] == rb) CL.row[la] = (uint8_t)ra;
        if (CL.next[la] == ra) CL.next[la] = (int8_t)rb; else if (CL.next[la] == rb) CL.next[la] = (int8_t)ra;
        return;
    }
    pa = CL.row[la] == ra; pb = CL.row[lb] == rb;
    qa = CL.next[la] == ra; qb = CL.next[lb] == rb;
    na = qb ? ra : qa ? -1 : CL.next[la];
    nb = qa ? rb : qb ? -1 : CL.next[lb];
    {
        const int pos_a = CH[la].pos, loop_a = CH[la].loop, ma = lane_muted(la), pos_b = CH[lb].pos, loop_b = CH[lb].loop, mb = lane_muted(lb);
        const uint32_t st_a = CL.start[la], st_b = CL.start[lb];
        if (pa) {
            CL.row[lb] = (uint8_t)rb; CL.start[lb] = st_a; CH[lb].loop = loop_a;
            CH[lb].pos = pos_a < 0 ? pos_a : pos_a % pl_maxi(trk_len(&S.pat[rb].t[lb]), 1);
            lane_mute(lb, ma);
        }
        if (pb) {
            CL.row[la] = (uint8_t)ra; CL.start[la] = st_b; CH[la].loop = loop_b;
            CH[la].pos = pos_b < 0 ? pos_b : pos_b % pl_maxi(trk_len(&S.pat[ra].t[la]), 1);
            lane_mute(la, mb);
        }
        if (pa && !pb && !ma) lane_mute(la, 1);          /* (its clip left: the part is quiet, like a stopped one) */
        if (pb && !pa && !mb) lane_mute(lb, 1);
    }
    CL.next[la] = (int8_t)na;
    CL.next[lb] = (int8_t)nb;
}
int clip_copy(int dst, int src, int lane)
{
    clip_t c;
    seq_enter_slot(dst, src);
    clip_pack(&c, src, lane);
    return clip_put(&c, dst, lane);
}

void song_new(void)
{
    int n, k;
    for (n = 0; n < SLOTS; n++) pattern_clear(n);
    pl_memset(&S.list, 0, sizeof S.list);
    S.list.n = 1;
    song_row(0)->rep = 1;
    clips_reset(0);
    S.song_on = 0;
    S.bpm = 120;
    for (k = 0; k < NFX; k++) S.fxamt[k] = fx_default_amt(k);
    S.mix.vol = 80; S.mix.comp = 0; S.mix.drive = 0; S.mix.verb = 0; S.mix.width = 100; S.mix.stz = 0; S.mix.scale = 0; S.mix.bmono = 0;
    S.space = SPACE_DEF;
    pl_memset(&S.comp, 0, sizeof S.comp);
    { static const uint8_t d[3][4] = MFX_DEF; pl_memcpy(S.mfx, d, sizeof S.mfx); }
    tmix_default();
    lfo_default();
    kit_default();
    Q.drums_all = 1;
}

/* ------------------------------------------------------------ the song's rows */

void song_mutes(int row)
{
    const int m = song_row(row)->mute;
    int i;
    for (i = 0; i < NTRK; i++) CH[i].mute = (uint8_t)((m >> i) & 1);
    CH[TRK_PERC].smute = (uint8_t)(m >> 4);
}

int song_row_playing(void)
{
    return S.song_on && Q.playing && Q.song_play > 0 && Q.song_pos > 0 && Q.song_pos <= S.list.n ? Q.song_pos - 1 : -1;
}

void song_row_insert(int row)
{
    const int at = row + 1;
    int i;
    if (S.list.n >= SONG_MAX || row < 0 || row >= S.list.n) return;
    for (i = S.list.n; i > at; i--) *song_row(i) = *song_row(i - 1);
    *song_row(at) = *song_row(row);
    S.list.n++;
    if (!Q.song_play) { if (at < Q.song_pos) Q.song_pos++; }         /* (the playing or next row stays that one) */
    else if (at <= Q.song_pos - 1) Q.song_pos++;
}

void song_row_delete(int row)
{
    int i;
    if (S.list.n <= 1 || row < 0 || row >= S.list.n) return;
    for (i = row; i < S.list.n - 1; i++) *song_row(i) = *song_row(i + 1);
    pl_memset(song_row(--S.list.n), 0, sizeof (*song_row(0)));
    if (!Q.song_play) { if (row < Q.song_pos) Q.song_pos--; }        /* (song_pos: the next one's index) */
    else if (row < Q.song_pos - 1) Q.song_pos--;
    else if (row == Q.song_pos - 1) { Q.song_pos = row; Q.song_play = 0; }   /* the playing one: the one after it next */
}

/* ------------------------------------------------------------ the sequencer */

void seq_init(void)
{
    int i;
    pl_memset(&Q, 0, sizeof Q);
    Q.queued = -1;
    Q.focus_fx = -1;
    clips_reset(0);
    CL.cursor = CL.part = 0;
    mix_sent = 0;
    for (i = 0; i < NLANE; i++) Q.live_skip[i] = -1;
    for (i = 0; i < 16; i++) { Q.ring_t[i] = 0; Q.ring_slot[i] = -1; }
    Q.look = pl_f2u(eng_sr() * 0.06f);
    for (i = 0; i < NLANE; i++) {
        CH[i].mute = 0;
        CH[i].smute = 0;
        CH[i].pos = -1; CH[i].loop = 0; CH[i].shown = -1; CH[i].apos = 0;
        CH[i].last = step_default(lane_trk(i));
    }
    for (i = 0; i < STEPS; i++) Q.lane_pop[i] = 99;
    for (i = 0; i < NFX; i++) Q.fx_use[i] = S.fxamt[i];
}

/* how far ahead of its place the earliest step comes (a nudge to the left), in samples: the ticks are scheduled
 * that much sooner. Nothing nudged early: nothing changes */
static uint32_t early PL_POOL;
static void early_scan(void)
{
    int n, i, k, m = 0;
    for (n = 0; n < SLOTS; n++)
        for (i = 0; i < NLANE; i++)
            for (k = 0; k < MAXSTEPS; k++) {
                const step_t *st;
                if (k && !(k % STEPS) && !S.pat[n].t[i].pg[k / STEPS - 1]) { k += STEPS - 1; continue; }
                st = trk_step(&S.pat[n].t[i], k);
                if (st->on && -st->dly > m) m = -st->dly;
            }
    early = pl_f2u(seq_step_samples() * (float)m / 8.0f);
}

/* the bars a track takes to come round, as counted for a row's length: 1 unless it is past 16 steps */
/* the passes through the track until its longest sub-sequence has run; 1 without one */
static int trk_passes(const track_t *t)
{
    int s, m = 1;
    for (s = trk_len(t) - 1; s >= 0; s--) {
        const step_t *st = trk_step(t, s);
        if (st->on && st->met > m) m = st->met;
    }
    return m;
}
/* a clip's length in bars, to the next whole one: its track, as many passes as that takes */
static int trk_span(const track_t *t, int passes) { return (passes * trk_len(t) * trk_div(t) / trk_mul(t) + STEPS - 1) / STEPS; }
static int trk_bars(const track_t *t)
{
    const int n = trk_passes(t);
    return trk_len(t) > STEPS || n > 1 ? trk_span(t, n) : 1;   /* (a short one, slow or not, takes a bar of a row) */
}
int row_bars(const songrow_t *r)
{
    int l, bars = 1;
    for (l = 0; l < NLANE; l++) bars = pl_maxi(bars, trk_bars(&S.pat[row_clip(r, l)].t[l]));
    return bars;
}
int clips_bars(void)
{
    int l, bars = 1;
    for (l = 0; l < NLANE; l++) bars = pl_maxi(bars, trk_bars(&TRK(l)));
    return bars;
}

/* ---- the clips playing */
clips_t CL PL_POOL;

uint32_t clips_key(void)
{
    uint32_t k = 0;
    int l;
    for (l = 0; l < NLANE; l++) k |= (uint32_t)CL.row[l] << (4 * l);
    return k | (uint32_t)Q.cur_slot << 28;
}
void clips_reset(int row)
{
    int l;
    for (l = 0; l < NLANE; l++) { CL.row[l] = (uint8_t)row; CL.next[l] = -1; CL.start[l] = 0; }
    CL.stop = 0;
}
__attribute__((noinline)) track_t *lane_track(int l) { return &S.pat[CL.row[l]].t[l]; }
__attribute__((noinline)) sound_t *kit_at(int ch, int snd) { return &S.kit[KIT_ROW(ch, snd)][ch][snd]; }
__attribute__((noinline)) pmix_t *lane_mx(int l) { return &S.mx[CL.row[l]]; }
__attribute__((noinline)) shape_t *part_shape(int ch, int snd) { return &S.shape[KIT_ROW(ch, snd)][ch][snd]; }
__attribute__((noinline)) songrow_t *song_row(int i) { return &S.list.row[i]; }
int lane_muted(int l) { return CH[lane_trk(l)].mute || (l >= TRK_PERC && snd_muted(TRK_PERC, l - TRK_PERC)); }
static void lane_mute(int l, int on)
{
    if (l < TRK_PERC) { CH[l].mute = (uint8_t)on; return; }
    if (!on && CH[TRK_PERC].mute) {          /* one drum out of a muted D: the other three stay quiet */
        CH[TRK_PERC].mute = 0;
        CH[TRK_PERC].smute = 0xF;
    }
    CH[TRK_PERC].smute = (uint8_t)((CH[TRK_PERC].smute & ~(1 << (l - TRK_PERC))) | on << (l - TRK_PERC));
}
static void lane_rewind(int l, uint32_t at) { CH[l].pos = -1; CH[l].loop = 0; CL.start[l] = at; }
void clip_set(int l, int row)
{
    CL.next[l] = -1;
    CL.stop &= (uint8_t)~(1 << l);
    if (row == CL.row[l]) return;
    seq_enter_slot(row, CL.row[l]);
    CL.row[l] = (uint8_t)row;
    /* a new clip starts on its step 1: tracks shorter than 16 (polymeter) run on within a clip, but must not
     * carry their offset into the next one */
    lane_rewind(l, Q.tick_count);
}
void clip_launch(int l, int row)
{
    CL.stop &= (uint8_t)~(1 << l);
    if (!Q.playing) { clip_set(l, row); lane_mute(l, 0); }
    else CL.next[l] = (int8_t)(row != CL.row[l] || lane_muted(l) ? row : -1);
}
/* a launched clip's own LFOs (its track's, or its drum's) count from now; the ones for all tracks run on */
static void lfo_restart(int l, uint32_t at) { *(l < TRK_PERC ? &lfo_zt[l] : &lfo_zl[l]) = at; }
static void lane_go(int l)                   /* a launched clip comes in (one that was stopped: from its step 1) */
{
    const int was = lane_muted(l);
    clip_set(l, CL.next[l]);
    lane_mute(l, 0);
    if (was) lane_rewind(l, Q.tick_count);
    lfo_restart(l, Q.tick_count);
}
/* a lane's place `since` sixteenths after it started on its step 1 */
static void lane_seek(int l, const track_t *t, uint32_t since)
{
    const uint32_t len = t->len ? t->len : STEPS, div = (uint32_t)trk_div(t);
    const uint32_t n = (since + div - 1u) / div * (uint32_t)trk_mul(t);        /* the steps it has taken */
    CH[l].pos = n ? (int)((n - 1u) % len) : -1;
    CH[l].loop = n ? (int)((n - 1u) / len) : 0;
}
/* a part brought back by hand. A little late (the first LATE steps of the pattern's loop sounding, the top bar's
 * first segment: not any bar of a long pattern): at once, where it would be had it been back on the loop's start.
 * Otherwise as any launch. */
#define LATE 4u
void clip_unmute(int l, int row)
{
    const uint32_t total = (uint32_t)clips_bars() * STEPS;
    const uint32_t r = (Q.tick_count - Q.pat_tick) % total;   /* (the step to come: r of this loop have sounded) */
    if (!Q.playing || !lane_muted(l) || !r || r > LATE) { clip_launch(l, row); return; }
    CL.next[l] = (int8_t)row;
    lane_go(l);
    CL.start[l] = Q.tick_count - r;
    lfo_restart(l, CL.start[l]);
    lane_seek(l, &TRK(l), r);
    mix_send();
}
void clip_mute(int l)
{
    CL.stop &= (uint8_t)~(1 << l);
    if (!lane_muted(l)) { CL.next[l] = -1; lane_mute(l, 1); }
    else if (CL.next[l] >= 0) CL.next[l] = -1;          /* (waiting to come back: not after all) */
    else clip_unmute(l, CL.row[l]);
}
void clip_stop(int l)
{
    CL.next[l] = -1;
    if (Q.playing) CL.stop |= (uint8_t)(1 << l); else lane_mute(l, 1);
}
int clips_pending(void)
{
    int l, n = 0;
    for (l = 0; l < NLANE; l++) n += CL.next[l] >= 0;
    return n;
}
static void base_to(int row)
{
    seq_enter_slot(row, Q.cur_slot);
    Q.cur_slot = row;
    Q.queued = -1;
}
void row_launch(int row)
{
    int l;
    for (l = 0; l < NLANE; l++) clip_launch(l, row);
    if (clips_pending()) Q.queued = row;
    else base_to(row);
}
/* is the coming tick a bar line where the lane's clip has played out (its whole length, to the bar)? */
static int lane_done(int l)
{
    const track_t *t = &TRK(l);
    /* (a part playing nothing: the next bar) */
    int bars;
    if (Q.tick_count % STEPS) return 0;
    bars = lane_muted(l) || !clip_has_notes(CL.row[l], l) ? 1 : trk_span(t, trk_passes(t));
    return (Q.tick_count - CL.start[l]) / STEPS % (uint32_t)pl_maxi(bars, 1) == 0;
}
/* a row launched: every part changes together, where the longest of the clips playing has played out (as the
 * patterns did) */
static int row_done(void)
{
    int l, m = 0;
    for (l = 1; l < NLANE; l++)
        if (!lane_muted(l) && (lane_muted(m) || trk_bars(&TRK(l)) > trk_bars(&TRK(m)))) m = l;
    return lane_done(m);
}
/* does a launched clip come in at this tick? SET.quant: at once, on the beat, the half bar, bar, two bars, four bars
 * (counted from the start of play), or (6) where the clip has played out, on a bar line */
static int lane_ok(int l)
{
    static const uint8_t ql[6] = {1, 4, 8, 16, 32, 64};
    return SET.quant < 6 ? Q.tick_count % ql[SET.quant] == 0 : lane_done(l);
}
static int row_ok(void)
{
    static const uint8_t ql[6] = {1, 4, 8, 16, 32, 64};
    return SET.quant < 6 ? Q.tick_count % ql[SET.quant] == 0 : row_done();
}
static void row_change(void)
{
    int l;
    for (l = 0; l < NLANE; l++) {
        if (CL.next[l] >= 0) lane_go(l);
        else { lane_rewind(l, Q.tick_count); lfo_restart(l, Q.tick_count); }   /* (all start over together) */
    }
    base_to(Q.queued);
    Q.pat_tick = Q.tick_count;
    Q.slot_pop = 0;
}
/* the song's row in play: its seven clips */
static void row_clips(int r)
{
    int l;
    for (l = 0; l < NLANE; l++) clip_set(l, row_clip(song_row(r), l));
    base_to(CL.row[TRK_PERC]);
}

static void start_here(void)
{
    int i;
    for (i = 0; i < NLANE; i++) { lane_rewind(i, 0); CH[i].shown = -1; }
    Q.tick_count = 0;
    Q.pat_tick = 0;
    Q.song_pos = Q.run_from;
    Q.song_play = 0;
    Q.hold_mode = 0;
    pl_memset(TH, 0, sizeof TH);
    lfo_unmutes(1);
    early_scan();
    Q.next_sample = eng_now() + Q.look + early;
    Q.frac = 0.0f;
    Q.playing = 1;
    Q.brk = BRK_NONE;
}

/* Playing as if it had come from the top to step `at` (a sixteenth): the song's row and time through (round again
 * past its end), each track's own step (tracks shorter or slower than the bar run on while the pattern stays), and
 * the LFOs, which count from the start. The punch-ins and EVOLVE's takes are not replayed. */
static void locate(uint32_t at)
{
    int i, l, row = -1;
    uint32_t since[NLANE], total = 0, bar = 0;
    for (l = 0; l < NLANE; l++) since[l] = at;
    start_here();
    if (S.song_on && S.list.n) {
        uint32_t b;
        for (i = 0; i < S.list.n; i++) total += (uint32_t)song_row(i)->rep * (uint32_t)row_bars(song_row(i));
        bar = total ? at / STEPS % total : 0;
        for (row = 0; row < S.list.n - 1; row++) {
            const uint32_t n = (uint32_t)song_row(row)->rep * (uint32_t)row_bars(song_row(row));
            if (bar < n) break;
            bar -= n;
        }
        b = (uint32_t)row_bars(song_row(row));
        for (l = 0; l < NLANE; l++) {                     /* a part starts over where its clip changes */
            const int clip = row_clip(song_row(row), l);
            uint32_t same = 0u;                           /* the rows before with its clip, bars */
            for (i = row - 1; i >= 0 && row_clip(song_row(i), l) == clip; i--) same += (uint32_t)song_row(i)->rep * (uint32_t)row_bars(song_row(i));
            if (i < 0 && at / STEPS >= total) {           /* come round: the last rows may hold the same clip */
                for (i = S.list.n - 1; i > row && row_clip(song_row(i), l) == clip; i--) same += (uint32_t)song_row(i)->rep * (uint32_t)row_bars(song_row(i));
                if (i == row) same = at / STEPS - bar;    /* (one clip all through: never started over) */
            }
            since[l] = (same + bar) * STEPS + at % STEPS;
        }
        if (at % STEPS == 0 && bar == 0) {                /* a row's first line: the step there moves on to it */
            Q.song_pos = row;
            row_clips(row ? row - 1 : S.list.n - 1);
        } else {
            const uint32_t was = at % STEPS == 0 ? bar - 1u : bar;   /* the bar last played */
            Q.song_pos = row + 1;
            Q.song_play = (int)(was / b + 1u);
            Q.pat_tick = at - at % STEPS - (bar - was + was % b) * STEPS;
            row_clips(row);
        }
        for (l = 0; l < NLANE; l++) CL.start[l] = at - since[l];
    }
    if (row >= 0) song_mutes(row);
    mix_send();
    Q.tick_count = at;
    lfo_unmutes(1);
    for (i = 0; i < NLANE; i++) {
        const track_t *tr = row >= 0 ? &S.pat[row_clip(song_row(row), i)].t[i] : &TRK(i);
        lane_seek(i, tr, since[i]);
    }
}

void seq_resume(void)
{
    early_scan();
    Q.next_sample = eng_now() + Q.look + early;
    Q.frac = 0.0f;
    Q.brk = BRK_NONE;
}

/* start (PLAY, or a song loaded while it plays). Following an outside clock that runs: not from step 1 at once,
 * which would lose the leader's count (the steps were placed by it, and slid away for seconds: 1.4.3), but on the
 * leader's next bar line, every track on its step 1 there (silent until then, at most a bar) */
void seq_start(void)
{
    start_here();
    if (seq_following() && X.live && X.k >= 2u && X.t > 0.0f &&
        (int32_t)(eng_now() - X.last) < (int32_t)eng_sr()) {
        float rel = (float)(int32_t)(Q.next_sample - X.base);            /* the earliest a step can come */
        float n = (float)X.n + (rel - X.p) / X.t;                         /* the leader's tick there */
        uint32_t tc = n <= 1.0f ? 0u : (uint32_t)((n - 1.0f) / 6.0f) + 1u;   /* the step after it */
        tc = (tc + STEPS - 1u) / STEPS * STEPS;                            /* the next bar line */
        Q.tick_count = tc;
        Q.pat_tick = tc;
        Q.next_sample = X.base + pl_f2u(X.p + ((float)(tc * 6u + 1u) - (float)X.n) * X.t);
    }
}

void seq_stop(void)
{
    int l;
    if (Q.playing) eng_midi_clock_stop();
    Q.playing = 0;
    Q.brk = BRK_NONE;
    for (l = 0; l < NLANE; l++) {                      /* (what waited comes in, or stops, now) */
        if (CL.next[l] >= 0) lane_go(l);
        if ((CL.stop >> l) & 1) lane_mute(l, 1);
    }
    CL.stop = 0;
    if (Q.queued >= 0) base_to(Q.queued);
}
void seq_toggle(void) { if (Q.playing) seq_stop(); else seq_start(); }

static void tick(uint32_t t)
{
    pattern_t *pat;
    int bpos, live, mode, anchor = 0, rep_len, ratchet, skip = 0, i, k;
    uint32_t sw;
    uint16_t bits = 0;
    float dur;

    if (Q.tick_count % STEPS == 0) {               /* bar line: clips change here */
        const uint32_t before = clips_key();
        const int in_row = Q.song_play > 0 && Q.song_pos > 0 && Q.song_pos <= S.list.n;
        if (S.song_on) {
            if (in_row && (Q.tick_count - Q.pat_tick) / STEPS < (uint32_t)clips_bars()) {
                /* its long tracks are still going round */
            } else if (in_row && Q.song_play < song_row(Q.song_pos - 1)->rep) {
                Q.song_play++;                     /* this row plays again */
                Q.pat_tick = Q.tick_count;
            } else {
                Q.pat_tick = Q.tick_count;
                Q.song_pos = Q.song_pos % S.list.n + 1;
                Q.song_play = 1;
                song_mutes(Q.song_pos - 1);        /* a row starts with its own mutes */
            }
            row_clips(Q.song_pos - 1);
        } else {
            for (i = 0; i < NLANE; i++)                   /* a part stopped: at its own clip's end */
                if ((CL.stop >> i) & 1 && lane_done(i)) { lane_mute(i, 1); CL.stop &= (uint8_t)~(1 << i); }
        }
        if (clips_key() != before) {
            Q.slot_pop = 0;
            mix_send();                    /* their mixes, from the first step */
        }
    }
    if (!S.song_on) {                              /* launched clips come in (on the bar line, or on SET.quant's grid) */
        const uint32_t before = clips_key();
        if (Q.queued >= 0) {
            if (row_ok()) row_change();
        } else {
            for (i = 0; i < NLANE; i++)               /* a part launched on its own: likewise */
                if (CL.next[i] >= 0 && lane_ok(i)) lane_go(i);
        }
        if (clips_key() != before) {
            Q.slot_pop = 0;
            mix_send();
        }
    }

    if (Q.tick_count % STEPS == 0) ev_bar(Q.tick_count / STEPS);   /* evolve: a new variation, a fill */
    lfo_unmutes(0);

    /* punch-in automation: record the held fx, erase, or play the lane back */
    pat = &S.pat[Q.cur_slot];
    bpos = (int)(Q.tick_count % STEPS);
    Q.bar_shown = bpos;
    live = Q.live_bits != 0;
    if (Q.rec_arm) {
        if (Q.erasing) {
            if (pat->fx[bpos].mask) Q.lane_pop[bpos] = 0;
            pat->fx[bpos].mask = 0;
        } else if (live) {
            fxstep_t *e = &pat->fx[bpos];
            e->mask = 0;
            for (k = 0; k < NFX; k++)
                if (Q.fx_live[k]) {
                    e->mask |= (uint16_t)(1u << k);
                    e->amt[k] = (uint8_t)(S.fxamt[k] * 255.0f + 0.5f);
                }
            Q.lane_pop[bpos] = 0;
        }
    }
    for (k = 0; k < NFX; k++) {
        int on;
        float a;
        if (live) { on = Q.fx_live[k]; a = S.fxamt[k]; }
        else {
            on = (pat->fx[bpos].mask >> k) & 1u;
            a = on ? pat->fx[bpos].amt[k] / 255.0f : S.fxamt[k];
        }
        if (!Q.fx_live[k] && lfo_step_fx(k, (float)Q.tick_count, &a)) on = 1;   /* an LFO switches it */
        Q.fx_on[k] = (uint8_t)on;
        Q.fx_use[k] = a;
        if (on) bits |= (uint16_t)(1u << k);
    }
    fxq_push(t, bits);

    /* 1 = roll, 2 = repeat, 3 = half; the real position keeps running underneath */
    mode = Q.fx_on[FX_ROLL] ? 1 : Q.fx_on[FX_REP] ? 2 : Q.fx_on[FX_HALF] ? 3 : 0;
    if (mode != Q.hold_mode) {
        Q.hold_mode = mode;
        Q.hold_start = (int)Q.tick_count;
        anchor = 1;
    }
    rep_len = (int)fx_value(FX_REP);
    ratchet = mode == 1 ? (int)fx_value(FX_ROLL) : 1;
    if (mode == 0 && Q.fx_on[FX_SKIP] && pl_rng_range(&RNG, 1, 100) <= (int)fx_value(FX_SKIP))
        skip = SKIPS[pl_rng_range(&RNG, 0, 4)];    /* like a record that jumps */

    /* a punch-in ROLL or REPEAT holds on to what sounds where it starts (2.1.1): the tracks with a note there.
     * Where none has one, the last moment something sounded, the same moment for all tracks; before, each
     * track went back to its own last note, so the kick (mostly the latest) rolled under everything. */
    if (anchor && (mode == 1 || mode == 2)) {
        int gd[NLANE], dmin = 0x7FFF;
        for (i = 0; i < NLANE; i++) {
            const track_t *tr = &TRK(i);
            int len = tr->len ? tr->len : STEPS, div = trk_div(tr), mul = trk_mul(tr), j, w;
            int p0 = CH[i].pos;
            if (Q.tick_count % (uint32_t)div == 0) p0 = p0 + 1 >= len ? 0 : p0 + 1;
            if (p0 < 0) p0 = 0;
            w = mode == 2 ? (rep_len > 0 ? rep_len : 1) : 1;
            gd[i] = 0x7FFF; G_ap[i] = (int8_t)p0;
            for (j = 0; j < w && j < len; j++) if (trk_step(tr, (p0 + j) % len)->on) { gd[i] = 0; break; }
            if (gd[i]) for (j = 1; j < len; j++)
                if (trk_step(tr, (p0 - j + len) % len)->on) { gd[i] = j * div * 2 / mul; G_ap[i] = (int8_t)((p0 - j + len) % len); break; }
            if (gd[i] < dmin) dmin = gd[i];
        }
        for (i = 0; i < NLANE; i++) G_quiet[i] = (int8_t)(gd[i] != dmin);
    }

    dur = seq_step_samples();
    sw = seq_swing_of(Q.tick_count);
    Q.ring_head = (Q.ring_head + 1) & 15;
    Q.ring_t[Q.ring_head] = t + sw;
    Q.ring_slot[Q.ring_head] = (int8_t)Q.cur_slot;
    CL.ring[Q.ring_head] = clips_key();
    for (i = 0; i < NLANE; i++) {
        const int trk = lane_trk(i);
        chan_t *ch = &CH[i];
        track_t *tr = &TRK(i);
        /* fine units: a track at 1/32 (mul 2) steps twice a tick, its second step half a sixteenth later;
         * e counts its steps since a punch-in started, so the punch-ins keep their meaning in steps */
        int div = trk_div(tr), mul = trk_mul(tr), len = tr->len ? tr->len : STEPS, sub;
        int on_grid = Q.tick_count % (uint32_t)div == 0;
        int tmode = mode, tskip = skip, trep = rep_len, trat = ratchet, tanchor, tsince;
        float sdur = dur / (float)mul;               /* one step of this track (at div 1) */
        int ln = trk + 1;                            /* a drum's own LFO, if it works the steps, before D's */
        {   /* of LFO 1 and 2, the first that works the steps */
            int c[2 * NLFOSET], q;
            for (q = 0; q < NLFOSET; q++) {
                c[2 * q] = lfo_drum(i) < 0 ? -1 : lfo_drum(i) + q * NLFO;
                c[2 * q + 1] = trk + 1 + q * NLFO;
            }
            for (q = 0; q < 2 * NLFOSET; q++) {
                const int tg = c[q] >= 0 && lfo_on(&S.lfo[CL.row[i]][c[q]]) ? S.lfo[CL.row[i]][c[q]].tgt - LT_FX : -1;
                if (tg == FX_ROLL || tg == FX_REP || tg == FX_SKIP) { ln = c[q]; break; }
            }
        }
        const lfo_t *own = &S.lfo[CL.row[i]][ln];
        if (mode == 0 && !skip && lfo_on(own)) {     /* the track's own LFO: a roll, repeat or skip on its steps */
            int tg = own->tgt - LT_FX;
            float a;
            if ((tg == FX_ROLL || tg == FX_REP || tg == FX_SKIP) && lfo_fx(own, ln, tg, lfo_pos(ln, (float)Q.tick_count), &a)) {
                if (tg == FX_ROLL) { tmode = 1; trat = (int)fx_value_of(FX_ROLL, a); }
                else if (tg == FX_REP) { tmode = 2; trep = (int)fx_value_of(FX_REP, a); }
                else if (pl_rng_range(&RNG, 1, 100) <= (int)fx_value_of(FX_SKIP, a)) tskip = SKIPS[pl_rng_range(&RNG, 0, 4)];
            }
        }
        tanchor = tmode != TH[i].mode || (anchor && tmode == mode);
        if (tanchor) { TH[i].mode = (int8_t)tmode; TH[i].start = (int)Q.tick_count; TH[i].quiet = 0; }
        tsince = (int)Q.tick_count - TH[i].start;
        for (sub = 0; sub < mul; sub++) {
            int play, fire = on_grid, e = tsince * mul + sub;
            if (on_grid) {
                ch->pos++;
                if (ch->pos >= len) { ch->pos = 0; ch->loop++; }
            }
            if (sub == 0) Q.ring_pos[Q.ring_head][i] = (int8_t)(on_grid ? ch->pos : -1);
            if (sub == 0 && Q.live_skip[i] == (int)Q.tick_count) {   /* played live a moment ago: not twice */
                Q.live_skip[i] = -1;
                fire = 0;
            }
            if (sub == 0 && tanchor) {               /* where a roll or a repeat holds on: here, unless that is
                                                      * silent for this track: then its last note before (1.5) */
                int p0 = ch->pos > 0 ? ch->pos : 0, w = tmode == 2 ? (trep > 0 ? trep : 1) : 1, j, hit = 0;
                for (j = 0; j < w && j < len; j++) if (trk_step(tr, (p0 + j) % len)->on) { hit = 1; break; }
                ch->apos = p0;
                if (anchor && tmode == mode && (tmode == 1 || tmode == 2)) {   /* the punch-in: all tracks alike */
                    ch->apos = G_ap[i];
                    TH[i].quiet = G_quiet[i];
                } else if (!hit && (tmode == 1 || tmode == 2))   /* a track's own LFO: its last note */
                    for (j = 1; j < len; j++) if (trk_step(tr, (p0 - j + len) % len)->on) { ch->apos = (p0 - j + len) % len; break; }
            }
            play = ch->pos < 0 ? 0 : ch->pos;
            if (tskip) {
                play = ((ch->pos + tskip) % len + len) % len;
            } else if (tmode == 1) {
                fire = e % div == 0;
                play = ch->apos % len;
            } else if (tmode == 2) {
                fire = e % div == 0;
                play = (ch->apos + (e / div) % (trep > 0 ? trep : 1)) % len;
            } else if (tmode == 3) {
                fire = e % (div * 2) == 0;
                play = (ch->apos + e / (div * 2)) % len;
            }
            ch->shown = play;
            if (fire && tmode == mode && (tmode == 1 || tmode == 2) && TH[i].quiet) fire = 0;
            if (fire && !Q.sync_silent) {
                const step_t *st = Q.ev_amt ? ev_step(i, tr, play, len) : trk_step(tr, play);
                int prob = st ? st->prob : 100, dly = st ? st->dly : 0;
                if (st && st->on && (lfo_of_lane(i) || mtx_lane_any(i))) lfo_hit(i, st, (float)Q.tick_count + (float)sub / (float)mul, &prob, &dly);
                if (st && st->on && !lane_silent(i) && sub_plays(st, ch->loop) &&
                    (prob >= 100 || pl_rng_range(&RNG, 1, 100) <= prob)) {
                    uint32_t when = t + sw + pl_f2u((float)sub * sdur + (float)(dly > 0 ? dly : 0) * sdur / 8.0f)
                                    - pl_f2u((float)(dly < 0 ? -dly : 0) * sdur / 8.0f);
                    int r = trat > 1 ? trat : (st->rat > 1 ? st->rat : 1);   /* the live roll beats the step's own */
                    seq_lock_step(play);
                    if (r > 1) {                       /* ratchet: r hits inside one step, fading a little */
                        float span = sdur * div / r, fall = trat > 1 ? 0.07f : 0.04f;
                        for (k = 0; k < r; k++)
                            seq_trigger(i, st, when + pl_f2u((float)k * span), 1.0f - (float)k * fall);
                    } else {
                        seq_trigger(i, st, when, 1.0f);
                    }
                    seq_lock_step(-1);
                    Q.hit_at[i][play % STEPS] = when;
                }
                hm_on = 0;
            }
        }
    }
    if (Q.tick_count % 4 == 0) Q.beat_at = t;
    if (SET.sync == 1 && Q.tick_count % 2 == 0) eng_sync_pulse(t);
    if (!seq_following()) {             /* MIDI clock out: 6 ticks a step (start before the first) */
        float span = seq_step_samples() / 6.0f;
        if (Q.tick_count == 0) eng_midi_clock(t, 0xFA);
        for (k = 0; k < 6; k++) eng_midi_clock(t + pl_f2u((float)k * span), 0xF8);
    }
    Q.tick_count++;
}

#ifdef PL_SIM
#include <string.h>
/* the simulator's check of locate(): for every step k up to `max`, what playing there from the top leaves against what
 * jumping there does (compared one step on, where both have crossed any bar line) */
int seq_locate_check(int max, int *first)
{
    static struct { uint32_t tc, z0, z1; int sp, sn, slot, pos[NLANE], loop[NLANE], rows[NLANE]; } w[2];
    const int slot0 = Q.cur_slot;
    int k, i, j, bad = 0;
    for (k = 1; k <= max; k++) {
        for (j = 0; j < 2; j++) {
            Q.cur_slot = slot0;
            clips_reset(slot0);
            if (j == 0) { start_here(); for (i = 0; i <= k; i++) tick(eng_now()); }
            else { locate((uint32_t)k); tick(eng_now()); }
            w[j].tc = Q.tick_count; w[j].sp = Q.song_pos; w[j].sn = Q.song_play; w[j].slot = Q.cur_slot;
            for (i = 0; i < NLANE; i++) { w[j].pos[i] = CH[i].pos; w[j].loop[i] = CH[i].loop; w[j].rows[i] = CL.row[i]; }
            w[j].z0 = seq_lfo_zero(0); w[j].z1 = seq_lfo_zero(1);
        }
        if (memcmp(&w[0], &w[1], sizeof w[0])) { if (!bad++) *first = k; }
    }
    Q.cur_slot = slot0;
    clips_reset(slot0);
    seq_stop();
    return bad;
}
#endif

/* live recording (1.1, as PlayLoop's d-pad drums): the hit is heard at once and lands on the nearest step
 * of its track, the one that sounded a moment ago or the next one; an empty step gets the track's last
 * note, a step already set just plays (the sequencer has it) */
int seq_live_pad(int ch)
{
    uint32_t now = eng_now();
    int32_t best_d = 0x7FFFFFFF;
    int best = -1, k, slot, pos, future = 0;
    const int lane = lane_of(ch, CH[ch].last.snd);
    track_t *tr = &TRK(lane);
    int div = trk_div(tr), mul = trk_mul(tr), len = tr->len ? tr->len : STEPS;
    step_t *st;
    live_note.lane = -1;
    for (k = 0; k < 16; k++) {
        int32_t d;
        if (Q.ring_slot[k] < 0 || Q.ring_pos[k][lane] < 0) continue;
        d = (int32_t)(Q.ring_t[k] - now);
        if (d < 0) d = -d;
        if (d < best_d) { best_d = d; best = k; }
    }
    if (Q.tick_count % (uint32_t)div == 0 &&          /* (not where another clip takes over) */
        !(S.song_on ? !(Q.tick_count % STEPS) && (Q.tick_count - Q.pat_tick) / STEPS % (uint32_t)clips_bars() == 0
                    : CL.next[lane] >= 0 && (Q.queued >= 0 ? row_ok() : lane_ok(lane)))) {
        int32_t d = (int32_t)(Q.next_sample + seq_swing_of(Q.tick_count) - now);
        if (d < 0) d = -d;
        if (d < best_d) future = 1;               /* the next step, not scheduled yet */
    }
    if (future) { slot = CL.row[lane]; pos = (CH[lane].pos + 1) % len; }
    else if (best >= 0) {
        slot = (int)(CL.ring[best] >> (4 * lane)) & 15; pos = Q.ring_pos[best][lane];
        if (mul > 1 && (int32_t)(now - Q.ring_t[best]) > (int32_t)(seq_step_samples() / 4.0f))
            pos = (pos + 1) % len;                /* 1/32: the second step of that sixteenth */
    }
    else { seq_audition(ch, CH[ch].last.snd & 3); return 0; }
    if (trk_step(&S.pat[slot].t[lane], pos)->on) return 0;   /* a note is there already: the sequencer plays it */
    st = trk_step_w(&S.pat[slot].t[lane], pos);
    *st = CH[ch].last;
    st->on = 1; st->dly = 0; st->met = 1; st->mph = 0; st->prob = 100; st->rat = 1;
    if (hit_vol) st->vol = hit_vol;               /* how hard it was hit (Launchpad Pro) */
    if (hit_pit != SEQ_NO_PIT) {                /* the note the keyboard played; past a step's range an octave nearer */
        int p = hit_pit;
        while (p > PIT_HI) p -= 12;
        while (p < PIT_LO) p += 12;
        st->pit = (int8_t)p;
    }
    if (ch == TRK_PERC) st->snd = (int8_t)(lane - TRK_PERC);
    if (future) Q.live_skip[lane] = (int)Q.tick_count;
    seq_lock_step(pos);                          /* (the address doesn't say: pages can be shared) */
    if (hit_pit != SEQ_NO_PIT) { hit_hold = 1; live_note.lane = (int8_t)lane; live_note.slot = (int8_t)slot; live_note.pos = (int16_t)pos; live_note.t = now; }   /* (a key: held, and timed) */
    seq_trigger(lane, st, now, 1.0f);
    hit_hold = 0;
    seq_lock_step(-1);
    return 1;
}

uint32_t seq_stop_at PL_POOL;                        /* (the viewer's WAV of a song: stop at this 16th, 0 never) */

void seq_schedule(uint32_t extra)
{
    uint32_t now, horizon;
    if (!mix_sent || mix_key != clips_key()) mix_send();   /* other clips were picked or a song loaded */
    if (!Q.playing) return;
    now = eng_now();
    if ((int32_t)(Q.next_sample - (now - pl_f2u(eng_sr() * 10.0f))) < 0) {   /* after a very long stall (up to that the steps are caught up, on the beat: their stale notes are dropped) */
        Q.next_sample = now;
        Q.frac = 0.0f;
    }
    early_scan();
    horizon = now + Q.look + extra + early;
    while ((int32_t)(Q.next_sample - horizon) < 0) {
        float acc;
        uint32_t whole;
        float plain = seq_step_samples();
        if (seq_stop_at && Q.tick_count >= seq_stop_at) { Q.playing = 0; break; }
        if (Q.brk && Q.tick_count % STEPS == 0) {      /* (tick_count: the step to come) */
            if (Q.brk == BRK_ASKED) { Q.brk = BRK_HELD; Q.brk_at = Q.next_sample; }
            break;
        }
        tick(Q.next_sample);
        whole = ext_step_time(Q.next_sample, plain);   /* following: where the outside clock puts the next step */
        if (whole) { Q.next_sample += whole; Q.frac = 0.0f; continue; }
        acc = Q.frac + plain;
        whole = pl_f2u(acc);
        Q.frac = acc - (float)whole;
        Q.next_sample += whole;
    }
}

/* ------------------------------------------------------------ the fx queue */
/* recorded fx are scheduled ahead like notes; this queue releases them at their time */
static uint32_t fxq_t[32];
static uint16_t fxq_b[32];
static uint8_t fxq_ok[32];
static int fxq_head;
static uint32_t fxq_due_t;
static uint16_t fxq_due;
static int fxq_has;

static void fxq_push(uint32_t t, uint16_t bits)
{
    fxq_head = (fxq_head + 1) & 31;
    fxq_t[fxq_head] = t;
    fxq_b[fxq_head] = bits;
    fxq_ok[fxq_head] = 1;
}

static float lfo_amt[4] PL_POOL;                /* FILTER CRUSH FUZZ RING as an LFO sets them now, -1: not */
static float fx_now(int k, int j) { return lfo_amt[j] >= 0.0f ? fx_value_of(k, lfo_amt[j]) : fx_value(k); }

void seq_apply_fx(void)
{
    uint32_t now = eng_now();
    uint16_t bits;
    int n;
    for (n = 0; n < 32; n++) {
        uint32_t t = fxq_t[n];
        if (!fxq_ok[n]) continue;
        if ((int32_t)(t - now) <= 0 && (!fxq_has || (int32_t)(t - fxq_due_t) > 0)) {
            fxq_due_t = t; fxq_due = fxq_b[n]; fxq_has = 1;
        }
    }
    if (!Q.playing) { fxq_due = 0; fxq_has = 0; pl_memset(fxq_ok, 0, sizeof fxq_ok); }
    if (!Q.playing) Q.fx_use[FX_ECHO] = S.fxamt[FX_ECHO];   /* the DELAY page's TIME, heard and shown at once */
    bits = Q.live_bits ? Q.live_bits : fxq_due;
    {   /* the LFOs that sweep an effect on the mix: now, not by the step (a hand on it wins) */
        static const uint8_t SW[4] = {FX_FILTER, FX_CRUSH, FX_FUZZ, FX_RING};
        float pos = seq_pos_now(), a;
        int j, k;
        for (j = 0; j < 4; j++) {
            k = SW[j];
            lfo_amt[j] = -1.0f;
            if (pos < 0.0f || Q.fx_live[k]) continue;
            {
                int q;
                n = -1;
                for (q = 0; q < NLFOSET && n < 0; q++)   /* (LFO 1 first) */
                    if (lfo_on(&CUR_LFO[q * NLFO]) && CUR_LFO[q * NLFO].tgt == LT_FX + k) n = q * NLFO;
                if (n >= 0) {   /* (the mix: only the LFOs for all tracks) */
                    if (lfo_fx(&CUR_LFO[n], n, k, pos, &a)) { lfo_amt[j] = a; bits |= (uint16_t)(1u << k); }
                    else bits &= (uint16_t)~(1u << k);
                }
            }
        }
    }
    Q.shown_bits = bits;
    eng_set_fx(fx_engine_mask(bits));
    eng_set_filter(((bits >> FX_FILTER) & 1u) ? fx_now(FX_FILTER, 0) / 100.0f : 0.0f);
    eng_set_tempo((float)S.bpm);
    eng_set_fx_values(fx_now(FX_CRUSH, 1) / 100.0f, fx_value(FX_TAPE), (int)fx_value(FX_REV),
                      fx_now(FX_FUZZ, 2) / 100.0f, fx_value(FX_ECHO), fx_value(FX_SPEW) / 100.0f,
                      fx_now(FX_RING, 3), (int)fx_value(FX_SWEEP), Q.next_sample, seq_step_samples());
}
