/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: undo / redo. As in PlayLoop: only the part that changes is kept (one track, one
 * pattern, one sound, the song, the fx lane, or a roll of the randomizer). 1.1: a pattern and a roll keep
 * the pattern's own kit with it; a sound is one of a pattern's kit (a = pattern * 4 + track). The target is copied
 * before an edit; once the edits pause it is kept if it really changed. Quick runs of edits on
 * the same target fold into one step.
 * The steps lie one after another in one buffer, each only as long as its kind: those behind (to undo), then
 * those ahead (to redo). There is room for three of the largest and up to 24 small ones; the oldest go when it
 * is full, or when the step pool wants their pages (pl_pages.c). The newest step is always kept. */
#include <stddef.h>
#include "pl_app.h"
#include "pl_port.h"
#include "pl_gfx.h"

#define UMAX 24                          /* steps held at most */
#define RUN_MS 400u                      /* edits this close on one target are one step */
#define SETTLE_MS 60u

typedef union {
    struct { track_t t; plock_t lk[NLOCK]; uint8_t lkhi[NLOCK / 4]; } trk;   /* (a track and its pattern's locks) */
    pattern_t pat;
    struct { sound_t v; shape_t p; } snd;
    songlist_t song;
    fxstep_t lane[STEPS];
    struct { pattern_t pat; sound_t kit[NTRK][4]; shape_t shape[NTRK][4]; uint8_t kown; pmix_t mx; lfo_t lfo[NLFOS]; } rnd;
} udata_t;

typedef struct {
    uint8_t kind, a, b, fresh;
    uint32_t t;
    uint16_t off, len;                   /* its copy, in arena */
} uent_t;

#define UBYTES (3 * ((sizeof(udata_t) + 3) & ~3u))
static uint8_t arena[UBYTES] PL_POOL;
static uent_t ent[UMAX] PL_POOL;
static int nent, cur;                    /* entries; ent[0 .. cur-1] to undo, the rest to redo */
static struct { uint8_t kind, a, b; uint32_t seen; udata_t d; } pend_e PL_POOL;
static int has_pend;

#define DATA(e) ((udata_t *)(void *)(arena + (e)->off))

static int dsize(int kind)
{
    switch (kind) {
    case U_TRACK: return (int)sizeof(((udata_t *)0)->trk);
    case U_SOUND: return (int)(sizeof(sound_t) + sizeof(shape_t) + 4);
    case U_SONG: return (int)sizeof(songlist_t);
    case U_LANE: return (int)sizeof(fxstep_t) * STEPS;
    default: return (int)sizeof(((udata_t *)0)->rnd);
    }
}

/* (copies, not struct assignment: the stored bytes are the live bytes, padding included, so changed() can
 * compare them in place) */
static void capture(int kind, int a, int b, udata_t *d)
{
    pl_memset(d, 0, sizeof *d);
    switch (kind) {
    case U_TRACK: pl_memcpy(&d->trk.t, &S.pat[a].t[b], sizeof d->trk.t);
                  pl_memcpy(d->trk.lk, S.pat[a].lk, sizeof d->trk.lk);
                  pl_memcpy(d->trk.lkhi, S.pat[a].lkhi, sizeof d->trk.lkhi); break;
    case U_SOUND: pl_memcpy(&d->snd.v, &S.kit[a >> 2][a & 3][b], sizeof d->snd.v);
                  pl_memcpy(&d->snd.p, &S.shape[a >> 2][a & 3][b], sizeof d->snd.p); break;
    case U_SONG: pl_memcpy(&d->song, &S.list, sizeof d->song); break;
    case U_LANE: pl_memcpy(d->lane, S.pat[a].fx, sizeof d->lane); break;
    default:                                   /* U_PATTERN, U_RANDOM: the pattern and its kit */
        pl_memcpy(&d->rnd.pat, &S.pat[a], sizeof d->rnd.pat);
        pl_memcpy(d->rnd.kit, S.kit[a], sizeof d->rnd.kit);
        pl_memcpy(d->rnd.shape, S.shape[a], sizeof d->rnd.shape);
        d->rnd.kown = S.kown[a];
        d->rnd.mx = S.mx[a];
        pl_memcpy(d->rnd.lfo, S.lfo[a], sizeof d->rnd.lfo);
    }
}

static int same_pattern(const pattern_t *p, const pattern_t *q)
{
    int l;
    for (l = 0; l < NLANE; l++) if (!trk_same(&p->t[l], &q->t[l])) return 0;
    return !pl_memcmp(p->fx, q->fx, sizeof *p - offsetof(pattern_t, fx));
}

static int changed(int kind, int a, int b, const udata_t *d)   /* in place (1.5: no second copy, RAM is short) */
{
    switch (kind) {
    case U_TRACK: return !trk_same(&S.pat[a].t[b], &d->trk.t) ||
                         pl_memcmp(S.pat[a].lk, d->trk.lk, sizeof d->trk.lk) != 0 ||
                         pl_memcmp(S.pat[a].lkhi, d->trk.lkhi, sizeof d->trk.lkhi) != 0;
    case U_SOUND: return pl_memcmp(&S.kit[a >> 2][a & 3][b], &d->snd.v, sizeof d->snd.v) != 0 ||
                         pl_memcmp(&S.shape[a >> 2][a & 3][b], &d->snd.p, sizeof d->snd.p) != 0;
    case U_SONG: return pl_memcmp(&S.list, &d->song, sizeof d->song) != 0;
    case U_LANE: return pl_memcmp(S.pat[a].fx, d->lane, sizeof d->lane) != 0;
    default:
        return !same_pattern(&S.pat[a], &d->rnd.pat) || pl_memcmp(S.kit[a], d->rnd.kit, sizeof d->rnd.kit) != 0 ||
               pl_memcmp(S.shape[a], d->rnd.shape, sizeof d->rnd.shape) != 0 || S.kown[a] != d->rnd.kown ||
               pl_memcmp(&S.mx[a], &d->rnd.mx, sizeof d->rnd.mx) != 0 ||
               pl_memcmp(S.lfo[a], d->rnd.lfo, sizeof d->rnd.lfo) != 0;
    }
}

static void label(const uent_t *e, char *buf, int cap)
{
    switch (e->kind) {
    case U_TRACK: g_fmt(buf, cap, "steps %s", lane_name(e->b)); break;
    case U_PATTERN: g_fmt(buf, cap, "pattern %d", e->a + 1); break;
    case U_SOUND: g_fmt(buf, cap, "sound %s", snd_name(e->a & 3, e->b)); break;
    case U_SONG: pl_strncpy(buf, "song", (size_t)cap); break;
    case U_LANE: pl_strncpy(buf, "fx lane", (size_t)cap); break;
    default: pl_strncpy(buf, "random", (size_t)cap);
    }
}

/* take entry i out: the ones after it close up, their copies too */
static void drop(int i)
{
    const int off = ent[i].off, len = ent[i].len;
    int end = ent[nent - 1].off + ent[nent - 1].len, k;
    for (k = off + len; k < end; k++) arena[k - len] = arena[k];
    for (k = i + 1; k < nent; k++) { ent[k - 1] = ent[k]; ent[k - 1].off = (uint16_t)(ent[k - 1].off - len); }
    nent--;
    if (i < cur) cur--;
}

int undo_evict(void)
{
    if (cur > 1) drop(0);                      /* the oldest to undo */
    else if (nent > cur) drop(nent - 1);       /* then the furthest to redo */
    else if (cur && has_pend) drop(0);         /* the newest too, when a newer one is being made */
    else return 0;
    return 1;
}

void undo_count_pages(uint8_t *cnt)
{
    int i, l;
    for (i = -1; i < nent; i++) {
        const udata_t *d;
        int kind;
        if (i < 0) { if (!has_pend) continue; d = &pend_e.d; kind = pend_e.kind; }
        else { d = DATA(&ent[i]); kind = ent[i].kind; }
        if (kind == U_TRACK) page_count(&d->trk.t, cnt);
        else if (kind == U_PATTERN || kind == U_RANDOM) for (l = 0; l < NLANE; l++) page_count(&d->rnd.pat.t[l], cnt);
    }
}

static uent_t *top(void) { return cur ? &ent[cur - 1] : 0; }

static void flush(void)                    /* keep the waiting copy if its target changed */
{
    if (has_pend && changed(pend_e.kind, pend_e.a, pend_e.b, &pend_e.d)) {
        const int len = (dsize(pend_e.kind) + 3) & ~3;
        uent_t *e;
        int off;
        while (nent > cur) nent--;             /* a new edit: nothing to redo any more */
        while (cur && (cur == UMAX || ent[cur - 1].off + ent[cur - 1].len + len > (int)UBYTES)) drop(0);
        off = cur ? ent[cur - 1].off + ent[cur - 1].len : 0;
        e = &ent[cur++];
        nent = cur;
        e->kind = pend_e.kind; e->a = pend_e.a; e->b = pend_e.b;
        e->t = now_ms;
        e->fresh = 1;
        e->off = (uint16_t)off; e->len = (uint16_t)len;
        pl_memcpy(arena + off, &pend_e.d, (size_t)len);
    }
    has_pend = 0;
}

void undo_touch(int kind, int a, int b)
{
    uent_t *e = top();
    if (kind == U_SOUND) a = Q.cur_slot * 4 + (a & 3);   /* a sound of the pattern in use */
    if (e && e->fresh && e->kind == kind && e->a == a && e->b == b && now_ms - e->t <= RUN_MS) {
        e->t = now_ms;                             /* still the same run of edits */
        has_pend = 0;
        return;
    }
    if (has_pend && pend_e.kind == kind && pend_e.a == a && pend_e.b == b) {
        pend_e.seen = now_ms;
        return;
    }
    if (has_pend) flush();
    pend_e.kind = (uint8_t)kind; pend_e.a = (uint8_t)a; pend_e.b = (uint8_t)b;
    pend_e.seen = now_ms;
    capture(kind, a, b, &pend_e.d);
    has_pend = 1;
}

/* the copy taken before the run of edits on this track that is still going (and the run kept going):
 * the humanize dice rolls each tap of a series from it, so the taps do not pile up. 0: none.
 * (The pointer holds only until a page is written.) */
const track_t *undo_track_base(int slot, int trk)
{
    uent_t *e = top();
    if (has_pend && pend_e.kind == U_TRACK && pend_e.a == slot && pend_e.b == trk) {
        pend_e.seen = now_ms;
        return &pend_e.d.trk.t;
    }
    if (e && e->kind == U_TRACK && e->a == slot && e->b == trk) {
        e->fresh = 1;                              /* the run goes on: the next edit folds into it */
        e->t = now_ms;
        return &DATA(e)->trk.t;
    }
    return 0;
}

/* the same for a whole pattern's copy (the humanize of all four drums) */
const pattern_t *undo_pattern_base(int slot)
{
    uent_t *e = top();
    if (has_pend && pend_e.kind == U_PATTERN && pend_e.a == slot) {
        pend_e.seen = now_ms;
        return &pend_e.d.rnd.pat;
    }
    if (e && e->kind == U_PATTERN && e->a == slot) {
        e->fresh = 1;
        e->t = now_ms;
        return &DATA(e)->rnd.pat;
    }
    return 0;
}

/* end the run of edits going on: the next undo_touch takes a copy of its own (a step of its own) */
void undo_break(void)
{
    if (has_pend) flush();
    if (cur) ent[cur - 1].fresh = 0;
}

void undo_tick(void)
{
    if (has_pend && now_ms - pend_e.seen > SETTLE_MS) flush();
    if (cur && ent[cur - 1].fresh && now_ms - ent[cur - 1].t > RUN_MS) ent[cur - 1].fresh = 0;
}

static void xchg(void *p, void *q, size_t n)
{
    uint8_t *a = (uint8_t *)p, *b = (uint8_t *)q, t;
    while (n--) { t = *a; *a++ = *b; *b++ = t; }
}

/* swap the target with its kept copy, in place (1.5: no third copy) */
static void exchange(int kind, int a, int b, udata_t *d)
{
    switch (kind) {
    case U_TRACK: xchg(&S.pat[a].t[b], &d->trk.t, sizeof d->trk.t);
                  xchg(S.pat[a].lk, d->trk.lk, sizeof d->trk.lk);
                  xchg(S.pat[a].lkhi, d->trk.lkhi, sizeof d->trk.lkhi); break;
    case U_SOUND: xchg(&S.kit[a >> 2][a & 3][b], &d->snd.v, sizeof d->snd.v);
                  xchg(&S.shape[a >> 2][a & 3][b], &d->snd.p, sizeof d->snd.p); break;
    case U_SONG: xchg(&S.list, &d->song, sizeof d->song); break;
    case U_LANE: xchg(S.pat[a].fx, d->lane, sizeof d->lane); break;
    default:
        xchg(&S.pat[a], &d->rnd.pat, sizeof d->rnd.pat);
        xchg(S.kit[a], d->rnd.kit, sizeof d->rnd.kit);
        xchg(S.shape[a], d->rnd.shape, sizeof d->rnd.shape);
        xchg(&S.kown[a], &d->rnd.kown, 1);
        xchg(&S.mx[a], &d->rnd.mx, sizeof d->rnd.mx);
        xchg(S.lfo[a], d->rnd.lfo, sizeof d->rnd.lfo);
        kit_send_slot(a);
        mix_send();
    }
}

/* the live state and a kept one change places: undo takes the last behind, redo the first ahead */
static int swap(int redo, char *lab, int cap)
{
    uent_t *e;
    flush();
    if (redo ? cur == nent : !cur) return 0;
    if (cur) ent[cur - 1].fresh = 0;               /* after a jump, new edits start a new step */
    e = &ent[redo ? cur : cur - 1];
    exchange(e->kind, e->a, e->b, DATA(e));
    e->fresh = 0;
    cur += redo ? 1 : -1;
    label(e, lab, cap);
    return 1;
}

int undo_undo(char *lab, int cap) { return swap(0, lab, cap); }
int undo_redo(char *lab, int cap) { return swap(1, lab, cap); }
void undo_reset(void) { nent = cur = has_pend = 0; }
