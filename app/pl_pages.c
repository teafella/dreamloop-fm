/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: the steps past a track's first page. A track holds its first 16 steps itself; pages 2..8 are
 * named by number in track_t.pg. A page no one wrote is empty and takes no room. A number is either
 *   - a page of the pool (1..PL_PAGES): 16 steps, or
 *   - a masked page (PL_PAGES + 1..PG_IDS): a pool page and a bit for each of its steps that sounds here.
 * So pages that never disagree on a step are one pool page: a repeat, a page with a few hits left out, or two
 * pages whose notes fit together. A step switched off by a mask reads as empty.
 * Nothing counts references: a page is free when no track of the song and no undo entry names it, found by
 * looking. So tracks and patterns may be copied, swapped and cleared as plain bytes. Writing a page that
 * something else names too (undo's copy, a copied pattern, another mask) makes a whole page of its own first.
 * Pages are joined when a whole page is written (trk_page_put), and after other edits once nothing is held
 * (pages_tidy), never partway into an edit.
 * The song holds at most PAGE_LIVE pool pages; the pool is twice that, so undo's copy of the step in hand always
 * fits: older undo entries are given up for room, oldest first. */
#include "pl_ui.h"
#include "pl_port.h"

typedef struct { uint8_t base, spare; uint16_t mask; } var_t;

static step_t pool[PL_PAGES][STEPS] PL_POOL;
static step_t sink[STEPS] PL_POOL;               /* a write with no room goes here: a copy of the page, so it reads right */
static var_t var[NVAR] PL_POOL;
static const step_t EMPTY[STEPS];
static uint8_t loading;                          /* a song coming in: every page it holds, past PAGE_LIVE too (UNDO
                                                  * can take a song over it, and it was saved like that) */
void pages_loading(int on) { loading = (uint8_t)on; }
#ifdef PL_SIM
int pages_nopack;                                /* the simulator's reference: no page joined to another */
#endif
static uint8_t due;                              /* a page was written since the last tidy */

static int is_var(int id) { return id > PL_PAGES && id <= PG_IDS; }
static int id_of(const track_t *t, int pg)       /* the number a track names for page pg >= 1 (0: none) */
{
    const int id = pg > 0 && pg < NSTEPPG ? t->pg[pg - 1] : 0;
    return id <= PG_IDS ? id : 0;
}
int page_base(int id, unsigned *mask)            /* the pool page behind a number, and which of its steps */
{
    if (mask) *mask = is_var(id) ? var[id - PL_PAGES - 1].mask : 0xFFFFu;
    return is_var(id) ? var[id - PL_PAGES - 1].base : id <= PL_PAGES ? id : 0;
}
const step_t *page_data(int base) { return base > 0 && base <= PL_PAGES ? pool[base - 1] : EMPTY; }

const step_t *page_read(const track_t *t, int pg, step_t *buf)
{
    unsigned m;
    int id, b, s;
    if (pg <= 0) return t->s0;
    id = id_of(t, pg);
    b = page_base(id, &m);
    if (!b) return EMPTY;
    if (!is_var(id)) return pool[b - 1];
    for (s = 0; s < STEPS; s++) buf[s] = (m >> s) & 1u ? pool[b - 1][s] : EMPTY[0];
    return buf;
}

const step_t *trk_step(const track_t *t, int s)
{
    const int pg = s / STEPS, i = s % STEPS;
    unsigned m;
    int b;
    if (pg <= 0) return &t->s0[i];
    b = page_base(id_of(t, pg), &m);
    return b && ((m >> i) & 1u) ? &pool[b - 1][i] : &EMPTY[0];
}

/* the same steps: what a switched-off step still holds is never read, and isn't saved */
static int step_eq(const step_t *a, const step_t *b)
{
    return a->vol == b->vol && a->len == b->len && a->pit == b->pit && a->bnd == b->bnd && a->bln == b->bln &&
           a->snd == b->snd && a->dly == b->dly && a->pan == b->pan && a->met == b->met && a->mph == b->mph &&
           a->prob == b->prob && a->rat == b->rat;
}
static unsigned on_mask(const step_t *p)
{
    unsigned m = 0;
    int s;
    for (s = 0; s < STEPS; s++) if (p[s].on) m |= 1u << s;
    return m;
}
static int fits(const step_t *p, const step_t *q)   /* no step on in both that differs */
{
    int s;
    for (s = 0; s < STEPS; s++) if (p[s].on && q[s].on && !step_eq(&p[s], &q[s])) return 0;
    return 1;
}
static int within(const step_t *p, const step_t *q) /* every note of p is in q */
{
    return !(on_mask(p) & ~on_mask(q)) && fits(p, q);
}
static int page_eq(const step_t *p, const step_t *q) { return on_mask(p) == on_mask(q) && fits(p, q); }

static void count_song(uint8_t *cnt)
{
    int n, l;
    pl_memset(cnt, 0, PG_IDS);
    for (n = 0; n < SLOTS; n++)
        for (l = 0; l < NLANE; l++) page_count(&S.pat[n].t[l], cnt);
}
static void fold(uint8_t *cnt)                   /* a masked page's holders hold its pool page */
{
    int v;
    for (v = 0; v < NVAR; v++) {
        const int c = cnt[PL_PAGES + v], b = var[v].base;
        if (c && b) cnt[b - 1] = (uint8_t)pl_mini(cnt[b - 1] + c, 255);
    }
}
static void song_counts(uint8_t *cnt) { count_song(cnt); fold(cnt); }
static void all_counts(uint8_t *cnt) { count_song(cnt); undo_count_pages(cnt); fold(cnt); }

static int distinct(const uint8_t *cnt)          /* pool pages in use */
{
    int i, n = 0;
    for (i = 0; i < PL_PAGES; i++) n += cnt[i] != 0;
    return n;
}

int pages_live(void)
{
    uint8_t cnt[PG_IDS];
    song_counts(cnt);
    return distinct(cnt);
}

int page_new(const track_t *t, int pg)
{
    uint8_t cnt[PG_IDS];
    const int b = page_base(id_of(t, pg), 0);
    if (pg <= 0) return 0;
    song_counts(cnt);
    return !b || cnt[b - 1] > 1;
}

static int find_in(const step_t *p, const uint8_t *cnt)   /* a pool page that is p; failing that, holds it */
{
    int i;
    for (i = 0; i < PL_PAGES; i++) if (cnt[i] && page_eq(pool[i], p)) return i + 1;
    for (i = 0; i < PL_PAGES; i++) if (cnt[i] && within(p, pool[i])) return i + 1;
    return 0;
}

int page_find(const step_t *p)
{
    uint8_t cnt[PG_IDS];
    song_counts(cnt);
    return find_in(p, cnt);
}

/* the number for pool page `base` with just these steps on: itself, or a masked page (0: no room for one) */
int page_ref(int base, unsigned mask)
{
    uint8_t cnt[PG_IDS];
    int v;
    if (mask == on_mask(pool[base - 1])) return base;
    all_counts(cnt);
    for (v = 0; v < NVAR; v++) if (cnt[PL_PAGES + v] && var[v].base == base && var[v].mask == mask) return PL_PAGES + 1 + v;
    for (v = 0; v < NVAR; v++) if (!cnt[PL_PAGES + v]) {
        var[v].mask = (uint16_t)mask;
        var[v].base = (uint8_t)base;
        return PL_PAGES + 1 + v;
    }
    return 0;
}

/* pages past a track's end (shortened): their steps go, when the room is wanted */
static void reclaim_hidden(const track_t *keep)
{
    int n, l, k;
    for (n = 0; n < SLOTS; n++)
        for (l = 0; l < NLANE; l++) {
            track_t *t = &S.pat[n].t[l];
            if (t != keep) for (k = trk_npages(t); k < NSTEPPG; k++) t->pg[k - 1] = 0;
        }
}

int pages_room(int need)
{
    if (pages_live() + need > PAGE_LIVE) reclaim_hidden(0);
    return pages_live() + need <= PAGE_LIVE;
}

static step_t *no_room(const track_t *t, int pg)
{
    step_t buf[STEPS];
    pl_memcpy(sink, page_read(t, pg, buf), sizeof sink);
    return sink;
}

static int page_alloc(void)                      /* a pool page no one names (undo gives up for it); -1: none */
{
    uint8_t cnt[PG_IDS];
    int i;
    for (;;) {
        all_counts(cnt);
        for (i = 0; i < PL_PAGES && cnt[i]; i++) {}
        if (i < PL_PAGES) return i;
        if (!undo_evict()) return -1;
    }
}

int page_load(const step_t *p)                   /* for a load: name it at once (page_ref), or it is free */
{
    const int i = page_alloc();
    if (i < 0) return 0;
    pl_memcpy(pool[i], p, sizeof pool[i]);
    return i + 1;
}

step_t *trk_page_w(track_t *t, int pg)
{
    uint8_t cnt[PG_IDS];
    step_t buf[STEPS];
    unsigned m;
    int id, b, i, s;
    if (pg <= 0) return t->s0;
    if (pg >= NSTEPPG) { pl_memset(sink, 0, sizeof sink); return sink; }
    id = id_of(t, pg);
    b = page_base(id, 0);
    song_counts(cnt);
    /* a page of its own where there was none, or a shared one: one more for the song */
    if (!loading && (!b || cnt[b - 1] > 1) && distinct(cnt) >= PAGE_LIVE) {
        reclaim_hidden(t);
        song_counts(cnt);
        if ((!b || cnt[b - 1] > 1) && distinct(cnt) >= PAGE_LIVE) { toast("no room for more steps"); return no_room(t, pg); }
    }
    all_counts(cnt);
    b = page_base(id, &m);
    if (b && cnt[b - 1] <= 1) {                  /* no one else's: written where it is (the masked steps go) */
        if (is_var(id)) {
            for (s = 0; s < STEPS; s++) if (!((m >> s) & 1u)) pool[b - 1][s] = EMPTY[0];
            t->pg[pg - 1] = (uint8_t)b;
        }
        due = 1;
        return pool[b - 1];
    }
    i = page_alloc();
    if (i < 0) { toast("no room for more steps"); return no_room(t, pg); }
    pl_memcpy(pool[i], page_read(t, pg, buf), sizeof pool[i]);
    t->pg[pg - 1] = (uint8_t)(i + 1);
    due = 1;
    return pool[i];
}

int trk_page_put(track_t *t, int pg, const step_t *src)
{
    uint8_t cnt[PG_IDS];
    step_t *w;
    int b, r;
    if (pg <= 0) { pl_memcpy(t->s0, src, sizeof t->s0); return 1; }
    if (pg >= NSTEPPG) return 0;
    if (!on_mask(src)) { t->pg[pg - 1] = 0; return 1; }
    song_counts(cnt);
    b = find_in(src, cnt);
#ifdef PL_SIM
    if (pages_nopack) b = 0;
#endif
    r = b ? page_ref(b, on_mask(src)) : 0;
    if (r) { t->pg[pg - 1] = (uint8_t)r; return 1; }
    w = trk_page_w(t, pg);
    if (w == sink) return 0;
    pl_memcpy(w, src, sizeof pool[0]);
    return 1;
}

/* every track of the song that names pool page `from` (masked or not) now names `into`, which holds all its
 * notes (into 0: from has none) */
static int join(int from, int into)
{
    const int as = into ? page_ref(into, on_mask(pool[from - 1])) : 0;
    int n, l, k, v;
    if (into && !as) return 0;                   /* (no masked page free) */
    for (n = 0; n < SLOTS; n++)
        for (l = 0; l < NLANE; l++)
            for (k = 0; k < NSTEPPG - 1; k++) if (S.pat[n].t[l].pg[k] == from) S.pat[n].t[l].pg[k] = (uint8_t)as;
    if (into)                                    /* (masked pages of it: the same notes, on the new one) */
        for (v = 0; v < NVAR; v++) if (var[v].base == from) var[v].base = (uint8_t)into;
    return 1;
}

static int vars_free(void)
{
    uint8_t cnt[PG_IDS];
    int v, n = 0;
    all_counts(cnt);
    for (v = 0; v < NVAR; v++) n += !cnt[PL_PAGES + v];
    return n;
}

void pages_tidy(void)
{
    uint8_t cnt[PG_IDS], live[PL_PAGES];
    step_t u[STEPS];
    int i, j, s, k, more = 1;                   /* more: there is room left to combine two pages */
    if (!due) return;
#ifdef PL_SIM
    if (pages_nopack) return;
#endif
    due = 0;
    song_counts(cnt);
    for (i = 0; i < PL_PAGES; i++) live[i] = cnt[i] != 0;
    for (i = 0; i < PL_PAGES; i++) {
        if (!live[i]) continue;
        if (!on_mask(pool[i])) { join(i + 1, 0); live[i] = 0; continue; }
        for (j = 0; j < i; j++) {
            if (!live[j] || !fits(pool[i], pool[j])) continue;
            if (within(pool[i], pool[j])) { if (join(i + 1, j + 1)) { live[i] = 0; break; } continue; }
            if (within(pool[j], pool[i])) { if (join(j + 1, i + 1)) live[j] = 0; continue; }
            /* neither holds the other: one page with both, if a page and two masks are free (undo keeps its) */
            if (!more) continue;
            all_counts(cnt);
            for (k = 0; k < PL_PAGES && cnt[k]; k++) {}
            if (k == PL_PAGES || vars_free() < 2) { more = 0; continue; }
            for (s = 0; s < STEPS; s++) u[s] = pool[i][s].on ? pool[i][s] : pool[j][s];
            pl_memcpy(pool[k], u, sizeof u);
            if (!join(i + 1, k + 1)) continue;
            live[k] = 1; live[i] = 0;
            if (join(j + 1, k + 1)) live[j] = 0;
            break;
        }
    }
}

void trk_wipe(track_t *t)
{
    int s;
    for (s = 0; s < STEPS; s++) t->s0[s].on = 0;
    pl_memset(t->pg, 0, sizeof t->pg);
}

void trk_trim(track_t *t)
{
    step_t buf[STEPS];
    int k;
    for (k = 1; k < NSTEPPG; k++) if (!on_mask(page_read(t, k, buf))) t->pg[k - 1] = 0;
}

int trk_same(const track_t *a, const track_t *b)
{
    step_t x[STEPS], y[STEPS];
    int k;
    if (a->len != b->len || a->div != b->div || pl_memcmp(a->s0, b->s0, sizeof a->s0)) return 0;
    for (k = 1; k < NSTEPPG; k++)
        if (a->pg[k - 1] != b->pg[k - 1] && !page_eq(page_read(a, k, x), page_read(b, k, y))) return 0;
    return 1;
}
