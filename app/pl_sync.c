/* SPDX-License-Identifier: GPL-3.0-only
 * FM-1 sync (pl_sync.h, docs/FM1_SYNC.md). */
#include "pl_app.h"
#include "pl_port.h"
#include "pl_engine.h"
#include "pl_ui.h"
#include "pl_sync.h"

int plat_flash_read(int sector, uint32_t off, void *dst, uint32_t n);
int plat_flash_erase(int sector);
int plat_flash_prog(int sector, uint32_t off, const void *src, uint32_t n);

#define SY_BLOCKS 24
#define SY_BLOCK 4096u
#define SY_CHUNK 256u
#define SY_FORMAT 1u                     /* what the blocks hold: raised when an older firmware could not read them */
#define SY_IDLE_MS 15000u                /* a writer gone quiet this long has left */

enum { SY_IDLE, SY_ASKING, SY_NO, SY_WRITE };
static uint8_t state, wrote, restart, rendering, was_sync;
static uint16_t have;                    /* the chunks of the block coming in, a bit each */
static uint8_t have_block;
static uint32_t heard, restart_at, done_at;

int sync_writing(void) { return state == SY_WRITE; }
int sync_rendering(void) { return rendering; }

/* ------------------------------------------------------------ play once */
static uint32_t gcd_u(uint32_t a, uint32_t b) { while (b) { uint32_t t = a % b; a = b; b = t; } return a; }
static uint32_t lcm_u(uint32_t a, uint32_t b) { return a / gcd_u(a, b) * b; }

/* every track back on its step 1 (its sub-sequences too), the LFOs with a shape that repeats back at their start,
 * whole bars; at most 32 bars */
uint32_t sync_loop_ticks(int slot)
{
    const pattern_t *pat = &S.pat[slot];
    uint32_t L = 32u, T = 32u, i, s;     /* (in half 16ths) */
    for (i = 0; i < NLANE; i++) {
        const track_t *tr = &pat->t[i];
        uint32_t len = tr->len ? tr->len : STEPS, met = 1u, per;
        for (s = 0; s < len; s++) if (trk_step(tr, (int)s)->on && trk_step(tr, (int)s)->met > 1) met = lcm_u(met, (uint32_t)trk_step(tr, (int)s)->met);
        per = len * (uint32_t)trk_div(tr) * 2u / (uint32_t)trk_mul(tr) * met;
        T = lcm_u(T, per);
    }
    L = T;
    for (i = 0; i < NLFO; i++) {
        const lfo_t *l = &S.lfo[slot][i];
        if (l->tgt == LT_OFF || !l->dep || l->shape == LS_SH || l->shape == LS_DRIFT || l->shape >= LS_HIT) continue;
        L = lcm_u(L, (uint32_t)LFO_RATE[l->rate % NLRATE] * 2u);
    }
    if (L > 32u * 32u) L = T > 32u * 32u ? 32u * (uint32_t)pl_maxi(4, pattern_bars(pat)) : T;   /* (too long with the LFOs: the tracks' loop) */
    return L / 2u;
}

/* the song once through (song mode), else one loop of the pattern on screen; then the sequencer stops */
static void render_start(void)
{
    uint32_t ticks = 0;
    int i;
    seq_stop();
    if (!rendering) was_sync = SET.sync;
    SET.sync = 0;                        /* (its own tempo, whatever it follows) */
    sync_apply();
    if (S.song_on) for (i = 0; i < S.list.n; i++) ticks += (uint32_t)S.list.row[i].rep * STEPS * (uint32_t)pattern_bars(&S.pat[S.list.row[i].pat]);
    else ticks = sync_loop_ticks(Q.cur_slot);
    seq_stop_at = ticks;
    Q.queued = -1;
    Q.run_from = 0;
    Q.ev_amt = 0;
    kit_send_all();
    mix_send();
    rendering = 1;
    done_at = 0;
    seq_start();
}

/* ------------------------------------------------------------ the wire */
static int ready(void) { return !Q.playing && ui_saves_done(); }

static uint32_t head(uint8_t *m, uint8_t cmd)
{
    m[0] = 0xF0u; m[1] = 0x7Du; m[2] = 'F'; m[3] = 'Y'; m[4] = cmd;
    return 5u;
}

static uint32_t pack7(uint8_t *m, const uint8_t *b, uint32_t n)
{
    uint32_t i, o = 0, hdr = 0, k = 0;
    for (i = 0; i < n; i++) {
        if (k == 0) { hdr = o; m[o++] = 0; }
        m[hdr] |= (uint8_t)((b[i] >> 7) << k);
        m[o++] = (uint8_t)(b[i] & 127u);
        k = k == 6u ? 0u : k + 1u;
    }
    return o;
}

static uint32_t unpack7(uint8_t *b, const uint8_t *m, uint32_t n, uint32_t max)
{
    uint32_t i = 0, o = 0;
    while (i < n && o < max) {
        uint32_t hdr = m[i++], k;
        for (k = 0; k < 7u && i < n && o < max; k++) b[o++] = (uint8_t)(m[i++] | (((hdr >> k) & 1u) << 7));
    }
    return o;
}

static uint32_t sum14(const uint8_t *b, uint32_t n)
{
    uint32_t i, s = 0;
    for (i = 0; i < n; i++) s += b[i];
    return s & 0x3FFFu;
}

static void leave(void)                  /* the writer is done with us, or gone */
{
    if (wrote) restart = 1;              /* (some of the data is new: start over on it) */
    else { store_upload_end(); state = SY_IDLE; }
}

/* a whole block in the upload buffer: into flash. A blank one is left erased */
static int commit(int blk)
{
    const uint8_t *b = store_upload();
    uint32_t i;
    wrote = 1;
    if (plat_flash_erase(blk)) return 0;
    for (i = 0; i < SY_BLOCK && b[i] == 0xFFu; i++) { }
    if (i < SY_BLOCK && plat_flash_prog(blk, 0, b, SY_BLOCK)) return 0;
    return 1;
}

void sync_answer(int yes)
{
    if (state != SY_ASKING) return;
    if (!yes) { state = SY_NO; return; }
    seq_stop();
    (void)store_upload();                /* (the buffer is ours: no autosave meanwhile) */
    state = SY_WRITE;
    wrote = 0;
    have = 0;
    heard = 0;
}

int sync_frame(const uint8_t *p, uint32_t n, uint8_t *m, uint32_t max, uint32_t ms)
{
    uint8_t raw[SY_CHUNK];
    uint32_t o, i, blk, ck;
    if (n < 4u || p[0] != 0x7Du || p[1] != 'F' || p[2] != 'Y') return -1;
    if (max < 320u) return 0;
    heard = ms;
    switch (p[3]) {
    case 0x01: {                         /* who are you */
        static const char ID[] = "dreamloop";
        const char *v = plat_version();
        o = head(m, 0x02);
        m[o++] = 1u;                     /* (the protocol) */
        m[o++] = SY_FORMAT;
        m[o++] = SY_BLOCKS;
        m[o++] = 7u;                     /* read, write, render */
        m[o++] = (uint8_t)ready();
        for (i = 0; i < sizeof ID; i++) m[o++] = (uint8_t)ID[i];
        while (*v && o + 2u < 200u) m[o++] = (uint8_t)(*v++ & 127);
        m[o++] = 0u;
        break;
    }
    case 0x03:                           /* read a chunk: block, chunk */
        if (n != 6u) return 0;
        blk = p[4]; ck = p[5];
        o = head(m, 0x04);
        m[o++] = (uint8_t)blk; m[o++] = (uint8_t)ck;
        if (blk >= SY_BLOCKS || ck >= SY_BLOCK / SY_CHUNK) m[o++] = 2u;
        else if (state != SY_WRITE && !ready()) m[o++] = 1u;          /* busy: playing, or a save on its way */
        else if (plat_flash_read((int)blk, ck * SY_CHUNK, raw, SY_CHUNK)) m[o++] = 2u;
        else {
            uint32_t s = sum14(raw, SY_CHUNK);
            m[o++] = 0u;
            o += pack7(m + o, raw, SY_CHUNK);
            m[o++] = (uint8_t)(s & 127u); m[o++] = (uint8_t)(s >> 7);
        }
        break;
    case 0x05:                           /* may I replace your saved data: format. 0 no, 1 yes, 2 asking */
        if (n != 5u) return 0;
        o = head(m, 0x06);
        if (p[4] != SY_FORMAT) m[o++] = 0u;
        else if (state == SY_WRITE) m[o++] = 1u;
        else if (state == SY_ASKING) m[o++] = 2u;
        else if (state == SY_NO) { m[o++] = 0u; state = SY_IDLE; }
        else if (ready() && ui_xfer_ask(3, 0)) { state = SY_ASKING; m[o++] = 2u; }
        else m[o++] = 0u;
        break;
    case 0x07: {                         /* a chunk to write: block, chunk, packed, sum */
        const uint32_t packed = SY_CHUNK + (SY_CHUNK + 6u) / 7u;
        int ok = 0;
        if (n != 6u + packed + 2u) return 0;
        blk = p[4]; ck = p[5];
        if (state == SY_WRITE && blk < SY_BLOCKS && ck < SY_BLOCK / SY_CHUNK &&
            unpack7(raw, p + 6, packed, SY_CHUNK) == SY_CHUNK &&
            sum14(raw, SY_CHUNK) == (uint32_t)(p[6u + packed] | (p[7u + packed] << 7))) {
            uint8_t *b = store_upload();
            if (blk != have_block) { have_block = (uint8_t)blk; have = 0; }
            pl_memcpy(b + ck * SY_CHUNK, raw, SY_CHUNK);
            have |= (uint16_t)(1u << ck);
            ok = 1;
            if (ck == SY_BLOCK / SY_CHUNK - 1u) {
                ok = have == 0xFFFFu && commit((int)blk);
                have = 0;
            }
        }
        o = head(m, 0x08);
        m[o++] = (uint8_t)blk; m[o++] = (uint8_t)ck; m[o++] = (uint8_t)ok;
        break;
    }
    case 0x09:                           /* that was all: restart on the new data */
    case 0x0B:                           /* never mind */
        o = head(m, p[3] == 0x09 ? 0x0A : 0x0C);
        m[o++] = (uint8_t)(state == SY_WRITE);
        if (state == SY_WRITE) leave();
        else state = SY_IDLE;
        restart_at = ms;
        break;
    case 0x20:                           /* play once, for a recording (no answer: a host watches the PLAY lamp) */
        if (state == SY_IDLE) render_start();
        return 0;
    default:
        return 0;
    }
    m[o++] = 0xF7u;
    return (int)o;
}

int sync_tick(uint32_t ms)
{
    if (state == SY_WRITE) {
        if (!heard) heard = ms;
        if (ms - heard > SY_IDLE_MS) leave(), restart_at = ms;
    }
    if (rendering && !Q.playing) {       /* over: the lamps and the clock as before, a little later */
        if (!done_at) done_at = ms | 1u;
        else if (ms - done_at > 2000u) {
            rendering = 0;
            seq_stop_at = 0;
            SET.sync = was_sync;
            sync_apply();
        }
    }
    return restart && ms - restart_at > 300u;     /* (the answer goes out first) */
}
