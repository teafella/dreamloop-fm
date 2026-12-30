/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: songs, user sounds and settings in flash.
 * The platform gives PL_NSEC 4 KiB sectors (on the FM-1: felucca-bsp's XDATA areas, a firmware's
 * own data, so Felucca's projects and presets stay untouched). Layout:
 *   0, 1   the index: which sectors hold which song (17 slots: 0 = the autosave, 1..16 the
 *          library), each with its length and CRC. A sector holds 16 index records, 256 bytes each,
 *          appended one after the other; the record with the newest sequence number in either sector
 *          wins (1.1 and older wrote one record at the start: read the same way)
 *   2, 3   settings and user sounds, A/B, the same way
 *   4..    the pool: a song takes 1..3 sectors
 * A save writes the song into free sectors (never the ones its old copy holds), then the index into
 * the next free record: a power cut at any point leaves the previous state in charge.
 * Background saving (store_bg_*): while the song plays, an erase would stop the audio (every interrupt off
 * for 8..20 ms) and a long write would hold up the sequencer, so every save then (autosave, library,
 * settings and user sounds) only programs sectors erased beforehand, 32 bytes per call, with
 * plat_flash_prog_rt (the FM-1 fits each write between two audio halves). store_prep_step erases those
 * sectors ahead, while everything is stopped and quiet. A save that finds no erased room waits for the stop. */
#include "pl_ui.h"
#include "pl_port.h"

#define SEC 4096u
#define PL_NSEC 24
#define POOL0 4
#define NSLOT 17
#define MAXSEC 3
#define BLOB_MAX (MAXSEC * SEC)

int plat_flash_read(int sector, uint32_t off, void *dst, uint32_t n);
int plat_flash_erase(int sector);
int plat_flash_prog(int sector, uint32_t off, const void *src, uint32_t n);

typedef struct { uint8_t nsec, sec[MAXSEC]; uint16_t len; uint8_t bpm, pats; uint32_t crc; } slotinfo_t;
typedef struct { uint32_t magic, seq; slotinfo_t slot[NSLOT]; uint32_t crc; } index_t;
typedef struct { uint32_t magic, seq, len, crc; } rec_t;

#define IDX_MAGIC 0x58494C50u            /* "PLIX" */
#define USR_MAGIC 0x52534C50u            /* "PLSR" */

int plat_flash_prog_rt(int sector, uint32_t off, const void *src, uint32_t n);   /* 0 ok, 1 not now, <0 error */

#define IREC 256u                        /* one index record: rec_t + index_t, in one flash page */
#define NIREC ((int)(SEC / IREC))

static index_t IDX;
static int idx_copy = -1;                /* the sector the current index lives in */
static int idx_next;                     /* the next unused record in it */
static uint32_t blank;                   /* bit per sector: known to be erased */
typedef char irec_fits[(sizeof(rec_t) + sizeof(index_t) <= IREC) ? 1 : -1];
static uint32_t usr_seq;
static int usr_copy = -1;
static uint32_t usr_crc PL_POOL, usr_len PL_POOL;   /* what the newest record holds: the same again is not written */
static uint8_t blob[BLOB_MAX] PL_POOL;

static uint32_t crc32(const void *p, uint32_t n)
{
    static const uint32_t T[16] = {
        0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
        0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu};
    const uint8_t *b = (const uint8_t *)p;
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *b++;
        c = (c >> 4) ^ T[c & 15u];
        c = (c >> 4) ^ T[c & 15u];
    }
    return ~c;
}

/* ------------------------------------------------------------ encoding */

typedef struct { uint8_t *p; int n, cap, bad; } wbuf_t;
static void w8(wbuf_t *w, int v) { if (w->n < w->cap) w->p[w->n++] = (uint8_t)v; else w->bad = 1; }
static void w16(wbuf_t *w, int v) { w8(w, v & 255); w8(w, (v >> 8) & 255); }
static void w32(wbuf_t *w, uint32_t v) { w16(w, (int)(v & 0xFFFFu)); w16(w, (int)(v >> 16)); }
static void wf(wbuf_t *w, float f) { union { float f; uint32_t u; } x; x.f = f; w32(w, x.u); }
static void wname(wbuf_t *w, const char *s)
{
    int n = (int)pl_strlen(s), i;
    if (n > NAME_N - 1) n = NAME_N - 1;
    w8(w, n);
    for (i = 0; i < n; i++) w8(w, s[i]);
}

typedef struct { const uint8_t *p; int n, at, bad; } rbuf_t;
static int r8(rbuf_t *r) { if (r->at < r->n) return r->p[r->at++]; r->bad = 1; return 0; }
static int r16(rbuf_t *r) { int a = r8(r); return a | r8(r) << 8; }
static uint32_t r32(rbuf_t *r) { uint32_t a = (uint32_t)r16(r); return a | (uint32_t)r16(r) << 16; }
static float rf(rbuf_t *r)
{
    union { float f; uint32_t u; } x;
    x.u = r32(r);
    if (!(x.f == x.f)) x.f = 0.0f;               /* NaN */
    return x.f;
}
static void rname(rbuf_t *r, char *s)
{
    int n = r8(r), i;
    if (n > NAME_N - 1) { r->bad = 1; n = NAME_N - 1; }
    for (i = 0; i < n; i++) s[i] = (char)r8(r);
    for (; i < NAME_N; i++) s[i] = 0;        /* (all of it: sounds are compared whole when a song is saved) */
}

static int rat_index(int r) { int k; for (k = 0; k < 5; k++) if (RATCHETS[k] == r) return k; return 0; }

/* the seven Loops settings of before (ALL, 1/2 2/2, 1/4 .. 4/4) as places in SUBS: they stay in their 3-bit field,
 * so a song using only those is as it was; the others go in the top 5 bits of the ratchet byte */
static const uint8_t OLD_COND[7] = {0, 1, 2, 9, 10, 11, 12};
static int old_cond(int c) { int k; for (k = 0; k < 7; k++) if (OLD_COND[k] == c) return k; return -1; }

static int step_pack(const step_t *s, uint8_t *o)   /* 38 bits in 5 bytes, 1.1: the ratchet in a 6th */
{
    uint32_t lo = 0, hi = 0;
    lo |= (uint32_t)(pl_clampi(s->vol, 1, 8) - 1);
    lo |= (uint32_t)(pl_clampi(s->len, 1, 12) - 1) << 3;
    lo |= (uint32_t)(pl_clampi(s->pit, PIT_LO, PIT_HI) + 24) << 7;   /* 2.2: up to +39 (older firmware reads +24) */
    lo |= (uint32_t)(pl_clampi(s->bnd, -8, 8) + 8) << 13;
    lo |= (uint32_t)(pl_clampi(s->bln, 1, 12) - 1) << 18;
    lo |= (uint32_t)(s->snd & 3) << 22;
    lo |= (uint32_t)pl_clampi(s->dly < 0 ? -s->dly : s->dly, 0, 7) << 24;
    lo |= (uint32_t)(s->dly < 0) << 31;           /* nudged early (older firmware plays it as late) */
    lo |= (uint32_t)(pl_clampi(s->pan, -4, 4) + 4) << 27;
    const int sub = cond_index(s), was = old_cond(sub);
    hi |= (uint32_t)(was < 0 ? 0 : was);
    hi |= (uint32_t)(pl_clampi(s->prob, 10, 100) / 10 - 1) << 3;
    o[0] = (uint8_t)lo; o[1] = (uint8_t)(lo >> 8); o[2] = (uint8_t)(lo >> 16); o[3] = (uint8_t)(lo >> 24);
    o[4] = (uint8_t)(hi | ((lo >> 31) << 7));
    o[5] = (uint8_t)(rat_index(s->rat) | (was < 0 ? sub << 3 : 0));
    return 6;
}
static void step_unpack(const uint8_t *o, step_t *s, int v2)
{
    uint32_t lo = o[0] | (uint32_t)o[1] << 8 | (uint32_t)o[2] << 16 | (uint32_t)(o[3] & 0x7F) << 24 | (uint32_t)(o[4] >> 7) << 31;
    uint32_t hi = o[4] & 0x7Fu;
    s->on = 1;
    s->vol = (int8_t)((lo & 7u) + 1);
    s->len = (int8_t)pl_clampi((int)((lo >> 3) & 15u) + 1, 1, 12);
    s->pit = (int8_t)pl_clampi((int)((lo >> 7) & 63u) - 24, PIT_LO, PIT_HI);
    s->bnd = (int8_t)pl_clampi((int)((lo >> 13) & 31u) - 8, -8, 8);
    s->bln = (int8_t)pl_clampi((int)((lo >> 18) & 15u) + 1, 1, 12);
    s->snd = (int8_t)((lo >> 22) & 3u);
    s->dly = (int8_t)((lo >> 24) & 7u);
    if (lo >> 31) s->dly = (int8_t)-s->dly;
    s->pan = (int8_t)pl_clampi((int)((lo >> 27) & 15u) - 4, -4, 4);
    cond_set(s, v2 && (o[5] >> 3) ? o[5] >> 3 : OLD_COND[(hi & 7u) < 7u ? hi & 7u : 0u]);
    s->prob = (int8_t)(pl_clampi((int)((hi >> 3) & 15u), 0, 9) * 10 + 10);
    s->rat = v2 ? RATCHETS[pl_clampi(o[5] & 7, 0, 4)] : 1;
}

static int pattern_used(const pattern_t *p)
{
    int i, s;
    for (i = 0; i < NLANE; i++) {
        if (p->t[i].len != STEPS || p->t[i].div != 1) return 1;
        for (s = 0; s < MAXSTEPS; s++) if (trk_step(&p->t[i], s)->on) return 1;
    }
    for (s = 0; s < STEPS; s++) if (p->fx[s].mask) return 1;
    return 0;
}

/* 1.1 (PLS2): one kit per pattern. The distinct sounds of the saved kits go into a table once (a factory
 * sound as its number), each distinct kit once (16 sound numbers and 16 shapes), and every pattern names
 * its kit. A pattern saved without one takes the kit in use when it comes up. */
#define MAXSND 255
/* The sounds of the kits being saved, each distinct one once, as its place in S.kit (store_song_encode); the
 * offsets of the saved sounds in the song being loaded (store_song_decode): the two never run together, so one table. */
static uint16_t snd_tab[MAXSND];
#define SND(t) (&S.kit[0][0][0] + snd_tab[t])
static int8_t kit_of[SLOTS];

static int factory_of(const sound_t *v)
{
    int n, k;
    for (n = 0; n < LAB_NF; n++) {
        const factory_t f = lab_f(n);
        if (f.fam == 'T') break;           /* a synth (2.2) goes in whole: older versions have no number for it */
        if (!pl_streq(f.name, v->name)) continue;
        {
            const sound_t c = lab_factory(n);
            for (k = 0; k < ENG_NPARAM; k++) if (c.p[k] != v->p[k]) break;
            if (k == ENG_NPARAM && !pl_memcmp(c.x, v->x, sizeof c.x)) return n;
        }
    }
    return -1;
}
static const uint8_t X_FROM[4] = {0, X_SAVED, X_F2END, ENG_NX};
static const char X_TAG[3] = {'X', 'Y', 'W'};
static int has_x(const sound_t *v, int from, int to)
{
    int k;
    for (k = from; k < to; k++) if (v->x[k]) return 1;
    return 0;
}
static int same_kit(int a, int b)
{
    return !pl_memcmp(S.kit[a], S.kit[b], sizeof S.kit[a]) && !pl_memcmp(S.shape[a], S.shape[b], sizeof S.shape[a]);
}

static void put_page(wbuf_t *w, const step_t *p)
{
    int s, k;
    uint16_t m = 0;
    for (s = 0; s < STEPS; s++) if (p[s].on) m |= (uint16_t)(1u << s);
    w16(w, m);
    for (s = 0; s < STEPS; s++)
        if (p[s].on) {
            uint8_t o[6];
            step_pack(&p[s], o);
            for (k = 0; k < 6; k++) w8(w, o[k]);
        }
}

/* the first page: tracks past it keep their length and other pages in 'N', at the end */
static void put_track(wbuf_t *w, const track_t *t)
{
    w8(w, pl_mini(t->len, STEPS)); w8(w, t->div);
    put_page(w, t->s0);
}

static int page_noted(const track_t *t, int k)
{
    int s;
    for (s = 0; s < STEPS; s++) if (trk_step(t, k * STEPS + s)->on) return 1;
    return 0;
}

/* a lock of a step on the first page (the old section), or past it */
static int lk_saved(int n, int i, int past)
{
    const int at = lk_at(n, i);
    return at && ((at - 1) % MAXSTEPS >= STEPS) == past;
}

static int is_long(int n)
{
    int l, k, i;
    for (l = 0; l < NLANE; l++) {
        const track_t *t = &S.pat[n].t[l];
        if (t->len > STEPS) return 1;
        for (k = 1; k < NSTEPPG; k++) if (page_noted(t, k)) return 1;
    }
    for (i = 0; i < NLOCK; i++) if (lk_saved(n, i, 1)) return 1;
    return 0;
}

/* 'N': the used patterns with more than a page (a bit each), then for each: a lane's length, which pages past
 * the first have notes, those pages; and the locks of those steps. A page shared with one written before is its
 * number instead (which ones: a second byte, flagged by bit 0 of the first). A masked page there: 0x80 + the
 * number, or 0xFF and the page itself, then the steps of it that are on */
static void put_long(wbuf_t *w, uint16_t used)
{
    int n, l, k, i, c, lit = 0;
    uint8_t seen[PL_PAGES] = {0};                  /* a pool page written: its number + 1 */
    uint16_t m = 0;
    for (n = 0; n < SLOTS; n++) if (((used >> n) & 1u) && is_long(n)) m |= (uint16_t)(1u << n);
    if (!m) return;
    w8(w, 'N');
    w16(w, m);
    for (n = 0; n < SLOTS; n++) {
        if (!((m >> n) & 1u)) continue;
        for (l = 0; l < NLANE; l++) {
            const track_t *t = &S.pat[n].t[l];
            int pages = 0, shared = 0;
            uint8_t will[PL_PAGES];                /* written by the time this page is */
            for (k = 0; k < PL_PAGES; k++) will[k] = seen[k] != 0;
            for (k = 1; k < NSTEPPG; k++) {
                unsigned mask;
                int b;
                if (!page_noted(t, k)) continue;
                pages |= 1 << k;
                b = page_base(t->pg[k - 1], &mask);
                if (will[b - 1] || mask != 0xFFFFu) shared |= 1 << k;
                will[b - 1] = 1;
            }
            w8(w, t->len); w8(w, shared ? pages | 1 : pages);
            if (shared) w8(w, shared);
            for (k = 1; k < NSTEPPG; k++) {
                unsigned mask;
                int b;
                if (!((pages >> k) & 1)) continue;
                b = page_base(t->pg[k - 1], &mask);
                if (mask != 0xFFFFu) {             /* masked: the pool page (its number, or here), the steps on */
                    if (seen[b - 1]) w8(w, 0x80 | (seen[b - 1] - 1));
                    else { w8(w, 0xFF); put_page(w, page_data(b)); seen[b - 1] = (uint8_t)++lit; }
                    w16(w, (uint16_t)mask);
                } else if ((shared >> k) & 1) w8(w, seen[b - 1] - 1);
                else { put_page(w, page_data(b)); seen[b - 1] = (uint8_t)++lit; }
            }
        }
        for (i = 0, c = 0; i < NLOCK; i++) c += lk_saved(n, i, 1);
        w8(w, c);
        for (i = 0; i < NLOCK; i++)
            if (lk_saved(n, i, 1)) { w16(w, lk_at(n, i)); w8(w, S.pat[n].lk[i].tgt); w8(w, (uint8_t)S.pat[n].lk[i].val); }
    }
}

static void put_steps_fx(wbuf_t *w, const pattern_t *p)
{
    int i, s, k;
    uint16_t fm = 0;
    for (i = 0; i < NTRK; i++) put_track(w, &p->t[i]);   /* (P: P1's lane; the others: the 'Q' part) */
    for (s = 0; s < STEPS; s++) if (p->fx[s].mask) fm |= (uint16_t)(1u << s);
    w16(w, fm);
    for (s = 0; s < STEPS; s++) {
        if (!p->fx[s].mask) continue;
        w16(w, p->fx[s].mask);
        for (k = 0; k < NFX; k++) if ((p->fx[s].mask >> k) & 1u) w8(w, p->fx[s].amt[k]);
    }
}

/* a pattern's LFOs as 'M' compares them: one with no target counts as untouched */
static int lfo_used_same(int a, int b)
{
    int i;
    for (i = 0; i < NLFOS; i++) {
        const lfo_t *p = &S.lfo[a][i], *q = &S.lfo[b][i];
        if (p->tgt == LT_OFF && q->tgt == LT_OFF) continue;
        if (p->shape != q->shape || p->rate != q->rate || p->tgt != q->tgt || p->dep != q->dep) return 0;
    }
    return 1;
}

/* a pattern's stereo width and Stereoize, set to anything but the defaults? ('V') */
static int stereo_set(int n)
{
    int i;
    for (i = 0; i < NTRK + 4; i++) {
        const tmix_t *m = i < NTRK ? &S.mx[n].tmix[i] : &S.mx[n].pmix[i - NTRK];
        if (m->width != 100 || m->stz) return 1;
    }
    return 0;
}

/* the song's older sections hold one mix: the first pattern's. 'Z', at the end, the patterns whose own differs */
static tmix_t *mix_at(int i) { return i < NTRK ? &S.mx[0].tmix[i] : &S.mx[0].pmix[i - NTRK]; }
#define PMIX_N ((NTRK + 4) * 6 + NLANE + 1)
static void pmix_bytes(const pmix_t *m, uint8_t *b)
{
    int i;
    for (i = 0; i < NTRK + 4; i++, b += 6) {
        const tmix_t *t = i < NTRK ? &m->tmix[i] : &m->pmix[i - NTRK];
        b[0] = t->lev; b[1] = (uint8_t)t->pan; b[2] = t->drive; b[3] = t->verb; b[4] = t->floor; b[5] = t->dly;
    }
    for (i = 0; i < NLANE; i++) *b++ = m->slide[i];
    *b = m->swing;
}
static void pmix_set(pmix_t *m, const uint8_t *b)
{
    int i;
    for (i = 0; i < NTRK + 4; i++, b += 6) {
        tmix_t *t = i < NTRK ? &m->tmix[i] : &m->pmix[i - NTRK];
        t->lev = (uint8_t)pl_clampi(b[0], 0, 100); t->pan = (int8_t)pl_clampi((int8_t)b[1], -8, 8);
        t->drive = (uint8_t)pl_clampi(b[2], 0, 100); t->verb = (uint8_t)pl_clampi(b[3], 0, 100);
        t->floor = (uint8_t)pl_clampi(b[4], 0, t->drive); t->dly = (uint8_t)pl_clampi(b[5], 0, 100);
    }
    for (i = 0; i < NLANE; i++) m->slide[i] = (uint8_t)pl_clampi(*b++, 0, 100);
    m->swing = (uint8_t)pl_clampi(*b, 50, 75);
}

int store_song_encode(uint8_t *buf, int cap)
{
    wbuf_t w = {buf, 0, cap, 0};
    int i, s, n, k, nk = 0, ns = 0, kits[SLOTS];
    uint16_t used = 0, sung = 0;                      /* rows with something in them; rows the song's clips are in */
    w8(&w, 'P'); w8(&w, 'L'); w8(&w, 'S'); w8(&w, '2');
    w8(&w, S.bpm); w8(&w, S.song_on); w8(&w, 0 /* was the song-wide morph */);
    w8(&w, S.mix.vol); w8(&w, S.mix.comp); w8(&w, S.mix.drive); w8(&w, S.mix.verb);
    w8(&w, S.mx[0].swing);
    /* the first 16 rows as older versions hold a song (the whole list: 'R', at the end) */
    for (n = 0; n < SLOTS; n++) w8(&w, n < S.list.n ? row_clip(song_row(n), 0) + 1 : 0);   /* (the bass's clip) */
    for (n = 0; n < SLOTS; n++) w8(&w, n < S.list.n ? pl_mini(song_row(n)->rep, 8) : 1);
    for (k = 0; k < NFX; k++) w8(&w, (int)(S.fxamt[k] * 255.0f + 0.5f));
    for (n = 0; n < SLOTS; n++) if (pattern_used(&S.pat[n])) used |= (uint16_t)(1u << n);
    for (n = 0; n < S.list.n; n++)
        for (i = 0; i < NLANE; i++) if (row_clip(song_row(n), i) != row_clip(song_row(n), 0)) sung |= (uint16_t)(1u << row_clip(song_row(n), i));
    /* the kits worth keeping: of the patterns in use and the one on screen, each distinct one once */
    for (n = 0; n < SLOTS; n++) {
        kit_of[n] = -1;
        for (i = 0; i < NLANE && CL.row[i] != n; i++) {}
        if (!S.kown[n] || !((((unsigned)used | sung) >> n & 1u) || i < NLANE || n == Q.cur_slot || pl_memcmp(&S.mx[n], &S.mx[0], sizeof S.mx[0]) ||
                              !lfo_used_same(n, 0)))
            continue;                              /* (an empty pattern with a mix of its own keeps its kit too) */
        for (k = 0; k < nk; k++) if (same_kit(kits[k], n)) break;
        if (k == nk) kits[nk++] = n;
        kit_of[n] = (int8_t)k;
    }
    /* their sounds, each distinct one once */
    for (k = 0; k < nk; k++)
        for (i = 0; i < NTRK; i++)
            for (s = 0; s < 4; s++) {
                const sound_t *v = &S.kit[kits[k]][i][s];
                int t;
                for (t = 0; t < ns; t++) if (!pl_memcmp(SND(t), v, sizeof *v)) break;
                if (t == ns) { if (ns == MAXSND) return -1; snd_tab[ns++] = (uint16_t)(v - &S.kit[0][0][0]); }
            }
    w8(&w, ns);
    for (k = 0; k < ns; k++) {
        int f = factory_of(SND(k));
        if (f >= 0) { w8(&w, 1); w8(&w, f); continue; }
        w8(&w, 0);
        wname(&w, SND(k)->name);
        for (i = 0; i < ENG_NPARAM; i++) wf(&w, SND(k)->p[i]);
    }
    w8(&w, nk);
    for (k = 0; k < nk; k++)
        for (i = 0; i < NTRK; i++)
            for (s = 0; s < 4; s++) {
                const sound_t *v = &S.kit[kits[k]][i][s];
                const shape_t *sh = &S.shape[kits[k]][i][s];
                int t;
                for (t = 0; t < ns; t++) if (!pl_memcmp(SND(t), v, sizeof *v)) break;
                w8(&w, t);
                w8(&w, (uint8_t)sh->tune); w8(&w, (uint8_t)sh->dec); w8(&w, (uint8_t)sh->tone); w8(&w, sh->to);
            }
    for (n = 0; n < SLOTS; n++) w8(&w, kit_of[n] < 0 ? 255 : kit_of[n]);
    w16(&w, used);
    for (n = 0; n < SLOTS; n++) if ((used >> n) & 1u) put_steps_fx(&w, &S.pat[n]);
    w8(&w, 'M');                                   /* 1.3: the track mixer, at the end (older versions stop before it) */
    for (i = 0; i < NTRK; i++) {
        const tmix_t *t = &S.mx[0].tmix[i];
        w8(&w, t->lev); w8(&w, (uint8_t)t->pan); w8(&w, t->drive); w8(&w, t->verb);
    }
    w8(&w, 'L');                                   /* 1.5: the LFOs (older versions stop before them) */
    for (i = 0; i < LFO_DRUM; i++) {
        w8(&w, S.lfo[0][i].shape); w8(&w, S.lfo[0][i].rate); w8(&w, S.lfo[0][i].tgt); w8(&w, (uint8_t)S.lfo[0][i].dep);
    }
    w8(&w, 'Q');                                   /* P1..P4: their levels, and the lanes of P2..P4 */
    for (i = 0; i < 4; i++) {
        const tmix_t *t = &S.mx[0].pmix[i];
        w8(&w, t->lev); w8(&w, (uint8_t)t->pan); w8(&w, t->drive); w8(&w, t->verb);
    }
    for (n = 0; n < SLOTS; n++)
        if ((used >> n) & 1u) for (i = NTRK; i < NLANE; i++) put_track(&w, &S.pat[n].t[i]);
    for (i = LFO_DRUM; i < NLFO; i++)              /* the drums' own LFOs, if any was touched */
        if (S.lfo[0][i].shape != LS_SINE || S.lfo[0][i].rate != 4 || S.lfo[0][i].tgt != LT_OFF || S.lfo[0][i].dep != 50) break;
    if (i < NLFO) {
        w8(&w, 'D');
        for (i = LFO_DRUM; i < NLFO; i++) {
            w8(&w, S.lfo[0][i].shape); w8(&w, S.lfo[0][i].rate); w8(&w, S.lfo[0][i].tgt); w8(&w, (uint8_t)S.lfo[0][i].dep);
        }
    }
    for (i = 0; i < NTRK + 4; i++) if (mix_at(i)->floor != mix_at(i)->drive) break;
    if (i < NTRK + 4) {                            /* the drive floors, where ALGORITHM has added to a drive */
        w8(&w, 'F');
        for (i = 0; i < NTRK + 4; i++) w8(&w, mix_at(i)->floor);
    }
    for (i = 0; i < NTRK + 4; i++) if (mix_at(i)->dly) break;
    if (i < NTRK + 4) {                            /* the delay sends, if any is up */
        w8(&w, 'E');
        for (i = 0; i < NTRK + 4; i++) w8(&w, mix_at(i)->dly);
    }
    for (i = NLFO; i < 2 * NLFO; i++)              /* LFO 2, if any was touched */
        if (S.lfo[0][i].shape != LS_SINE || S.lfo[0][i].rate != 4 || S.lfo[0][i].tgt != LT_OFF || S.lfo[0][i].dep != 50) break;
    if (i < 2 * NLFO) {
        w8(&w, 'G');
        for (i = NLFO; i < 2 * NLFO; i++) {
            w8(&w, S.lfo[0][i].shape); w8(&w, S.lfo[0][i].rate); w8(&w, S.lfo[0][i].tgt); w8(&w, (uint8_t)S.lfo[0][i].dep);
        }
    }
    for (n = 0, i = 0; n < SLOTS && !i; n++)       /* the parameter locks, if any: per pattern a count, then them */
        for (s = 0; s < NLOCK; s++) i |= ((used >> n) & 1u) && lk_saved(n, s, 0);
    if (i) {
        w8(&w, 'P');
        for (n = 0; n < SLOTS; n++) {
            if (!((used >> n) & 1u)) continue;
            for (s = 0, i = 0; s < NLOCK; s++) i += lk_saved(n, s, 0);
            w8(&w, i);
            for (s = 0; s < NLOCK; s++)
                if (lk_saved(n, s, 0)) {           /* (the lane's first page: lane * 16 + step + 1) */
                    const int at = lk_at(n, s) - 1;
                    w8(&w, at / MAXSTEPS * STEPS + at % MAXSTEPS + 1); w8(&w, S.pat[n].lk[s].tgt); w8(&w, (uint8_t)S.pat[n].lk[s].val);
                }
        }
    }
    for (n = 0; n < 3; n++) {                      /* the filter and envelope bytes 'X', filter 2's 'Y', envelope 2's 'W': */
        const int from = X_FROM[n], to = X_FROM[n + 1];                              /* a count, then (sound, bytes) */
        for (k = 0, i = 0; k < ns; k++) i += factory_of(SND(k)) < 0 && has_x(SND(k), from, to);
        if (!i) continue;
        w8(&w, X_TAG[n]);
        w8(&w, i);
        for (k = 0; k < ns; k++) {
            if (factory_of(SND(k)) >= 0 || !has_x(SND(k), from, to)) continue;
            w8(&w, k);
            for (s = from; s < to; s++) w8(&w, SND(k)->x[s]);
        }
    }
    {   /* the patterns' own mixes: for each the first pattern with the same one, the mix itself after that
         * pattern's own number. Left out when every pattern has the first one's and no slide */
        uint8_t one[PMIX_N];
        int any = 0;
        for (k = 0; k < NLANE; k++) any |= S.mx[0].slide[k];     /* (the older sections have no slides) */
        for (n = 1; n < SLOTS; n++) if (S.kown[n] && pl_memcmp(&S.mx[n], &S.mx[0], sizeof S.mx[0])) any = 1;
        if (any) {
            w8(&w, 'Z');
            for (n = 0; n < SLOTS; n++) {
                int j = 0;                         /* (a pattern with nothing of its own: the first's) */
                if (n && S.kown[n])
                    while (j < n && !((!j || S.kown[j]) && !pl_memcmp(&S.mx[j], &S.mx[n], sizeof S.mx[0]))) j++;
                w8(&w, j);
                if (j != n) continue;
                pmix_bytes(&S.mx[n], one);
                for (i = 0; i < PMIX_N; i++) w8(&w, one[i]);
            }
        }
    }
    w8(&w, 'R');                                   /* the song's rows */
    w8(&w, S.list.n);
    for (n = 0; n < S.list.n; n++) { w8(&w, row_clip(song_row(n), 0)); w8(&w, song_row(n)->rep); w8(&w, song_row(n)->mute); }
    if (pl_memcmp(&S.space, &SPACE_DEF, sizeof S.space)) {   /* the DELAY and REVERB pages, if touched */
        w8(&w, 'T');
        w8(&w, S.space.dfb); w8(&w, S.space.dtone); w8(&w, S.space.vdec); w8(&w, S.space.vtone);
    }
    w8(&w, 'E');                                   /* ECHO's amounts are the bipolar ones */
    if (S.space.damt != SPACE_DEF.damt) { w8(&w, 'D'); w8(&w, S.space.damt); }   /* after 'E': older versions stop there */
    put_long(&w, used);                            /* (older versions stop before it) */
    if (S.space.vsend != SPACE_DEF.vsend) { w8(&w, 'W'); w8(&w, S.space.vsend); }   /* last: the reverb's master send */
    {
        static const comp_t none;
        if (pl_memcmp(&S.comp, &none, sizeof none)) {   /* the COMPRESSOR page, if touched */
            const comp_t *c = &S.comp;
            w8(&w, 'C');
            w8(&w, (uint8_t)c->atk); w8(&w, (uint8_t)c->rel); w8(&w, (uint8_t)c->gain);
        }
    }
    /* 'M': the patterns whose LFOs are not pattern 1's, each with only those that have a target; 0 ends it */
    for (n = 1; n < SLOTS && (!S.kown[n] || lfo_used_same(n, 0)); n++) { }
    if (n < SLOTS) {
        w8(&w, 'M');
        for (; n < SLOTS; n++) {
            int cnt = 0;
            if (!S.kown[n] || lfo_used_same(n, 0)) continue;
            for (i = 0; i < NLFOS; i++) cnt += S.lfo[n][i].tgt != LT_OFF;
            w8(&w, (uint8_t)n); w8(&w, (uint8_t)cnt);
            for (i = 0; i < NLFOS; i++) {
                const lfo_t *l = &S.lfo[n][i];
                if (l->tgt == LT_OFF) continue;
                w8(&w, (uint8_t)i); w8(&w, l->shape); w8(&w, l->rate); w8(&w, l->tgt); w8(&w, (uint8_t)l->dep);
            }
        }
        w8(&w, 0);
    }
    for (n = 0, i = S.mix.width != 100 || S.mix.stz; n < SLOTS && !i; n++) i = stereo_set(n);
    if (i) {                                       /* 'V': stereo width, Stereoize: the master's, then the patterns that have any */
        w8(&w, 'V'); w8(&w, S.mix.width); w8(&w, S.mix.stz);
        for (n = 0; n < SLOTS; n++) {
            if (!stereo_set(n)) continue;
            w8(&w, (uint8_t)(n + 1));
            for (i = 0; i < NTRK + 4; i++) {
                const tmix_t *m = i < NTRK ? &S.mx[n].tmix[i] : &S.mx[n].pmix[i - NTRK];
                w8(&w, m->width); w8(&w, m->stz);
            }
        }
        w8(&w, 0);
    }
    if (S.mix.scale) { w8(&w, 'K'); w8(&w, S.mix.scale); }      /* 'K': a chosen scale (auto: nothing) */
    if (S.mix.bmono) { w8(&w, 'B'); w8(&w, S.mix.bmono); }      /* 'B': the bass mono crossover (off: nothing) */
    for (n = 0, i = 0; n < S.list.n; n++)
        for (k = 1; k < NLANE; k++) i |= row_clip(song_row(n), k) != row_clip(song_row(n), 0);
    if (i) {                               /* 'I': each row's seven clips (without it: all parts the bass's, as older versions play) */
        w8(&w, 'I');
        for (n = 0; n < S.list.n; n++) for (k = 0; k < (int)sizeof song_row(0)->v; k++) w8(&w, song_row(n)->v[k]);
    }
    {
        static const uint8_t def[3][4] = MFX_DEF;
        if (pl_memcmp(S.mfx, def, sizeof def)) {   /* 'F': DIST, CHORUS, PHASER (all as they come: nothing) */
            w8(&w, 'F');
            for (n = 0; n < 3; n++) for (k = 0; k < 4; k++) w8(&w, S.mfx[n][k]);
        }
    }
    for (n = 0, i = 0; n < SLOTS && !i; n++)
        for (k = 0; k < NLANE; k++) for (s = 0; s < NMTX; s++) i |= S.mtx[n][k][s].tgt != LT_OFF;
    if (i) {                                       /* 'J': the matrices: each clip's lane with a slot set, 0 ends */
        w8(&w, 'J');
        for (n = 0; n < SLOTS; n++)
            for (k = 0; k < NLANE; k++) {
                int cnt = 0;
                for (s = 0; s < NMTX; s++) cnt += S.mtx[n][k][s].tgt != LT_OFF;
                if (!cnt) continue;
                w8(&w, (uint8_t)(n + 1)); w8(&w, (uint8_t)k); w8(&w, (uint8_t)cnt);
                for (s = 0; s < NMTX; s++) {
                    const mtx_t *x = &S.mtx[n][k][s];
                    if (x->tgt != LT_OFF) { w8(&w, (uint8_t)s); w8(&w, (uint8_t)x->src); w8(&w, (uint8_t)x->tgt); w8(&w, (uint8_t)mtx_raw(x)); }
                }
            }
        w8(&w, 0);
    }
    return w.bad ? -1 : w.n;
}

static void read_shape(rbuf_t *r, shape_t *sh)
{
    sh->tune = (int8_t)pl_clampi((int8_t)r8(r), -12, 12);
    sh->dec = (int8_t)pl_clampi((int8_t)r8(r), -8, 8);
    sh->tone = (int8_t)pl_clampi((int8_t)r8(r), -10, 10);
    sh->to = (int8_t)(r8(r) & 3);
}
static void read_sound(rbuf_t *r, sound_t *v)
{
    int k;
    rname(r, v->name);
    for (k = 0; k < ENG_NPARAM; k++) v->p[k] = rf(r);
    pl_memset(v->x, 0, sizeof v->x);
    hort_upgrade(v->p);
    snd_convert(v);                            /* (a synth saved before the common envelope) */
}

static void get_lfo_in(rbuf_t *r, lfo_t *l, int i)
{
    l->shape = (uint8_t)pl_clampi(r8(r), 0, NLSHAPE - 1);
    l->rate = (uint8_t)pl_clampi(r8(r), 0, NLRATE - 1);
    l->tgt = (uint8_t)pl_clampi(r8(r), 0, NLTGT - 1);
    l->dep = (int8_t)pl_clampi((int8_t)r8(r), -100, 100);
    if (l->tgt == LT_FX + FX_PITCH) l->tgt = LT_PITCH;   /* (one PITCH now) */
    if (!lfo_tgt_ok(i, l->tgt)) l->tgt = LT_OFF;   /* (a mix effect on a track's own: not any more) */
}
static void get_lfo(rbuf_t *r, int i) { get_lfo_in(r, &S.lfo[0][i], i); }


static void get_page(rbuf_t *r, step_t *p, int v2)
{
    int s, k;
    const uint16_t m = (uint16_t)r16(r);
    for (s = 0; s < STEPS; s++)
        if ((m >> s) & 1u) {
            uint8_t o[6] = {0};
            for (k = 0; k < (v2 ? 6 : 5); k++) o[k] = (uint8_t)r8(r);
            step_unpack(o, &p[s], v2);
        }
}

static void get_track(rbuf_t *r, track_t *t, int v2)
{
    t->len = (uint8_t)pl_clampi(r8(r), 1, STEPS);
    t->div = (uint8_t)r8(r);
    if (t->div != 1 && t->div != 2 && t->div != 4 && t->div != DIV_32) t->div = 1;
    get_page(r, t->s0, v2);
}

static void get_long(rbuf_t *r)
{
    int n, l, k, s, c, lit = 0;
    uint8_t ids[PL_PAGES];                         /* the pool page each written one went to */
    const uint16_t m = (uint16_t)r16(r);
    for (n = 0; n < SLOTS && !r->bad; n++) {
        if (!((m >> n) & 1u)) continue;
        for (l = 0; l < NLANE && !r->bad; l++) {
            track_t *t = &S.pat[n].t[l];
            const int len = pl_clampi(r8(r), 1, MAXSTEPS), pages = r8(r), shared = pages & 1 ? r8(r) : 0;
            t->len = (uint8_t)len;
            for (k = 1; k < NSTEPPG; k++) {
                if (!((pages >> k) & 1)) continue;
                if ((shared >> k) & 1) {
                    const int o = r8(r);
                    int b = 0, ref;
                    if (o == 0xFF) {               /* the pool page comes with it */
                        step_t p[STEPS];
                        pl_memset(p, 0, sizeof p);
                        get_page(r, p, 1);
                        b = page_load(p);
                        if (lit < PL_PAGES) ids[lit++] = (uint8_t)b;
                    } else if ((o & 0x7F) < lit) b = ids[o & 0x7F];
                    else r->bad = 1;
                    if (!(o & 0x80)) { t->pg[k - 1] = (uint8_t)b; continue; }
                    {
                        const unsigned mask = (unsigned)r16(r);
                        if (!b) continue;
                        while (!(ref = page_ref(b, mask)) && undo_evict()) {}
                        if (ref) t->pg[k - 1] = (uint8_t)ref;
                        else {                     /* (no masked page free: a whole one) */
                            step_t p[STEPS];
                            for (s = 0; s < STEPS; s++) { p[s] = page_data(b)[s]; if (!((mask >> s) & 1u)) p[s].on = 0; }
                            pl_memcpy(trk_page_w(t, k), p, sizeof p);
                        }
                    }
                    continue;
                }
                get_page(r, trk_page_w(t, k), 1);
                if (l >= TRK_PERC) for (s = 0; s < STEPS; s++) if (trk_step(t, k * STEPS + s)->on) trk_page_w(t, k)[s].snd = (int8_t)(l - TRK_PERC);
                if (lit < PL_PAGES) ids[lit++] = t->pg[k - 1];
            }
        }
        for (c = r8(r), k = 0; c > 0 && !r->bad; c--) {
            const int at = r16(r), tgt = r8(r), val = r8(r);
            while (k < NLOCK && lk_at(n, k)) k++;
            if (k == NLOCK || at < 1 || at > NLANE * MAXSTEPS) continue;
            lk_put(n, k, at);
            S.pat[n].lk[k].tgt = (uint8_t)tgt; S.pat[n].lk[k].val = (int8_t)val;
        }
    }
}

static void get_mix(rbuf_t *r, tmix_t *t)
{
    t->lev = (uint8_t)pl_clampi(r8(r), 0, 100);
    t->pan = (int8_t)pl_clampi((int8_t)r8(r), -8, 8);
    t->drive = (uint8_t)pl_clampi(r8(r), 0, 100);
    t->verb = (uint8_t)pl_clampi(r8(r), 0, 100);
    t->floor = t->drive;
}

static void get_steps_fx(rbuf_t *r, pattern_t *p, int v2)
{
    int i, s, k;
    uint16_t fm;
    for (i = 0; i < NTRK; i++) get_track(r, &p->t[i], v2);
    fm = (uint16_t)r16(r);
    for (s = 0; s < STEPS; s++) {
        if (!((fm >> s) & 1u)) continue;
        p->fx[s].mask = (uint16_t)r16(r);
        for (k = 0; k < NFX; k++) if ((p->fx[s].mask >> k) & 1u) p->fx[s].amt[k] = (uint8_t)r8(r);
    }
}

static sound_t sound_at(const uint8_t *buf, int len, int at)
{
    rbuf_t r = {buf, len, at, 0};
    sound_t v;
    if (r8(&r) == 1) return lab_factory(r8(&r));
    read_sound(&r, &v);
    return v;
}

/* a song from before ECHO's time was bipolar: its five values (1 2 3 4 6 /16), the same ones now */
static float echo_old(float a)
{
    static const uint8_t AT[5] = {0, 3, 5, 6, 7};
    return echo_amt(AT[pl_clampi((int)(a * 5.0f), 0, 4)]);
}

static void echo_upgrade(void)
{
    int n, s;
    S.fxamt[FX_ECHO] = echo_old(S.fxamt[FX_ECHO]);
    for (n = 0; n < SLOTS; n++)
        for (s = 0; s < STEPS; s++) {
            fxstep_t *f = &S.pat[n].fx[s];
            if ((f->mask >> FX_ECHO) & 1u) f->amt[FX_ECHO] = (uint8_t)(echo_old(f->amt[FX_ECHO] / 255.0f) * 255.0f + 0.5f);
        }
}

int store_song_decode(const uint8_t *buf, int len)
{
    rbuf_t r = {buf, len, 0, 0};
    int i, s, n, k, v2, first = -1, nk = 0, kits_at = 0;
    uint8_t ref[SLOTS];
    uint16_t used;
    if (len < 8 || buf[0] != 'P' || buf[1] != 'L' || buf[2] != 'S' || (buf[3] != '1' && buf[3] != '2')) return -1;
    v2 = buf[3] == '2';
    r.at = 4;
    undo_reset();                          /* (every load forgets it; its pages must not crowd this song's) */
    song_new();
    S.bpm = (uint8_t)pl_clampi(r8(&r), 40, 240);
    S.song_on = (uint8_t)(r8(&r) != 0);
    (void)r8(&r);                          /* (was the song-wide morph) */
    S.mix.vol = (uint8_t)pl_clampi(r8(&r), 0, 100); S.mix.comp = (uint8_t)pl_clampi(r8(&r), 0, 100);
    S.mix.drive = (uint8_t)pl_clampi(r8(&r), 0, 100); S.mix.verb = (uint8_t)pl_clampi(r8(&r), 0, 200);
    if (v2) S.mx[0].swing = (uint8_t)pl_clampi(r8(&r), 50, 75);
    {   /* 16 positions, some of them empty: the others become the rows */
        uint8_t pos[SLOTS];
        int m = 0;
        for (n = 0; n < SLOTS; n++) pos[n] = (uint8_t)pl_clampi(r8(&r), 0, SLOTS);
        for (n = 0; n < SLOTS; n++) {
            const int rep = v2 ? pl_clampi(r8(&r), 1, 8) : 1;
            if (!pos[n]) continue;
            row_set_all(song_row(m), pos[n] - 1); song_row(m)->rep = (uint8_t)rep; song_row(m)->mute = 0;
            m++;
        }
        if (m) S.list.n = (uint8_t)m;
    }
    for (k = 0; k < NFX; k++) S.fxamt[k] = r8(&r) / 255.0f;
    if (!v2) {                                     /* 1.0: one kit for the whole song, every pattern a copy */
        for (i = 0; i < NTRK; i++)
            for (s = 0; s < 4; s++) read_shape(&r, &S.shape[0][i][s]);
        for (i = 0; i < NTRK; i++)
            for (s = 0; s < 4; s++) read_sound(&r, &S.kit[0][i][s]);
        for (n = 1; n < SLOTS; n++) {
            pl_memcpy(S.kit[n], S.kit[0], sizeof S.kit[n]);
            pl_memcpy(S.shape[n], S.shape[0], sizeof S.shape[n]);
        }
    } else {
        uint16_t *const snd_at = snd_tab;
        int ns = r8(&r);
        for (k = 0; k < ns && !r.bad; k++) {       /* the sound table: where each one starts */
            snd_at[k] = (uint16_t)r.at;
            if (r8(&r) == 1) r8(&r);
            else { int nl = r8(&r); r.at += nl + ENG_NPARAM * 4; }
        }
        nk = r8(&r);
        kits_at = r.at;
        r.at += nk * NTRK * 4 * 5;
        for (n = 0; n < SLOTS; n++) ref[n] = (uint8_t)r8(&r);
        if (r.at > len) return -1;
        for (n = 0; n < SLOTS; n++) {
            rbuf_t kr = {buf, len, 0, 0};
            if (ref[n] >= nk) continue;
            kr.at = kits_at + ref[n] * NTRK * 4 * 5;
            for (i = 0; i < NTRK * 4; i++) {
                int t = r8(&kr);
                S.kit[n][i / 4][i % 4] = t < ns ? sound_at(buf, len, snd_at[t]) : lab_factory(lab_first(i / 4) + i % 4);
                read_shape(&kr, &S.shape[n][i / 4][i % 4]);
            }
            S.kown[n] = 1;
            if (first < 0) first = n;
        }
        for (n = 0; n < SLOTS; n++) {              /* the rest: a copy of the first, taken over later */
            if (ref[n] < nk) continue;
            S.kown[n] = 0;
            if (first >= 0) {
                pl_memcpy(S.kit[n], S.kit[first], sizeof S.kit[n]);
                pl_memcpy(S.shape[n], S.shape[first], sizeof S.shape[n]);
            }
        }
    }
    used = (uint16_t)r16(&r);
    for (n = 0; n < SLOTS && !r.bad; n++)
        if ((used >> n) & 1u) {
            get_steps_fx(&r, &S.pat[n], v2);
            if (!v2) S.kown[n] = 1;                /* 1.0: each used pattern keeps a copy of the kit */
        }
    if (!v2 || first < 0) S.kown[0] = 1;
    if (!r.bad && r.at + 1 + NTRK * 4 <= len && buf[r.at] == 'M') {   /* 1.3: the track mixer (else: as before) */
        r.at++;
        for (i = 0; i < NTRK; i++) get_mix(&r, &S.mx[0].tmix[i]);
    }
    if (!r.bad && r.at + 1 + LFO_DRUM * 4 <= len && buf[r.at] == 'L') {   /* 1.5: the LFOs (else: all off) */
        r.at++;
        for (i = 0; i < LFO_DRUM; i++) get_lfo(&r, i);
    }
    if (!r.bad && r.at + 1 + 4 * 4 <= len && buf[r.at] == 'Q') {   /* P's four lanes */
        r.at++;
        for (i = 0; i < 4; i++) get_mix(&r, &S.mx[0].pmix[i]);
        for (n = 0; n < SLOTS && !r.bad; n++)
            if ((used >> n) & 1u)
                for (i = NTRK; i < NLANE; i++) {
                    get_track(&r, &S.pat[n].t[i], v2);
                    for (s = 0; s < STEPS; s++) if (S.pat[n].t[i].s0[s].on) S.pat[n].t[i].s0[s].snd = (int8_t)(i - TRK_PERC);
                }
        for (n = 0; n < SLOTS; n++)
            for (s = 0; s < STEPS; s++) S.pat[n].t[TRK_PERC].s0[s].snd = 0;
        if (!r.bad && r.at + 1 + 4 * 4 <= len && buf[r.at] == 'D') {   /* the drums' own LFOs */
            r.at++;
            for (i = LFO_DRUM; i < NLFO; i++) get_lfo(&r, i);
        }
        if (!r.bad && r.at + 1 + NTRK + 4 <= len && buf[r.at] == 'F') {   /* the drive floors (else: the drive) */
            r.at++;
            for (i = 0; i < NTRK + 4; i++) mix_at(i)->floor = (uint8_t)pl_clampi(r8(&r), 0, mix_at(i)->drive);
        }
        if (!r.bad && r.at + 1 + NTRK + 4 <= len && buf[r.at] == 'E') {   /* the delay sends (else: off) */
            r.at++;
            for (i = 0; i < NTRK + 4; i++) mix_at(i)->dly = (uint8_t)pl_clampi(r8(&r), 0, 100);
        }
        if (!r.bad && r.at + 1 + NLFO * 4 <= len && buf[r.at] == 'G') {   /* LFO 2 (else: off) */
            r.at++;
            for (i = NLFO; i < 2 * NLFO; i++) get_lfo(&r, i);
        }
        if (!r.bad && r.at + 1 + 2 * NLFO * 4 <= len && buf[r.at] == 'H')   /* LFO 3 and 4: gone, skipped */
            r.at += 1 + 2 * NLFO * 4;
        if (!r.bad && r.at + 1 <= len && buf[r.at] == 'P') {   /* the parameter locks */
            r.at++;
            for (n = 0; n < SLOTS && !r.bad; n++) {
                int c;
                if (!((used >> n) & 1u)) continue;
                for (c = r8(&r), s = 0; s < c && !r.bad; s++) {
                    const int at = r8(&r), tgt = r8(&r), val = r8(&r);
                    if (s >= NLOCK || at < 1 || at > NLANE * STEPS) continue;
                    lk_put(n, s, (at - 1) / STEPS * MAXSTEPS + (at - 1) % STEPS + 1);
                    S.pat[n].lk[s].tgt = (uint8_t)tgt; S.pat[n].lk[s].val = (int8_t)val;
                }
            }
        }
        for (s = 0; s < 3; s++) {                      /* the filter and envelope bytes, filter 2's, envelope 2's */
            const int from = X_FROM[s], to = X_FROM[s + 1];
            int c;
            if (!v2 || r.bad || r.at + 2 > len || buf[r.at] != X_TAG[s]) continue;
            r.at++;
            for (c = r8(&r); c > 0 && !r.bad; c--) {
                const int t = r8(&r);
                uint8_t x[ENG_NX];
                for (k = from; k < to; k++) x[k] = (uint8_t)r8(&r);
                if (r.bad) break;
                for (n = 0; n < SLOTS; n++) {      /* every place that holds that sound */
                    const int kit = ref[n] < nk ? ref[n] : first >= 0 ? ref[first] : nk;
                    if (kit >= nk) continue;
                    for (i = 0; i < NTRK * 4; i++)
                        if (buf[kits_at + kit * NTRK * 4 * 5 + i * 5] == t)
                            pl_memcpy(S.kit[n][i / 4][i % 4].x + from, x + from, (size_t)(to - from));
                }
            }
        }
        if (v2 && !r.bad && r.at + 1 + NLANE == len && buf[r.at] == 'G') {   /* one slide a lane, for the song */
            r.at++;
            for (k = 0; k < NLANE; k++) S.mx[0].slide[k] = (uint8_t)pl_clampi(r8(&r), 0, 100);
        }
    } else {                                       /* a song from before: P's notes, each to its sound's lane */
        for (n = 0; n < SLOTS; n++) { one_sound(n); p_split(&S.pat[n]); }
    }
    for (n = 1; n < SLOTS; n++) S.mx[n] = S.mx[0];
    if (!r.bad && r.at + 1 <= len && buf[r.at] == 'Z') {
        r.at++;
        for (n = 0; n < SLOTS && !r.bad; n++) {
            uint8_t one[PMIX_N];
            const int j = r8(&r);
            if (j < n) { S.mx[n] = S.mx[j]; continue; }
            for (i = 0; i < PMIX_N; i++) one[i] = (uint8_t)r8(&r);
            if (!r.bad) pmix_set(&S.mx[n], one);
        }
    }
    if (!r.bad && r.at + 2 <= len && buf[r.at] == 'R') {
        int m;
        r.at++;
        m = pl_clampi(r8(&r), 1, SONG_MAX);
        pl_memset(&S.list, 0, sizeof S.list);
        for (n = 0; n < m; n++) {
            row_set_all(song_row(n), pl_clampi(r8(&r), 0, SLOTS - 1));
            song_row(n)->rep = (uint8_t)pl_clampi(r8(&r), 1, SONG_REP_MAX);
            song_row(n)->mute = (uint8_t)r8(&r);
            if (song_row(n)->mute & (1 << TRK_PERC))   /* (D muted in an older song: its four drums) */
                song_row(n)->mute = (uint8_t)((song_row(n)->mute & ~(1 << TRK_PERC)) | 0xF0);
        }
        S.list.n = (uint8_t)m;
    }
    if (!r.bad && r.at + 5 <= len && buf[r.at] == 'T') {
        r.at++;
        S.space.dfb = (uint8_t)pl_clampi(r8(&r), 0, DFB_MAX); S.space.dtone = (uint8_t)pl_clampi(r8(&r), 0, 100);
        S.space.vdec = (uint8_t)pl_clampi(r8(&r), 0, 100); S.space.vtone = (uint8_t)pl_clampi(r8(&r), 0, 100);
    }
    for (n = 1; n < SLOTS; n++) pl_memcpy(S.lfo[n], S.lfo[0], sizeof S.lfo[n]);   /* (then 'M': its own) */
    if (!(r.at < len && buf[r.at] == 'E')) echo_upgrade();
    else {
        r.at++;
        if (r.at + 2 <= len && buf[r.at] == 'D') { S.space.damt = (uint8_t)pl_clampi(buf[r.at + 1], 0, 100); r.at += 2; }
        if (!r.bad && r.at + 3 <= len && buf[r.at] == 'N') { r.at++; pages_loading(1); get_long(&r); pages_loading(0); }
        if (!r.bad && r.at + 2 <= len && buf[r.at] == 'W') { S.space.vsend = (uint8_t)pl_clampi(buf[r.at + 1], 0, 100); r.at += 2; }
        if (!r.bad && r.at + 4 <= len && buf[r.at] == 'C') {
            comp_t *c = &S.comp;
            r.at++;
            c->atk = (int8_t)pl_clampi((int8_t)r8(&r), 1 - COMP_ATK_DEF, 100 - COMP_ATK_DEF);
            c->rel = (int8_t)pl_clampi((int8_t)r8(&r), 1 - COMP_REL_DEF, 100 - COMP_REL_DEF);
            c->gain = (int8_t)pl_clampi((int8_t)r8(&r), -35, 35);
        }
        if (!r.bad && r.at + 2 <= len && buf[r.at] == 'M') {
            r.at++;
            while (!r.bad && (n = r8(&r)) > 0 && n < SLOTS) {
                int cnt = r8(&r), j;
                for (j = 0; j < NLFOS; j++) {       /* none, then those listed */
                    lfo_t *l = &S.lfo[n][j];
                    l->shape = LS_SINE; l->rate = 4; l->tgt = LT_OFF; l->dep = 50;
                }
                while (cnt-- > 0 && !r.bad) {
                    j = r8(&r);
                    if (j >= NLFOS) r.bad = 1;
                    else get_lfo_in(&r, &S.lfo[n][j], j);
                }
            }
        }
        if (!r.bad && r.at + 4 <= len && buf[r.at] == 'V') {   /* the stereo width and Stereoize (else: as they are) */
            r.at++;
            S.mix.width = (uint8_t)pl_clampi(r8(&r), 0, 200); S.mix.stz = (uint8_t)pl_clampi(r8(&r), 0, 100);
            while (!r.bad && (n = r8(&r)) > 0 && n <= SLOTS) {
                for (i = 0; i < NTRK + 4; i++) {
                    tmix_t *m = i < NTRK ? &S.mx[n - 1].tmix[i] : &S.mx[n - 1].pmix[i - NTRK];
                    m->width = (uint8_t)pl_clampi(r8(&r), 0, 200); m->stz = (uint8_t)pl_clampi(r8(&r), 0, 100);
                }
            }
        }
        if (!r.bad && r.at + 2 <= len && buf[r.at] == 'K') { S.mix.scale = (uint8_t)pl_clampi(buf[r.at + 1], 0, NSCALES * 12); r.at += 2; }
        if (!r.bad && r.at + 2 <= len && buf[r.at] == 'B') { S.mix.bmono = (uint8_t)pl_clampi(buf[r.at + 1], 0, BM_N - 1); r.at += 2; }
        if (!r.bad && r.at + 1 + S.list.n * (int)sizeof song_row(0)->v <= len && buf[r.at] == 'I') {
            r.at++;
            for (n = 0; n < S.list.n; n++) for (k = 0; k < (int)sizeof song_row(0)->v; k++) song_row(n)->v[k] = (uint8_t)r8(&r);
        }
        if (!r.bad && r.at + 13 <= len && buf[r.at] == 'F') {
            r.at++;
            for (n = 0; n < 3; n++) for (k = 0; k < 4; k++) S.mfx[n][k] = (uint8_t)pl_clampi(r8(&r), 0, n == 0 && k == 0 ? 11 : 127);
        }
        if (!r.bad && r.at + 2 <= len && buf[r.at] == 'J') {
            r.at++;
            while (!r.bad && (n = r8(&r)) > 0 && n <= SLOTS) {
                const int lane = r8(&r);
                int cnt = r8(&r);
                while (cnt-- > 0 && !r.bad) {
                    const int u = r8(&r), src = r8(&r), tgt = r8(&r), amt = (int8_t)r8(&r);
                    if (lane >= NLANE || u >= NMTX) { r.bad = 1; break; }
                    S.mtx[n - 1][lane][u].src = (unsigned)(src < NMS ? src : 0);
                    S.mtx[n - 1][lane][u].tgt = (unsigned)(tgt < NLTGT && !(tgt >= LT_FX && tgt < LT_SYN) ? tgt : LT_OFF);
                    mtx_set_raw(&S.mtx[n - 1][lane][u], amt);
                }
            }
        }
    }
    return r.bad ? -1 : 0;
}

int store_user_encode(uint8_t *buf, int cap)
{
    wbuf_t w = {buf, 0, cap, 0};
    uint32_t m = 0;
    int u, k;
    w8(&w, 'P'); w8(&w, 'L'); w8(&w, 'U'); w8(&w, '1');
    w8(&w, (uint8_t)(SET.palette | 0x80u)); w8(&w, SET.invert); w8(&w, SET.leds); w8(&w, SET.sync >= 3 ? SET.sync + 3 : SET.sync);
    w8(&w, SET.rnd_style); w8(&w, SET.rnd_density); w8(&w, SET.lib_open); w8(&w, (uint8_t)((SET.usb_only == 1) | SET.screen_safe << 1 | (SET.usb_only == 2) << 2 | (((SET.notes_ch ? 0 : 7) + (SET.quant + 1) % 7) % 17) << 3));
    for (u = 0; u < NUSER; u++) if (user_used[u]) m |= 1u << u;
    w32(&w, m);
    for (u = 0; u < NUSER; u++) {
        if (!user_used[u]) continue;
        wname(&w, USER[u].name);
        for (k = 0; k < ENG_NPARAM; k++) wf(&w, USER[u].p[k]);
    }
    w8(&w, 'X');                               /* their filter and envelope bytes (older versions stop before) */
    for (u = 0; u < NUSER; u++)
        if (user_used[u]) for (k = 0; k < X_SAVED; k++) w8(&w, USER[u].x[k]);
    w8(&w, 'Y');                               /* ... and filter 2's */
    for (u = 0; u < NUSER; u++)
        if (user_used[u]) for (k = X_SAVED; k < X_F2END; k++) w8(&w, USER[u].x[k]);
    w8(&w, 'W');                               /* ... and envelope 2's */
    for (u = 0; u < NUSER; u++)
        if (user_used[u]) for (k = X_F2END; k < ENG_NX; k++) w8(&w, USER[u].x[k]);
    return w.bad ? -1 : w.n;
}

int store_user_decode(const uint8_t *buf, int len)
{
    rbuf_t r = {buf, len, 0, 0};
    uint32_t m;
    int u, k;
    if (len < 16 || buf[0] != 'P' || buf[1] != 'L' || buf[2] != 'U' || buf[3] != '1') return -1;
    r.at = 4;
    {   /* bit 7: the current palette list. Older saves: 0 PLAYDATE, 1 PAPER (both NIGHT, the other way round), 2 NIGHT,
         * 3 AMBER, 4 MINT (TEAL), 5 BLUEPRINT (BLUE) */
        static const uint8_t OLD[6] = {0, 0, 0, 1, 2, 3};
        int p = r8(&r), inv = r8(&r) & 1;
        if (p & 0x80) p &= 0x7F;
        else { int flip = p < 2; p = OLD[p % 6]; if (flip) inv ^= 1; }
        SET.palette = (uint8_t)(p % PL_NPAL); SET.invert = (uint8_t)inv;
    }
    SET.leds = (uint8_t)pl_clampi(r8(&r), 0, 2);
    {   /* (the test builds stored 3 and 4 for the upside-down pulses: now the only kind; 2.0's FOLLOW, BT LEAD,
         * BT FOLLOW are stored as 6..8) */
        int sy = pl_clampi(r8(&r), 0, 8);
        SET.sync = (uint8_t)(sy >= 6 ? sy - 3 : sy == 5 ? 0 : sy > 2 ? sy - 2 : sy);
        if (SET.sync == 2) SET.sync = 1;              /* (PHONES is gone: PULSE is that now) */
    }
    SET.rnd_style = (uint8_t)pl_clampi(r8(&r), 0, NSTYLES - 1);
    SET.rnd_density = (uint8_t)pl_clampi(r8(&r), 1, 8);
    SET.lib_open = (uint8_t)pl_clampi(r8(&r), 0, SLOTS);
    {   /* (was a spare 0: older saves play on both, at the fast screen clock) */
        int b = r8(&r);
        SET.usb_only = (uint8_t)((b & 4) ? 2 : (b & 1));
        SET.screen_safe = (uint8_t)((b >> 1) & 1);
        SET.notes_ch = (uint8_t)((b >> 3) % 17 < 7 || (b >> 3) % 17 > 13);   /* (bits 3..7: notes on 0..6, off 7..13, plus the launch quantize; older saves' 0: on, clip end) */
        SET.quant = (uint8_t)(((b >> 3) % 7 + 6) % 7);
    }
    m = r32(&r);
    for (u = 0; u < NUSER; u++) {
        user_used[u] = 0;
        if (!((m >> u) & 1u)) continue;
        rname(&r, USER[u].name);
        for (k = 0; k < ENG_NPARAM; k++) USER[u].p[k] = rf(&r);
        pl_memset(USER[u].x, 0, sizeof USER[u].x);
        hort_upgrade(USER[u].p);
        if (r.bad) break;
        user_used[u] = 1;
    }
    if (!r.bad && r.at < len && buf[r.at] == 'X') {
        r.at++;
        for (u = 0; u < NUSER && !r.bad; u++)
            if (user_used[u]) for (k = 0; k < X_SAVED; k++) USER[u].x[k] = (uint8_t)r8(&r);
    }
    if (!r.bad && r.at < len && buf[r.at] == 'Y') {
        r.at++;
        for (u = 0; u < NUSER && !r.bad; u++)
            if (user_used[u]) for (k = X_SAVED; k < X_F2END; k++) USER[u].x[k] = (uint8_t)r8(&r);
    }
    if (!r.bad && r.at < len && buf[r.at] == 'W') {
        r.at++;
        for (u = 0; u < NUSER && !r.bad; u++)
            if (user_used[u]) for (k = X_F2END; k < ENG_NX; k++) USER[u].x[k] = (uint8_t)r8(&r);
    }
    for (u = 0; u < NUSER; u++) if (user_used[u]) snd_convert(&USER[u]);
    return r.bad ? -1 : 0;
}

/* ------------------------------------------------------------ the sectors */

static int write_record(int sector, uint32_t magic, uint32_t seq, const uint8_t *data, uint32_t n)
{
    rec_t h;
    if (n > SEC - sizeof h) return -1;
    if (!((blank >> sector) & 1u) && plat_flash_erase(sector)) return -2;
    blank &= ~(1u << sector);
    if (n && plat_flash_prog(sector, sizeof h, data, n)) return -3;
    h.magic = magic; h.seq = seq; h.len = n; h.crc = crc32(data, n);
    return plat_flash_prog(sector, 0, &h, sizeof h) ? -4 : 0;   /* the header last: it commits */
}

static int read_record(int sector, uint32_t magic, uint32_t *seq, uint8_t *data, uint32_t cap, uint32_t *n)
{
    rec_t h;
    if (plat_flash_read(sector, 0, &h, sizeof h)) return -1;
    if (h.magic != magic || h.len > cap || h.len > SEC - sizeof h) return -1;
    if (plat_flash_read(sector, sizeof h, data, h.len)) return -1;
    if (crc32(data, h.len) != h.crc) return -1;
    *seq = h.seq;
    *n = h.len;
    return 0;
}

static int newer(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }

static int is_blank(const uint8_t *p, uint32_t n)
{
    while (n--) if (*p++ != 0xFFu) return 0;
    return 1;
}

static void bg_cancel(void);

/* both index sectors, every record; the newest valid one wins */
static void index_load(void)
{
    static uint8_t r[IREC];
    uint32_t best = 0;
    int sec, k, found = 0;
    idx_copy = -1;
    idx_next = 0;
    pl_memset(&IDX, 0, sizeof IDX);
    IDX.magic = IDX_MAGIC;
    for (sec = 0; sec < 2; sec++) {
        int last = -1;
        for (k = 0; k < NIREC; k++) {
            const rec_t *h = (const rec_t *)(const void *)r;
            if (plat_flash_read(sec, (uint32_t)k * IREC, r, IREC)) { last = NIREC - 1; break; }
            if (!is_blank(r, IREC)) last = k;
            if (h->magic == IDX_MAGIC && h->len == sizeof(index_t) &&
                crc32(r + sizeof(rec_t), h->len) == h->crc && (!found || newer(h->seq, best))) {
                pl_memcpy(&IDX, r + sizeof(rec_t), sizeof IDX);
                best = h->seq;
                found = 1;
                idx_copy = sec;
            }
        }
        if (last < 0) blank |= 1u << sec;
        if (idx_copy == sec) idx_next = last + 1;    /* (a record cut off by a power loss is skipped) */
    }
}

/* the place for the next index record: 0 ok; 1 the other sector needs an erase first (and erase = 0 says
 * not now); <0 error */
static int index_place(int erase, int *sec, int *slot)
{
    if (idx_copy >= 0 && idx_next < NIREC) { *sec = idx_copy; *slot = idx_next; return 0; }
    *sec = idx_copy == 0 ? 1 : 0;
    *slot = 0;
    if ((blank >> *sec) & 1u) return 0;
    if (!erase) return 1;
    if (plat_flash_erase(*sec)) return -2;
    blank |= 1u << *sec;
    return 0;
}

static void index_record(uint8_t *r, index_t *nx)
{
    rec_t h;
    nx->magic = IDX_MAGIC;
    nx->seq = IDX.seq + 1u;
    nx->crc = 0;
    pl_memset(r, 0xFF, IREC);
    pl_memcpy(r + sizeof h, nx, sizeof *nx);
    h.magic = IDX_MAGIC; h.seq = nx->seq; h.len = sizeof *nx; h.crc = crc32(nx, sizeof *nx);
    pl_memcpy(r, &h, sizeof h);
}

static void index_done(const index_t *nx, int sec, int slot)
{
    IDX = *nx;
    idx_copy = sec;
    idx_next = slot + 1;
}

static int index_commit(index_t *nx)
{
    static uint8_t r[IREC];
    int sec, slot, rc;
    bg_cancel();
    rc = index_place(1, &sec, &slot);
    if (rc) return rc;
    index_record(r, nx);
    blank &= ~(1u << sec);
    if (plat_flash_prog(sec, (uint32_t)slot * IREC + sizeof(rec_t), r + sizeof(rec_t), sizeof *nx)) return -3;
    if (plat_flash_prog(sec, (uint32_t)slot * IREC, r, sizeof(rec_t))) return -4;   /* the header last: it commits */
    index_done(nx, sec, slot);
    return 0;
}

static int sector_free(const index_t *x, int sec, int except_slot)
{
    int s, k;
    for (s = 0; s < NSLOT; s++) {
        if (s == except_slot) continue;
        for (k = 0; k < x->slot[s].nsec; k++) if (x->slot[s].sec[k] == sec) return 0;
    }
    return 1;
}

static int count_pats(void)
{
    int n, c = 0;
    for (n = 0; n < SLOTS; n++) c += pattern_has_notes(n);
    return c;
}

/* free sectors for a song of need sectors, erased ones first; 0 when there are not enough */
static int pick_sectors(int need, uint8_t *pick, int erased_only)
{
    int got = 0, sec, pass;
    for (pass = 0; pass < 2 && got < need; pass++) {
        if (pass && erased_only) break;
        for (sec = POOL0; sec < PL_NSEC && got < need; sec++) {
            int b = (int)((blank >> sec) & 1u);
            if ((pass ? !b : b) && sector_free(&IDX, sec, -1)) pick[got++] = (uint8_t)sec;
        }
    }
    return got == need;
}

static int erased_free(void)
{
    int sec, n = 0;
    for (sec = POOL0; sec < PL_NSEC; sec++) n += ((blank >> sec) & 1u) && sector_free(&IDX, sec, -1);
    return n;
}

static void slot_fill(slotinfo_t *si, int need, const uint8_t *pick, int len)
{
    int k;
    si->nsec = (uint8_t)need;
    for (k = 0; k < MAXSEC; k++) si->sec[k] = k < need ? pick[k] : 0;
    si->len = (uint16_t)len;
    si->crc = crc32(blob, (uint32_t)len);
    si->bpm = S.bpm;
    si->pats = (uint8_t)count_pats();
}

int plat_save_slot(int slot)
{
    index_t nx;
    int len, need, k;
    uint8_t pick[MAXSEC];
    bg_cancel();
    nx = IDX;
    len = store_song_encode(blob, BLOB_MAX);
    if (len < 0 || slot < 0 || slot >= NSLOT) return -1;
    need = (len + (int)SEC - 1) / (int)SEC;
    /* free sectors: in no slot, and not the old copy of this one either (it stays until the commit) */
    if (!pick_sectors(need, pick, 0)) {            /* full: the autosave gives its room to a library save */
        if (slot != 0 && IDX.slot[0].nsec) {
            index_t drop = IDX;
            drop.slot[0].nsec = 0;
            if (index_commit(&drop) == 0) return plat_save_slot(slot);
        }
        return -2;
    }
    for (k = 0; k < need; k++) {
        uint32_t n = (uint32_t)(len - k * (int)SEC);
        if (n > SEC) n = SEC;
        if (!((blank >> pick[k]) & 1u) && plat_flash_erase(pick[k])) return -3;
        blank &= ~(1u << pick[k]);
        if (plat_flash_prog(pick[k], 0, blob + k * SEC, n)) return -4;
    }
    slot_fill(&nx.slot[slot], need, pick, len);
    if (slot != 0) nx.slot[0] = nx.slot[slot];    /* the autosave is this song too: power-on brings back what was saved */
    return index_commit(&nx);
}

/* the autosave becomes library slot n (the same sectors, only the index changes): after loading a song, so the
 * next power-on opens it and not the one before */
int store_autosave_is(int slot)
{
    index_t nx = IDX;
    if (slot <= 0 || slot >= NSLOT || !IDX.slot[slot].nsec) return -1;
    if (!pl_memcmp(&IDX.slot[0], &IDX.slot[slot], sizeof IDX.slot[0])) return 0;
    bg_cancel();
    nx.slot[0] = nx.slot[slot];
    return index_commit(&nx);
}

/* ------------------------------------------------------------ background saving */

#define BG_SEGS (MAXSEC + 2)             /* a song's sectors, then the index body, then its header */

static struct {
    int on, result, len, isec, islot, user;
    int nseg, seg;
    uint32_t at;                         /* bytes written of the segment in hand */
    struct { int sec; uint32_t off, len; const uint8_t *src; } s[BG_SEGS];
    index_t nx;
    rec_t h;                             /* a settings record's header */
    uint8_t rec[IREC];
} BG;

static int xfer_hold PL_POOL;                  /* the viewer page fills the blob: no background save meanwhile */
static int usr_due PL_POOL;                    /* settings or user sounds changed while playing: not written yet */

static void bg_cancel(void)
{
    if (!BG.on) return;
    BG.on = 0;
    BG.result = -9;                      /* the sectors it touched stay as they are: free, not erased */
    if (BG.user) usr_due = 1;
    else if (BG.seg >= BG.nseg - 2 && BG.isec == idx_copy && idx_next <= BG.islot)
        idx_next = BG.islot + 1;         /* its index record was begun: the next one goes after it */
}

static void bg_seg(int sec, uint32_t off, const void *src, uint32_t len)
{
    BG.s[BG.nseg].sec = sec;
    BG.s[BG.nseg].off = off;
    BG.s[BG.nseg].src = (const uint8_t *)src;
    BG.s[BG.nseg].len = len;
    BG.nseg++;
}

static void bg_begin(void)
{
    BG.seg = 0;
    BG.at = 0;
    BG.result = 1;
    BG.on = 1;
}

/* start a save that needs no erase (0 = the autosave, 1..16 the library): 0 started, 1 not possible now
 * (no erased room), <0 error */
int store_bg_start(int slot)
{
    int len, need, sec, islot, k;
    uint8_t pick[MAXSEC];
    if (BG.on) return 1;
    if (xfer_hold) return 1;                     /* (the viewer page is filling the blob) */
    if (slot < 0 || slot >= NSLOT) return -1;
    len = store_song_encode(blob, BLOB_MAX);
    if (len < 0) return -1;
    need = (len + (int)SEC - 1) / (int)SEC;
    if (slot == 0 && erased_free() < 2 * need) return 1;   /* the autosave leaves room for a SAVE */
    if (!pick_sectors(need, pick, 1)) return 1;
    if (index_place(0, &sec, &islot)) return 1;
    BG.user = 0;
    BG.len = len;
    BG.isec = sec;
    BG.islot = islot;
    BG.nx = IDX;
    slot_fill(&BG.nx.slot[slot], need, pick, len);
    if (slot != 0) BG.nx.slot[0] = BG.nx.slot[slot];    /* (as plat_save_slot) */
    index_record(BG.rec, &BG.nx);
    BG.nseg = 0;
    for (k = 0; k < need; k++)
        bg_seg(pick[k], 0, blob + k * SEC, (uint32_t)(len - k * (int)SEC) > SEC ? SEC : (uint32_t)(len - k * (int)SEC));
    bg_seg(sec, (uint32_t)islot * IREC + sizeof(rec_t), BG.rec + sizeof(rec_t), sizeof(index_t));
    bg_seg(sec, (uint32_t)islot * IREC, BG.rec, sizeof(rec_t));      /* the header last: it commits */
    bg_begin();
    return 0;
}

static int user_sector(void) { return usr_copy == 2 ? 3 : 2; }

/* the same for settings and user sounds: 0 started, 1 not possible now, 2 nothing changed, <0 error */
int store_bg_user(void)
{
    int len, to = user_sector();
    if (BG.on) return 1;
    if (xfer_hold) return 1;
    len = store_user_encode(blob, (int)(SEC - sizeof(rec_t)));
    if (len < 0) return -1;
    BG.h.crc = crc32(blob, (uint32_t)len);
    if (usr_copy >= 0 && BG.h.crc == usr_crc && (uint32_t)len == usr_len) { usr_due = 0; return 2; }
    if (!((blank >> to) & 1u)) return 1;
    BG.h.magic = USR_MAGIC; BG.h.seq = usr_seq + 1u; BG.h.len = (uint32_t)len;
    BG.user = 1;
    BG.nseg = 0;
    bg_seg(to, sizeof(rec_t), blob, (uint32_t)len);
    bg_seg(to, 0, &BG.h, sizeof BG.h);
    bg_begin();
    usr_due = 0;                                 /* (a change from now on marks it again) */
    return 0;
}

int store_user_due(void) { return usr_due; }

/* 32 bytes: 1 still running, 0 done, <0 failed (or cancelled by another save or load) */
static int bg_step(int rt)
{
    uint32_t sec_off, n;
    int sec, rc;
    if (!BG.on) return BG.result;
    sec = BG.s[BG.seg].sec;
    sec_off = BG.s[BG.seg].off + BG.at;
    n = BG.s[BG.seg].len - BG.at;
    {
        const uint32_t lim = rt ? 32u : 256u;                  /* playing: 32 bytes, one short write between two renders; stopped: a page */
        if (n > lim - (sec_off & (lim - 1u))) n = lim - (sec_off & (lim - 1u));
    }
    blank &= ~(1u << sec);
    rc = rt ? plat_flash_prog_rt(sec, sec_off, BG.s[BG.seg].src + BG.at, n) : plat_flash_prog(sec, sec_off, BG.s[BG.seg].src + BG.at, n);
    if (rc == 1) return 1;                                 /* not now: the next frame */
    if (rc) { BG.on = 0; BG.result = -4; if (BG.user) usr_due = 1; return BG.result; }
    BG.at += n;
    if (BG.at < BG.s[BG.seg].len) return 1;
    BG.at = 0;
    if (++BG.seg < BG.nseg) return 1;
    if (BG.user) {
        usr_seq++;
        usr_copy = sec;
        usr_crc = BG.h.crc;
        usr_len = BG.h.len;
    } else {
        index_done(&BG.nx, BG.isec, BG.islot);
    }
    BG.on = 0;
    BG.result = 0;
    return 0;
}

int store_bg_step(void) { return bg_step(1); }
int store_bg_step_now(void) { return bg_step(0); }      /* stopped: the ordinary write, still a few bytes at a time */
int store_bg_busy(void) { return BG.on; }
int store_bg_progress(void)
{
    uint32_t all = 0, done = BG.at;
    int k;
    if (!BG.on) return 0;
    for (k = 0; k < BG.nseg; k++) { all += BG.s[k].len; if (k < BG.seg) done += BG.s[k].len; }
    return all ? (int)(done * 99u / all) : 0;
}

/* the viewer page's WAV export (2.0.2): the song as a save has it, in the blob, read out in pieces. An autosave
 * on its way already holds it there (the song of a moment ago); its length, else <0 */
int store_snap(void) { return BG.on && !BG.user ? BG.len : store_song_encode(blob, BLOB_MAX); }
const uint8_t *store_snap_bytes(void) { return blob; }

/* songs to and from the viewer page (2.0.2): a library slot as it lies in flash (0: empty, <0 unreadable), the
 * user sounds and settings, and the blob to write into (an upload: no autosave meanwhile) */
static int read_slot(int slot);
int store_slot_raw(int slot)
{
    int rc;
    if (slot <= 0 || slot >= NSLOT) return -1;
    if (!IDX.slot[slot].nsec) return 0;
    bg_cancel();
    rc = read_slot(slot);
    return rc ? -1 : (int)IDX.slot[slot].len;
}
int store_user_raw(void) { bg_cancel(); return store_user_encode(blob, (int)(SEC - sizeof(rec_t))); }
uint8_t *store_upload(void) { bg_cancel(); xfer_hold = 1; return blob; }
void store_upload_end(void) { xfer_hold = 0; }
int store_blob_max(void) { return BLOB_MAX; }

/* while stopped and quiet: erase one sector the next background autosave can use; 1 erased one, 0 all set */
int store_prep_step(void)
{
    int sec, other = idx_copy == 0 ? 1 : 0;
    if (BG.on) return 0;
    if (idx_copy >= 0 && !((blank >> other) & 1u)) sec = other;   /* the next index sector (the newest is in idx_copy) */
    else if (usr_copy >= 0 && !((blank >> (usr_copy == 2 ? 3 : 2)) & 1u)) sec = usr_copy == 2 ? 3 : 2;   /* the next settings record (2.2) */
    else {
        for (sec = POOL0; sec < PL_NSEC; sec++)
            if (!((blank >> sec) & 1u) && sector_free(&IDX, sec, -1)) break;
        if (sec >= PL_NSEC) return 0;
    }
    if (plat_flash_erase(sec)) return 0;
    blank |= 1u << sec;
    return 1;
}

static int read_slot(int slot)
{
    const slotinfo_t *si = &IDX.slot[slot];
    int k;
    if (slot < 0 || slot >= NSLOT || !si->nsec || si->len > BLOB_MAX) return -1;
    for (k = 0; k < si->nsec; k++) {
        uint32_t n = si->len - (uint32_t)k * SEC;
        if (n > SEC) n = SEC;
        if (plat_flash_read(si->sec[k], 0, blob + k * SEC, n)) return -2;
    }
    if (crc32(blob, si->len) != si->crc) return -3;
    return 0;
}

int plat_load_slot(int slot)
{
    int rc;
    bg_cancel();
    rc = read_slot(slot);
    if (rc) return rc;
    return store_song_decode(blob, IDX.slot[slot].len);
}

int plat_delete_slot(int slot)
{
    index_t nx = IDX;
    if (slot < 0 || slot >= NSLOT || !IDX.slot[slot].nsec) return -1;
    pl_memset(&nx.slot[slot], 0, sizeof nx.slot[slot]);
    return index_commit(&nx);
}

int plat_slot_info(int slot, int *bpm, int *pats)
{
    if (slot < 0 || slot >= NSLOT || !IDX.slot[slot].nsec) return 0;
    *bpm = IDX.slot[slot].bpm;
    *pats = IDX.slot[slot].pats;
    return 1;
}

int plat_save_user(void)
{
    int len, to = user_sector();
    uint32_t crc;
    if (Q.playing && Q.brk != BRK_FLASH) { usr_due = 1; return 0; }    /* written in the background: pl_ui.c, saves_run */
    bg_cancel();
    usr_due = 0;
    len = store_user_encode(blob, (int)(SEC - sizeof(rec_t)));
    if (len < 0) return -1;
    crc = crc32(blob, (uint32_t)len);
    if (usr_copy >= 0 && crc == usr_crc && (uint32_t)len == usr_len) return 0;   /* unchanged (2.2): no erase, no click */
    if (write_record(to, USR_MAGIC, usr_seq + 1u, blob, (uint32_t)len)) return -2;
    usr_seq++;
    usr_copy = to;
    usr_crc = crc;
    usr_len = (uint32_t)len;
    return 0;
}

/* boot: the index, the settings and user sounds, and the last session's song (0: none) */
int store_boot(void)
{
    uint32_t sa = 0, sb = 0, n;
    int oka, okb, sec;
    index_load();
    for (sec = POOL0; sec < PL_NSEC; sec++) {      /* which free sectors are erased already */
        static uint8_t r[256];
        uint32_t off;
        if (!sector_free(&IDX, sec, -1)) continue;
        for (off = 0; off < SEC; off += sizeof r)
            if (plat_flash_read(sec, off, r, sizeof r) || !is_blank(r, sizeof r)) break;
        if (off >= SEC) blank |= 1u << sec;
    }
    oka = read_record(2, USR_MAGIC, &sa, blob, SEC, &n) == 0;
    okb = read_record(3, USR_MAGIC, &sb, blob + SEC, SEC, &n) == 0;
    if (oka && (!okb || newer(sa, sb))) {
        uint32_t m;
        read_record(2, USR_MAGIC, &sa, blob, SEC, &m);
        usr_crc = crc32(blob, m); usr_len = m;
        store_user_decode(blob, (int)m);
        usr_seq = sa; usr_copy = 2;
    } else if (okb) {
        uint32_t m;
        read_record(3, USR_MAGIC, &sb, blob, SEC, &m);
        usr_crc = crc32(blob, m); usr_len = m;
        store_user_decode(blob, (int)m);
        usr_seq = sb; usr_copy = 3;
    }
    if (IDX.slot[0].nsec && plat_load_slot(0) == 0) return 1;
    return 0;
}
