/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM host simulator: runs the app exactly as the FM-1 does (60 UI frames a second, the
 * audio rendered in 128-frame halves between them), driven by a script, and writes screenshots
 * (PPM + the LEDs), a WAV of the output and the flash image.
 *   sim SCRIPT [OUTDIR]
 * Script lines:  wait MS | down CTRL | up CTRL | tap CTRL [MS] | turn ENC CLICKS | pot 0..1023 |
 *                shot NAME | wav FILE|off | flash load|save FILE | echo TEXT | stat | tmix | songmode | note ST N V
 * CTRL: PLAY REC FX SCL ENV LFO EDIT GLO HOME SAVE ARP SEQ OCT- OCT+ | w1..w16 (white keys) |
 *       K S H P S1 S2 S3 S4 MUTE CLEAR UNDO (black keys);  ENC: SELECT ALGO PRESETS K1 K2 K3 K4 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "../app/pl_platform.h"
#include "../app/pl_ui.h"
#include "../app/pl_gfx.h"
#include "../firmware/playloop/fm1_mirror.h"
#include "../app/pl_sync.h"
#include "../app/pl_hort.h"
#include "../app/pl_lxr.h"
#include <math.h>

#define SR 44100
#define NSEC 24
static uint8_t flash[NSEC][4096];
static int palette, invert;
static int erases, rt_writes, play_erases;
static uint8_t scratch[16384];
int store_song_encode(uint8_t *buf, int cap);

int plat_flash_read(int s, uint32_t off, void *d, uint32_t n)
{
    if (s < 0 || s >= NSEC || off + n > 4096) return -1;
    memcpy(d, &flash[s][off], n);
    return 0;
}
int plat_flash_erase(int s)
{
    if (s < 0 || s >= NSEC) return -1;
    memset(flash[s], 0xFF, 4096);
    erases++;
    if (Q.playing && Q.brk != BRK_FLASH) play_erases++;
    return 0;
}
int plat_flash_prog(int s, uint32_t off, const void *src, uint32_t n)
{
    uint32_t i;
    if (s < 0 || s >= NSEC || off + n > 4096) return -1;
    for (i = 0; i < n; i++) flash[s][off + i] &= ((const uint8_t *)src)[i];   /* NOR: only 1 -> 0 */
    return 0;
}
static int rt_busy;                      /* "rtbusy 1": no write while the audio runs, as while a computer records */
int plat_flash_prog_rt(int s, uint32_t off, const void *src, uint32_t n)
{
    if (rt_busy) return 1;
    rt_writes++;
    return plat_flash_prog(s, off, src, n);
}
uint32_t plat_ticks(void) { return 0; }
static int sim_run(void (*fn)(uint32_t), uint32_t arg) { fn(arg); return 1; }
static int sim_wait(void) { return 0; }
void plat_uboot(void) { printf("[uboot requested]\n"); }
const char *plat_version(void) { return "PLAYLOOP FM 2.1.1 (SIM)"; }
void plat_set_palette(int idx, int inv) { palette = idx; invert = inv; }
void plat_set_leds_level(int lv) { (void)lv; }
/* the Launchpad (SETUP > USB GRID): connected at once; programmer mode and RGB SysEx land in lp[] (as Tapform FM) */
static int grid_want, lp_prog_seen, sim_model, sim_cols;
static uint8_t mono_lv[16][8];                /* a monome grid's levels (model 4), x, y */
static int mono_sent;

static uint32_t lp[100];
void plat_set_usb_only(int on) { grid_want = on == 3; if (!grid_want) lp_prog_seen = 0; }
int plat_grid_cols(void) { return sim_model == 4 ? sim_cols : 0; }
int plat_grid_state(void) { return grid_want ? 2 : 0; }
int plat_grid_room(void) { return grid_want ? 56 : 0; }
const char *plat_grid_why(void) { return ""; }
int plat_grid_model(void) { return sim_model; }
const char *plat_grid_detail(void) { return grid_want ? "connected" : "off"; }
void plat_grid_send(const uint8_t *m, int n)
{
    int i;
    if (sim_model == 4) {                      /* a monome grid: level sets only (0x18 x y level) */
        if (n != 4 || m[0] != 0x18 || m[1] >= sim_cols || m[2] > 7 || m[3] > 15) { printf("bad monome word %02x n=%d\n", m[0], n); exit(1); }
        mono_lv[m[1]][m[2]] = m[3];
        mono_sent++;
        return;
    }
    if (n == 9 && m[0] == 0xF0 && m[5] == 0x0D && m[6] == 0x0E && m[7] == 1) { lp_prog_seen = 1; memset(lp, 0, sizeof lp); return; }
    if (n >= 8 && m[0] == 0xF0 && m[6] == 0x03) {
        for (i = 7; i + 5 < n; i += 5) {
            if (m[i] != 3 || m[i + 1] >= 100) { printf("bad LED entry\n"); exit(1); }
            lp[m[i + 1]] = (uint32_t)m[i + 2] << 16 | (uint32_t)m[i + 3] << 8 | m[i + 4];
        }
        if (m[n - 1] != 0xF7) { printf("bad SysEx end\n"); exit(1); }
        for (i = 1; i < n - 1; i++) if (m[i] & 0x80) { printf("SysEx byte >= 0x80\n"); exit(1); }
    }
}
/* the Launchpad as it lights: the top row, 8 x 8 pads and the right column, 24 px a pad */
static void lpshot(const char *dir, const char *name)
{
    char path[256];
    FILE *f;
    int x, y;
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6\n216 216\n255\n");
    for (y = 0; y < 216; y++)
        for (x = 0; x < 216; x++) {
            int c = x / 24, r = y / 24, note = (9 - r) * 10 + c + 1;
            unsigned char p[3] = {20, 20, 23};
            if (x % 24 >= 2 && x % 24 < 22 && y % 24 >= 2 && y % 24 < 22 && !(r == 0 && c == 8)) {
                uint32_t v = lp[note];
                p[0] = (unsigned char)(40 + ((v >> 16) & 127) * 215 / 127);
                p[1] = (unsigned char)(40 + ((v >> 8) & 127) * 215 / 127);
                p[2] = (unsigned char)(40 + (v & 127) * 215 / 127);
            }
            fwrite(p, 1, 3, f);
        }
    fclose(f);
}
void plat_set_screen_safe(int safe) { (void)safe; }
void plat_audio_stats(uint32_t *late, uint32_t *after_flash) { *late = 0; *after_flash = 0; }

/* MIDI clock out (plat_midi_rt): counted; an outside clock in (xclock BPM [bt | jit MS]; xdrop N loses ticks): ideal ticks, handed to
 * seq_clock_in each frame with their exact time (USB: the FM-1 stamps them) or the frame's (bt: as Bluetooth
 * bursts deliver them); xstart / xstop; xcheck: each step against the outside tick it belongs to */
static int rt_f8, rt_fa, rt_fc;
void plat_midi_rt(uint8_t st) { if (st == 0xF8) rt_f8++; else if (st == 0xFA) rt_fa++; else if (st == 0xFC) rt_fc++; }
static double x_bpm, x_next;              /* samples */
static int x_bt, x_run;
static double x_jit;                      /* xclock BPM jit MS: each tick stamped up to MS late (uniform) */
static unsigned x_rng = 1u;
static int x_drop;                         /* xdrop N: the next N ticks are lost (an overrun) */
static long x_n;
static double x_at[1 << 15];
static long st_n, st_chk;
static double st_at[1 << 15];
static long st_k[1 << 15];                  /* each step's number (tick_count): a restart may jump to a bar line */
static int st_head = -1;
static uint32_t st_tc;

static int sim_bt, sim_bt_on;            /* bt 1: as the Bluetooth build (linked at once when on) */
int plat_bt_avail(void) { return sim_bt; }
void plat_bt_enable(int on) { sim_bt_on = on && sim_bt; }
int plat_bt_state(void) { return sim_bt_on ? 4 : 0; }
const char *plat_bt_peer(void) { return sim_bt_on ? "FOMAJAM 1A2B" : ""; }

int sim_hp = 0;
static int stems_watch;
static float stem_pk[4];
int plat_headphones(void) { return sim_hp; }

static pl_input_t in;
static uint32_t ms;
static FILE *wavf;
static long wav_frames;
static char outdir[256] = ".";

static void wav_begin(const char *fn)
{
    char p[512];
    snprintf(p, sizeof p, "%s/%s", outdir, fn);
    wavf = fopen(p, "wb");
    if (!wavf) { fprintf(stderr, "cannot write %s\n", p); return; }
    fwrite("RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x02\0\x44\xac\0\0\x10\xb1\x02\0\x04\0\x10\0data\0\0\0\0", 1, 44, wavf);
    wav_frames = 0;
}
static void wav_end(void)
{
    uint32_t v;
    if (!wavf) return;
    v = (uint32_t)(36 + wav_frames * 4); fseek(wavf, 4, SEEK_SET); fwrite(&v, 4, 1, wavf);
    v = (uint32_t)(wav_frames * 4); fseek(wavf, 40, SEEK_SET); fwrite(&v, 4, 1, wavf);
    fclose(wavf);
    wavf = 0;
}

static mir_fingers_t fingers;              /* a finger on the mirrored screen (touch X Y, touch -), as the FM-1 takes it */
static int touch_up;
static void touch(int x, int y)
{
    uint8_t m[9] = {0x7D, 'F', 'T', 1, 0, (uint8_t)(x & 127), (uint8_t)(x >> 7), (uint8_t)(y & 127), (uint8_t)(y >> 7)};
    if (x < 0) m[3] = 0;
    touch_up += mir_fingers_update(&fingers, m, ui_touch_keys);
}
static double audio_acc;
static float peak;
int seq_locate_check(int max, int *first);

static void run_ms(uint32_t dt)
{
    uint32_t end = ms + dt;
    while (ms < end) {
        float L[128], R[128];
        int i;
        /* audio for one ~16.7 ms frame, in halves of 128 as the I2S takes them */
        audio_acc += SR / 60.0;
        while (audio_acc >= 128.0) {
            audio_acc -= 128.0;
            pl_app_audio(L, R, 128);
            if (stems_watch) {                    /* the stems' peaks (STEMS), and the sum against the bus */
                int c, j;
                for (c = 0; c < 4; c++) for (j = 0; j < 128; j++) {
                    float v = eng_stem(c)[j]; if (v < 0) v = -v;
                    if (v > stem_pk[c]) stem_pk[c] = v;
                }
            }
            for (i = 0; i < 128; i++) {
                if (L[i] > peak) peak = L[i];
                if (-L[i] > peak) peak = -L[i];
                if (wavf) {
                    int16_t s[2] = {(int16_t)(L[i] * 32767.0f), (int16_t)(R[i] * 32767.0f)};
                    fwrite(s, 2, 2, wavf);
                    wav_frames++;
                }
            }
        }
        ms += 17;
        if (x_bpm > 0.0) {                       /* the outside clock's ticks of this frame */
            double now = (double)eng_now();
            while (x_next <= now) {
                if (x_run) x_at[x_n++ & 32767] = x_next;
                if (x_drop > 0) x_drop--; else { double j = 0.0; if (x_jit > 0.0) { x_rng = x_rng * 1103515245u + 12345u; j = (double)((x_rng >> 8) & 0xFFFF) / 65536.0 * x_jit * SR / 1000.0; }
                  seq_clock_in(0xF8, x_bt ? (uint32_t)now : (uint32_t)(x_next + j)); }
                x_next += SR * 60.0 / x_bpm / 24.0;
            }
        }
        if (Q.playing && Q.tick_count != st_tc) {   /* the steps scheduled since: their times */
            long pend = (long)((Q.ring_head - st_head) & 15), j = 0;
            while (st_head != Q.ring_head) {
                st_head = (st_head + 1) & 15;
                st_k[st_n & 32767] = (long)Q.tick_count - pend + j++;
                st_at[st_n++ & 32767] = (double)Q.ring_t[st_head];
            }
        }
        st_tc = Q.tick_count;
        {
            pl_input_t v = in;
            v.keys |= mir_fingers_keys(&fingers);
            if (touch_up) ui_touch_bend(touch_up);
            touch_up = 0;
            pl_app_frame(&v, ms);
            {
                static int told;
                if (sync_tick(ms) && !told) { told = 1; printf("[restart on the new data]\n"); }
            }
        }
        memset(in.enc, 0, sizeof in.enc);
    }
}

/* FM-1 sync, as a computer speaks it (app/pl_sync.c): syncid; syncdump FILE (the 24 blocks as they are); syncask (answer
 * on the screen with tap ENV); syncload FILE (the same 24 blocks back); syncplay (once through, for a recording) */
static int sync_ask(const uint8_t *body, uint32_t n, uint8_t *reply, uint32_t now)
{
    return sync_frame(body, n, reply, 700u, now);
}
static void sync_cmd(const char *cmd, const char *file, uint32_t now)
{
    static uint8_t image[NSEC * 4096];
    uint8_t q[360] = {0x7D, 'F', 'Y', 0}, r[700], raw[256];
    int n, blk, ck, k;
    if (!strcmp(cmd, "syncid")) {
        q[3] = 1;
        n = sync_ask(q, 4, r, now);
        if (n > 12) printf("syncid: protocol %d format %d blocks %d ready %d %s / %s\n", r[5], r[6], r[7], r[9], (char *)r + 10, (char *)r + 20);
        else printf("syncid: no answer\n");
    } else if (!strcmp(cmd, "syncplay")) {
        q[3] = 0x20;
        sync_ask(q, 4, r, now);
        printf("syncplay: playing %d, stops at %u\n", Q.playing, (unsigned)seq_stop_at);
    } else if (!strcmp(cmd, "syncask")) {
        q[3] = 5; q[4] = 1;
        n = sync_ask(q, 5, r, now);
        printf("syncask: %d\n", n > 5 ? r[5] : -1);
    } else if (!strcmp(cmd, "syncdump")) {
        FILE *f;
        for (blk = 0; blk < NSEC; blk++)
            for (ck = 0; ck < 16; ck++) {
                uint32_t sum = 0;
                q[3] = 3; q[4] = (uint8_t)blk; q[5] = (uint8_t)ck;
                n = sync_ask(q, 6, r, now);
                if (n < 9 || r[7] != 0) { printf("syncdump: block %d chunk %d refused %d\n", blk, ck, n > 7 ? r[7] : -1); return; }
                mir_unpack7(raw, r + 8, (uint32_t)n - 11u, 256u);
                for (k = 0; k < 256; k++) sum += raw[k];
                if ((sum & 0x3FFFu) != (uint32_t)(r[n - 3] | r[n - 2] << 7)) { printf("syncdump: bad sum\n"); return; }
                memcpy(image + blk * 4096 + ck * 256, raw, 256);
            }
        f = fopen(file, "wb");
        if (f) { fwrite(image, 1, sizeof image, f); fclose(f); }
        printf("syncdump: %d bytes\n", (int)sizeof image);
    } else {
        FILE *f = fopen(file, "rb");
        if (!f || fread(image, 1, sizeof image, f) != sizeof image) { printf("syncload: cannot read %s\n", file); if (f) fclose(f); return; }
        fclose(f);
        for (blk = 0; blk < NSEC; blk++)
            for (ck = 0; ck < 16; ck++) {
                uint32_t sum = 0, o;
                q[3] = 7; q[4] = (uint8_t)blk; q[5] = (uint8_t)ck;
                for (k = 0; k < 256; k++) sum += image[blk * 4096 + ck * 256 + k];
                o = 6u + mir_pack7(q + 6, image + blk * 4096 + ck * 256, 256u);
                q[o++] = (uint8_t)(sum & 127u); q[o++] = (uint8_t)((sum >> 7) & 127u);
                n = sync_ask(q, o, r, now);
                if (n < 9 || !r[7]) { printf("syncload: block %d chunk %d not taken\n", blk, ck); return; }
            }
        q[3] = 9;
        n = sync_ask(q, 4, r, now);
        printf("syncload: done %d\n", n > 5 ? r[5] : -1);
    }
}

/* the notes as they fire (seq_trigger): hitlog N prints the next N */
static int hit_log;
static void print_locks(void)
{
    int i;
    printf("locks p%d:", Q.cur_slot + 1);
    for (i = 0; i < NLOCK; i++) {
        const plock_t *l = &S.pat[Q.cur_slot].lk[i];
        const int at = lk_at(Q.cur_slot, i);
        if (at) printf(" %d.%d:%d=%d", (at - 1) / MAXSTEPS, (at - 1) % MAXSTEPS + 1, l->tgt, l->val);
    }
    printf("\n");
}

void sim_hit(int ch, uint32_t when, float vol, float pit, float pan, float xfm, float morph)
{
    if (hit_log <= 0) return;
    hit_log--;
    printf("%7.1f ms ", (double)when * 1000.0 / SR);
    static const char *const LN[] = {"B", "S", "M", "D-K", "D-S", "D-H", "D-P"};
    printf("hit %s vol %.2f pit %+.0f pan %+.2f fm %.2f morph %.2f\n", LN[ch % 7], (double)vol, (double)pit, (double)pan, (double)xfm, (double)morph);
}

static void shot(const char *name)
{
    char p[512];
    FILE *f;
    int x, y, i;
    uint16_t ink = PL_PALETTES[palette][invert], paper = PL_PALETTES[palette][!invert];
    snprintf(p, sizeof p, "%s/%s.ppm", outdir, name);
    f = fopen(p, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", p); return; }
    fprintf(f, "P6\n240 240\n255\n");
    for (y = 0; y < 240; y++)
        for (x = 0; x < 240; x++) {
            int bit = (g_fb[y * GSTRIDE + (x >> 3)] >> (7 - (x & 7))) & 1;
            uint16_t c = bit ? ink : paper;
            uint8_t rgb[3] = {(uint8_t)(((c >> 11) & 31) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)};
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
    snprintf(p, sizeof p, "%s/%s.leds", outdir, name);
    f = fopen(p, "w");
    if (!f) return;
    for (i = 0; i < NLEDS; i++) fprintf(f, "%d ", pl_leds[i]);
    fprintf(f, "\n%u %u\n", in.buttons, in.keys);
    fclose(f);
}

static const char *const BTN[NBTN] = {"FX", "SCL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC", "OCT-", "OCT+"};
static const char *const BLK[NBK] = {"K", "S", "H", "P", "S1", "S2", "S3", "S4", "MUTE", "CLEAR", "UNDO"};
static const char *const ENC[NENC] = {"SELECT", "ALGO", "PRESETS", "K1", "K2", "K3", "K4"};

static int ctrl(const char *n, int *is_key)   /* bit index; *is_key 1 = note key */
{
    int i;
    for (i = 0; i < NBTN; i++) if (!strcmp(n, BTN[i])) { *is_key = 0; return i; }
    for (i = 0; i < NBK; i++) if (!strcmp(n, BLK[i])) { *is_key = 1; return BLACK_KEY[i]; }
    if (n[0] == 'w') { i = atoi(n + 1); if (i >= 1 && i <= 16) { *is_key = 1; return WHITE_KEY[i - 1]; } }
    fprintf(stderr, "unknown control %s\n", n);
    exit(2);
}

static void set(const char *n, int down)
{
    int k, b = ctrl(n, &k);
    uint32_t *m = k ? &in.keys : &in.buttons;
    if (down) *m |= 1u << b; else *m &= ~(1u << b);
}

/* modelwalk: with a track's Edit page open, turns VOICE and then MODEL a click at a time, up through every list and
 * back down: each engine must be reached in order, shown by its own name, its bar at its place; exits 1 if not */
static void click(int knob, int d) { in.enc[knob] = (int16_t)d; run_ms(120); }
static void modelwalk(void)
{
    static const int NTYPE[HORT_NCAT + 1] = {16, 13, 9, 24, 1, LXR_NKIND};
    const int drum = Q.cur == TRK_PERC;           /* (WAVE is for B S M: the drums' VOICE goes from plaits to lxr) */
    int v, i, k, bad = 0, total = 0;
    printf("modelwalk on %s\n", drum ? "a drum" : "a tonal track");
    for (v = 0; v <= HORT_NCAT; v++) {           /* ANALOG TRX EFM PLAITS WAVE (engines), LXR (types) */
        char voice[24], name[24], seen[32][24];
        int n = NTYPE[v], snd, bip;
        if (drum && v == HCAT_WAVE) continue;
        for (k = 0; k < 12; k++) click(E_K1, -1);
        for (k = 0; k < 4 + v - (drum && v > HCAT_WAVE); k++) click(E_K1, 1);
        for (k = 0; k < 30; k++) click(E_K2, -1);
        snd = CH[Q.cur].last.snd & 3;
        lab_text(Q.cur, snd, 0, voice, sizeof voice);
        printf("%-7s %2d:", voice, n);
        for (i = 0; i < 2 * n - 1; i++) {
            int at = i < n ? i : 2 * n - 2 - i;  /* up, then down again */
            float frac;
            snd = CH[Q.cur].last.snd & 3;
            lab_text(Q.cur, snd, 1, name, sizeof name);
            frac = lab_frac(Q.cur, snd, 1, &bip);
            if (v < HORT_NCAT && lab_model(KIT(Q.cur, snd).p) != hort_cat_model(v, at)) { printf(" [place %d: wrong engine %s]", at, name); bad++; }
            if (fabs((double)frac - (double)at / (n - 1)) > 0.001) { printf(" [%s: bar %.2f, not %.2f]", name, (double)frac, (double)at / (n - 1)); bad++; }
            if (i < n) {
                for (k = 0; k < i; k++) if (!strcmp(seen[k], name)) { printf(" [%s twice]", name); bad++; }
                snprintf(seen[i], sizeof seen[i], "%s", name);
                printf(" %s", name);
                total++;
            } else if (strcmp(seen[at], name)) { printf(" [down: %s where %s was]", name, seen[at]); bad++; }
            click(E_K2, i < n - 1 ? 1 : -1);
        }
        printf("\n");
    }
    printf("modelwalk: %d reached, %d problems\n", total, bad);
    if (bad) exit(1);
}

/* presetwalk: the preset knob a click at a time from the first factory sound all the way round the list: it must come
 * back to the start, no sound met twice on the way (one name and voice: what the list tells sounds apart by); exits 1 if not */
static void presetwalk(int expect)
{
    static char seen[2048][NAME_N + 4];
    char at[NAME_N + 4];
    int n = 0, k, snd = CH[Q.cur].last.snd & 3, bad = 0, lxr = 0;
    KIT(Q.cur, snd) = lab_factory(0);
    do {
        snprintf(seen[n], sizeof seen[n], "%s/%d", KIT(Q.cur, snd).name, (int)(KIT(Q.cur, snd).p[0] + 0.5f));
        lxr += (int)(KIT(Q.cur, snd).p[0] + 0.5f) == PL_LXR;
        n++;
        in.enc[E_PRESETS] = 1;
        run_ms(20);
        snprintf(at, sizeof at, "%s/%d", KIT(Q.cur, snd).name, (int)(KIT(Q.cur, snd).p[0] + 0.5f));
        for (k = 1; k < n; k++) if (!strcmp(seen[k], at)) { printf("[%s again after %d] ", seen[k], n); bad = 1; break; }
    } while (!bad && n < 2047 && strcmp(at, seen[0]));
    printf("presetwalk: %d sounds, %d of them LXR, %s\n", n, lxr, !bad && lxr == expect ? "ok" : "WRONG");
    if (bad || lxr != expect) exit(1);
}


#include <time.h>
/* costall: the DSP cost of every factory and LXR preset on its own (percent of real time on this machine), tab separated */
static double cost_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static float cost_l[44100 * 3 + 128], cost_r[44100 * 3 + 128];
static sound_t cost_kit[ENG_NBANK][ENG_NCH][ENG_NSND];
static double cost_run(const sound_t *snd, int ch)
{
    int o, rep;
    double best = 1e9;
    memset(cost_kit, 0, sizeof cost_kit);
    if (snd) cost_kit[0][ch][0] = *snd;
    eng_init(44100);
    eng_set_kit_source(cost_kit, sizeof(sound_t), (int)offsetof(sound_t, p));
    eng_set_mix(1.0f, 0.0f, 0.0f, 0.0f); eng_set_tempo(120.0f); eng_set_master(1.0f);
    for (rep = 0; rep < 3; rep++) {
        const double t0 = cost_now();
        double c;
        for (o = 0; o < 44100 * 3; o += 64) {
            if (snd && o % 11008 == 0) eng_trigger(ch, 0, eng_now() + 8, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f, 0);
            eng_render(cost_l + o, cost_r + o, 64);
        }
        c = (cost_now() - t0) / 3.0 * 100.0;
        if (c < best) best = c;
    }
    return best;
}
static void costall(void)
{
    const int n = LAB_NF + lxr_preset_count();
    double base[ENG_NCH];
    int i;
    for (i = 0; i < ENG_NCH; i++) base[i] = cost_run(0, i);
    for (i = 0; i < n; i++) {
        sound_t s;
        uint8_t set[LXR_NPARAM];
        int lk, j;
        if (i >= LAB_NF) {                       /* an LXR kit drum: its kind is the voice (bass drum, snare, cymbal, hat, open hat) */
            memset(&s, 0, sizeof s);
            lxr_preset(i - LAB_NF, &lk, set);
            s.p[0] = (float)PL_LXR; s.p[1] = (float)lk;
            for (j = 0; j < LXR_NPARAM; j++) lxr_put(s.p, j, set[j]);
            s.p[17] = 1.0f;
            lxr_preset_name(i - LAB_NF, s.name, NAME_N);
            printf("COST\t%d\t%d\t%d\t%s\t%.4f\n", i, 6, 100 + lk, s.name, cost_run(&s, 3) - base[3]);
            continue;
        }
        s = lab_factory(i);
        {
        const int ch = 0, kind = lab_engine(s.p) ? 4 : lab_synth(s.p) ? 3 : (int)(s.p[0] + 0.5f);
        printf("COST\t%d\t%d\t%d\t%s\t%.4f\n", i, kind, lab_engine(s.p) ? lab_model(s.p) : -1, s.name, cost_run(&s, ch) - base[ch]);
        }
    }
    for (i = 0; i < HORT_NMODEL; i++) {          /* every model on its own, a plain sustained sound on lane 0 */
        sound_t s;
        memset(&s, 0, sizeof s);
        s.p[0] = 4.0f; s.p[1] = (float)i; s.p[17] = 1.0f;
        s.x[X_SUS] = 127; s.x[X_REL] = 40;
        if (i >= 14 && i <= 20) continue;
        printf("MODEL\t%d\t%s\t%s\t%.4f\n", i, hort_name(i), hort_cat_name(hort_cat(i)), cost_run(&s, 0) - base[0]);
    }
    for (i = 0; i < 7; i++) printf("BASE\t%d\t%.4f\n", i, base[i]);
}


static void costwave(void)
{
    static const struct { const char *n; int o2, sub, xm, uni, morph, pw, shape; } V[] = {
        {"1 osc: osc 1 only", 0, 0, 0, 0, 0, 64, 0},
        {"1 osc + MORPH 50%", 0, 0, 0, 0, 64, 64, 0},
        {"1 osc + PW (saw to pulse)", 0, 0, 0, 0, 64, 20, 0},
        {"1 osc + SUB", 0, 80, 0, 0, 0, 64, 0},
        {"2 oscs: osc 1 + osc 2 (saw)", 90, 0, 0, 0, 0, 64, 64},
        {"2 oscs + FM (XMOD)", 90, 0, 80, 0, 0, 64, 0},
        {"2 oscs + sync", 90, 0, -80, 0, 0, 64, 127},
        {"3 oscs: osc 1 + 2 unison copies", 0, 0, 0, 90, 0, 64, 0},
        {"3 oscs: osc 1 + osc 2 + unison", 90, 0, 0, 90, 0, 64, 64},
        {"everything: osc 2, FM, unison, sub, PW, MORPH", 90, 80, 80, 90, 64, 20, 64},
    };
    double base = cost_run(0, 0);
    unsigned i;
    for (i = 0; i < sizeof V / sizeof V[0]; i++) {
        sound_t s;
        memset(&s, 0, sizeof s);
        s.p[0] = 4.0f; s.p[1] = (float)HORT_WTAB; s.p[17] = 1.0f;
        /* the knobs are p[2 + i]: TUNE DECAY WAVE MORPH PW O2 O2SHP SUB XMOD O2TUN DETUNE UNISON */
        s.p[3] = 127; s.p[4] = 20; s.p[5] = (float)V[i].morph; s.p[6] = (float)V[i].pw; s.p[7] = (float)V[i].o2; s.p[8] = (float)V[i].shape;
        s.p[9] = (float)V[i].sub; s.p[10] = (float)V[i].xm; s.p[11] = 7; s.p[12] = 20; s.p[13] = (float)V[i].uni;
        s.x[X_SUS] = 127; s.x[X_REL] = 40;
        printf("WAVE\t%s\t%.4f\n", V[i].n, cost_run(&s, 0) - base);
    }
}

int main(int argc, char **argv)
{
    FILE *sf;
    char line[256];
    if (argc < 2) { fprintf(stderr, "usage: sim SCRIPT [OUTDIR]\n"); return 1; }
    if (argc > 2) snprintf(outdir, sizeof outdir, "%s", argv[2]);
    memset(flash, 0xFF, sizeof flash);
    mkdir(outdir, 0755);
    mkdir("out", 0755);       /* the scripts keep flash images there */
    sf = fopen(argv[1], "r");
    if (!sf) { perror(argv[1]); return 1; }
    in.master = 800;
    ms = 1000;
    {   /* a flash image given first ('flash load' before anything else) */
        long pos = ftell(sf);
        if (fgets(line, sizeof line, sf) && !strncmp(line, "flash load ", 11)) {
            FILE *ff;
            line[strcspn(line, "\r\n")] = 0;
            ff = fopen(line + 11, "rb");
            if (ff) { fread(flash, 1, sizeof flash, ff); fclose(ff); }
        } else {
            fseek(sf, pos, SEEK_SET);
        }
    }
    pl_app_init(SR, ms);
    while (fgets(line, sizeof line, sf)) {
        char cmd[32], a[64], b[64], arg3[64], arg4[64];
        int n;
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        a[0] = b[0] = arg3[0] = arg4[0] = 0;
        n = sscanf(line, "%31s %63s %63s %63s %63s", cmd, a, b, arg3, arg4);
        if (n < 1) continue;
        if (!strcmp(cmd, "wait")) run_ms((uint32_t)atoi(a));
        else if (!strcmp(cmd, "stall")) eng_skip((uint32_t)((double)atoi(a) * SR / 1000.0));   /* stall MS: the engine ran that long without rendering (the clock moves on) */
        else if (!strcmp(cmd, "tickpos")) printf("tick %u at sample %u (step %.3f s)\n", (unsigned)Q.tick_count, (unsigned)eng_now(), seq_step_samples() / SR);
        else if (!strcmp(cmd, "down")) { set(a, 1); run_ms(17); }
        else if (!strcmp(cmd, "up")) { set(a, 0); run_ms(17); }
        else if (!strcmp(cmd, "tap")) { set(a, 1); run_ms(n > 2 ? (uint32_t)atoi(b) : 80); set(a, 0); run_ms(34); }
        else if (!strcmp(cmd, "turn")) {
            int i, c = atoi(b);
            for (i = 0; i < NENC; i++) if (!strcmp(a, ENC[i])) in.enc[i] = (int16_t)c;
            run_ms(17);
        } else if (!strcmp(cmd, "pot")) in.master = (uint16_t)atoi(a);
        else if (!strcmp(cmd, "hp")) sim_hp = atoi(a);
        else if (!strcmp(cmd, "bt")) sim_bt = atoi(a);
        else if (!strcmp(cmd, "xclock")) { x_bpm = atof(a); x_bt = !strcmp(b, "bt"); x_jit = !strcmp(b, "jit") ? atof(arg3) : 0.0; if (x_next < (double)eng_now()) x_next = (double)eng_now(); }
        else if (!strcmp(cmd, "xstart")) {        /* a leader's start: its first tick with it */
            x_next = (double)eng_now(); x_n = 0; x_run = 1;
            seq_clock_in(0xFA, (uint32_t)x_next);
            st_n = 0; st_chk = 0; st_head = Q.ring_head; st_tc = Q.tick_count;
        }
        else if (!strcmp(cmd, "xlocate")) {      /* a leader that starts at a sixteenth: its pointer, continue, ticks */
            x_next = (double)eng_now(); x_n = 0; x_run = 1;
            seq_clock_locate((uint32_t)atoi(a));
            seq_clock_in(0xFB, (uint32_t)x_next);
            st_n = 0; st_chk = 0; st_head = Q.ring_head; st_tc = Q.tick_count;
        }
        else if (!strcmp(cmd, "seqat")) {        /* where the sequencer is: the step to come, the song, each track, LFOs */
            int i;
            printf("seq: step %u song %d/%d slot %d pos", (unsigned)Q.tick_count, Q.song_pos, Q.song_play, Q.cur_slot);
            for (i = 0; i < NLANE; i++) printf(" %d.%d", CH[i].pos, CH[i].loop);
            printf(" lfo0 %u %u\n", (unsigned)seq_lfo_zero(0), (unsigned)seq_lfo_zero(1));
        }
        else if (!strcmp(cmd, "seqcmp")) {       /* seqcmp N: playing from the top against jumping to step k, every k to N */
            int first = -1, bad; if (S.song_on && S.list.n) { Q.cur_slot = row_clip(&S.list.row[0], 0); clips_reset(Q.cur_slot); Q.run_from = 0; } bad = seq_locate_check(atoi(a), &first);
            printf("seqcmp %d: %d differ (first %d)\n", atoi(a), bad, first);
        }
        else if (!strcmp(cmd, "tracklen")) { track_t *t = &S.pat[Q.cur_slot].t[atoi(a) % NLANE]; t->len = (uint8_t)atoi(b); if (n >= 4) t->div = (uint8_t)atoi(arg3); }   /* tracklen LANE STEPS [DIV] */
        else if (!strcmp(cmd, "xdrop")) x_drop = atoi(a);
        else if (!strcmp(cmd, "xstop")) { seq_clock_in(0xFC, eng_now()); x_run = 0; }
        else if (!strcmp(cmd, "midiclk")) printf("clock out: FA %d F8 %d FC %d\n", rt_fa, rt_f8, rt_fc);
        else if (!strcmp(cmd, "xcheck")) {        /* the steps since the last xcheck, after the first 3 s */
            long k, k1 = st_n;
            double mx = 0, sum = 0; long cnt = 0;
            for (k = st_chk; k < k1; k++) {
                long tk = st_k[k & 32767] * 6;    /* step k: the outside tick 6k (from 0: the start's) */
                double e;
                if (tk >= x_n || x_at[tk & 32767] - x_at[0] < SR * 3.0) continue;
                e = st_at[k & 32767] - x_at[tk & 32767];
                if (e < 0) e = -e;
                if (e > mx) mx = e;
                sum += e; cnt++;
                if (getenv("XDBG")) printf("step %ld err %.1f ms\n", k, (st_at[k & 32767] - x_at[tk & 32767]) / SR * 1000.0);
            }
            st_chk = k1;
            printf("xcheck: ext %.1f bpm, followed %.1f, steps off by avg %.2f ms, max %.2f ms (%ld steps)\n", x_bpm,
                   (double)seq_ext_bpm(), cnt ? sum / cnt / SR * 1000.0 : 0.0, mx / SR * 1000.0, cnt);
            if (a[0] && mx / SR * 1000.0 > atof(a)) { printf("xcheck: FAIL, more than %s ms off\n", a); return 1; }   /* xcheck MS: a limit */
        }
        else if (!strcmp(cmd, "slides")) {
            int l;
            printf("slides:");
            for (l = 0; l < NLANE; l++) printf(" %d", MX.slide[l]);
            printf("\n");
        } else if (!strcmp(cmd, "shot")) shot(a);
        else if (!strcmp(cmd, "wav")) { if (!strcmp(a, "off")) wav_end(); else wav_begin(a); }
        else if (!strcmp(cmd, "flash") && !strcmp(a, "save")) {
            FILE *ff = fopen(b, "wb");
            if (!ff) { fprintf(stderr, "cannot write %s\n", b); continue; }
            fwrite(flash, 1, sizeof flash, ff);
            fclose(ff);
        } else if (!strcmp(cmd, "echo")) printf("%s\n", line + 5);
        else if (!strcmp(cmd, "steps")) {        /* the current track's steps as a row: . note, number = vol */
            int i, t = a[0] ? atoi(a) : Q.cur;
            char row[17];
            for (i = 0; i < 16; i++) { const step_t *st = &trk_step(&S.pat[Q.cur_slot].t[t], i)[0]; row[i] = st->on ? (char)('0' + st->vol) : '.'; }
            row[16] = 0;
            printf("slot %d track %d: %s len=%d 1/%d\n", Q.cur_slot + 1, t, row, S.pat[Q.cur_slot].t[t].len, trk_note(&S.pat[Q.cur_slot].t[t]));
        }
        else if (!strcmp(cmd, "hitlog")) hit_log = atoi(a);
        else if (!strcmp(cmd, "drumleds")) {    /* the drum keys' light every 30 ms for a bar: how often full */
            static const int KEY[4] = {10, 13, 15, 17};   /* the black keys K S H P */
            int k, j, on[4] = {0, 0, 0, 0}, mid[4] = {0, 0, 0, 0};
            for (j = 0; j < 67; j++) {
                run_ms(30);
                for (k = 0; k < 4; k++) { on[k] += pl_leds[NBTN + KEY[k]] == LED_ON; mid[k] += pl_leds[NBTN + KEY[k]] == LED_MID; }
            }
            printf("drumleds: full %d %d %d %d, half %d %d %d %d\n", on[0], on[1], on[2], on[3], mid[0], mid[1], mid[2], mid[3]);
        }
        else if (!strcmp(cmd, "sel")) {          /* the picked lanes; the lights of B S M D and of K S H P (0..) */
            static const int KEY[8] = {1, 3, 5, 8, 10, 13, 15, 17};
            static const char *const LN[NLANE] = {"B", "S", "M", "D-K", "D-S", "D-H", "D-P"};
            static const char *const LV[] = {[LED_OFF] = "off", [LED_GLOW] = "glow", [LED_MID] = "half", [LED_ON] = "LIT", [LED_BREATH] = "breath"};
            int k;
            run_ms(34);
            printf("sel:");
            for (k = 0; k < NLANE; k++) if (lane_picked(k)) printf(" %s", LN[k]);
            printf(" | leds");
            for (k = 0; k < 8; k++) printf(" %s", LV[pl_leds[NBTN + KEY[k]]]);
            printf("\n");
        }
        else if (!strcmp(cmd, "roles")) {        /* each lane's sound: its role and source */
            static const char *const LN[NLANE] = {"B", "S", "M", "D-K", "D-S", "D-H", "D-P"};
            int t;
            printf("roles:");
            for (t = 0; t < NLANE; t++) {
                const sound_t *v = &KIT(lane_trk(t), lane_snd(t));
                printf(" %s=%s", LN[t], lab_role(v) < 0 ? "-" : lab_role_name(lab_role(v)));
            }
            printf(" |");
            for (t = 0; t < NLANE; t++) {
                char src[32];
                lab_source(&KIT(lane_trk(t), lane_snd(t)), src, sizeof src);
                printf(" %s(%s)", KIT(lane_trk(t), lane_snd(t)).name, src);
            }
            printf("\n");
        }
        else if (!strcmp(cmd, "allroles")) {     /* hold ARP in every style, N times each: sounds by role, from everywhere */
            const int was = SET.rnd_style, reps = atoi(a);
            int st, rr, t, bad = 0, eng = 0, stretched = 0;
            int lens[13] = {0};
            for (st = 0; st < NSTYLES; st++) {
                SET.rnd_style = (uint8_t)st;
                for (rr = 0; rr < reps; rr++) {
                    pattern_clear(Q.cur_slot);
                    rnd_new_cuts();
                    rnd_kit();
                    for (t = 0; t < NLANE; t++) rnd_track((TRK_PERC + t) % NLANE);
                    for (t = 0; t < NLANE; t++) {
                        const sound_t *v = &KIT(lane_trk(t), lane_snd(t));
                        bad += lab_role(v) != (t >= TRK_PERC ? t - TRK_PERC : ROLE_BASS + t) &&
                               !(t == 2 && lab_role(v) == ROLE_PERC);   /* (M: a perc too) */
                        eng += lab_engine(v->p);
                        if (t < TRK_PERC) {      /* the gates: a drum on B S M is never stretched; the rest, a spread */
                            const step_t *x = S.pat[Q.cur_slot].t[t].s0;
                            const int role = lab_role(v);
                            int s;
                            for (s = 0; s < STEPS; s++) if (x[s].on) {
                                if (role >= 0 && role <= ROLE_PERC) stretched += x[s].len > 6;
                                if (lab_engine(v->p) || lab_lxr(v->p)) lens[x[s].len <= 12 ? x[s].len : 12]++;
                            }
                        }
                    }
                }
            }
            SET.rnd_style = (uint8_t)was;
            printf("allroles: %d styles, wrong role %d, engines %s\n", NSTYLES, bad, eng ? "yes" : "none");
            {
                int g, used = 0;
                for (g = 1; g <= 12; g++) used += lens[g] > 0;
                printf("gates: stretched drums %d, engine gate lengths used %d\n", stretched, used);
            }
        }
        else if (!strcmp(cmd, "rolecheck")) {    /* every preset has a role; ENV's rolls stay in it, from everywhere */
            int i, rr, t, bad = 0, none = 0, src[8] = {0}, mperc = 0;
            for (i = 0; i < LAB_NF; i++) { sound_t v = lab_factory(i); none += lab_role(&v) < 0; }
            for (i = 0; i < lxr_preset_count(); i++) { sound_t v = lab_factory(0); lxr_preset_name(i, v.name, NAME_N); v.p[0] = PL_LXR; none += lab_role(&v) < 0; }
            for (rr = 0; rr < 200; rr++)
                for (t = 0; t < NLANE; t++) {
                    char from[32];
                    const int trk = lane_trk(t), k = lane_snd(t), want = t >= TRK_PERC ? t - TRK_PERC : ROLE_BASS + t;
                    lab_roll(trk, k);
                    bad += lab_role(&KIT(trk, k)) != want && !(t == 2 && lab_role(&KIT(trk, k)) == ROLE_PERC);
                    if (t == 2) mperc += lab_role(&KIT(trk, k)) == ROLE_PERC;
                    lab_source(&KIT(trk, k), from, sizeof from);
                    src[from[0] == 'C' ? 0 : from[0] == 'L' ? 1 : 2]++;
                }
            printf("rolecheck: no role %d, wrong role %d, classic %s, engines %s\n", none, bad,
                   src[0] ? "yes" : "none", src[2] ? "yes" : "none");
            printf("rolecheck lxr: %d\n", src[1]);
            printf("rolecheck M perc: %s\n", mperc > 50 && mperc < 150 ? "about half" : "OFF");
        }
        else if (!strcmp(cmd, "rtbusy")) rt_busy = atoi(a);
        else if (!strcmp(cmd, "core2")) eng_set_worker(atoi(a) ? sim_run : 0, sim_wait);   /* a second core, in turn */
        else if (!strcmp(cmd, "cores")) eng_note_cores((float)atoi(a) / 100.0f, 1.0f);   /* the meter's bars: core 1 */
        else if (!strcmp(cmd, "lfozero")) {   /* the step each LFO counts from: all, B S M D, the four drums */
            int k;
            printf("lfozero tick %u:", (unsigned)Q.tick_count);
            for (k = 0; k < NLFO; k++) printf(" %u", (unsigned)seq_lfo_zero(k));
            printf("\n");
        }
        else if (!strcmp(cmd, "subtrip")) {     /* every sub-sequence, with every ratchet, through a save and a load */
            static uint8_t sb[1 << 14];
            static const int8_t R[5] = {1, 2, 3, 4, 6};
            int c, r, bad = 0;
            for (r = 0; r < 5; r++)
                for (c = 0; c < NSUBS; c++) {
                    step_t *st = trk_step_w(&S.pat[0].t[0], 0);
                    int len;
                    *st = step_default(0); st->rat = R[r]; cond_set(st, c);
                    len = store_song_encode(sb, sizeof sb);
                    if (len < 0 || store_song_decode(sb, len) || cond_index(st) != c || st->rat != R[r] || !st->on) bad++;
                }
            printf("subtrip: %d saves, %d wrong\n", 5 * NSUBS, bad);
        }
        else if (!strcmp(cmd, "clips")) {        /* the row each part plays and waits for; then the song's rows */
            int l, i;
            printf("clips: base %d, cursor %d, now", Q.cur_slot + 1, CL.cursor + 1);
            for (l = 0; l < NLANE; l++) printf(" %c%d", "BSMKSHP"[l], CL.row[l] + 1);
            for (l = 0; l < NLANE; l++) if (CL.next[l] >= 0) printf(" next %c%d", "BSMKSHP"[l], CL.next[l] + 1);
            for (l = 0; l < NLANE; l++) if (lane_muted(l)) printf(" muted %c", "BSMKSHP"[l]);
            for (l = 0; l < NLANE; l++) if ((CL.stop >> l) & 1) printf(" stopping %c", "BSMKSHP"[l]);
            printf("\n");
            for (i = 0; i < S.list.n; i++) {
                printf("  song %d:", i + 1);
                for (l = 0; l < NLANE; l++) printf(" %c%d", "BSMKSHP"[l], row_clip(&S.list.row[i], l) + 1);
                printf(" x%d\n", S.list.row[i].rep);
            }
        }
        else if (!strcmp(cmd, "long")) {         /* the pattern's lanes: length, then each page's steps (volume, . off) */
            int l, k, i, c = 0;
            printf("long: view %d, pages live %d, locks", ui_page(cur_lane()) + 1, pages_live());
            for (i = 0; i < NLOCK; i++) if (lk_at(Q.cur_slot, i)) c++;
            printf(" %d, pattern %d, bars %d\n", c, Q.cur_slot + 1, clips_bars());
            for (l = 0; l < NLANE; l++) {
                const track_t *t = &S.pat[Q.cur_slot].t[l];
                printf("  %s len %d:", lane_name(l), t->len);
                for (k = 0; k < trk_npages(t); k++) {
                    printf(" ");
                    for (i = 0; i < 16; i++) { const step_t *st = trk_step(t, k * 16 + i); putchar(st->on ? '0' + st->vol : '.'); }
                }
                printf("\n");
            }
        }
        else if (!strcmp(cmd, "locksat")) {      /* every lock: its lane and step */
            int i;
            printf("locksat:");
            for (i = 0; i < NLOCK; i++) if (lk_at(Q.cur_slot, i)) printf(" %d/%d", (lk_at(Q.cur_slot, i) - 1) / MAXSTEPS, (lk_at(Q.cur_slot, i) - 1) % MAXSTEPS + 1);
            printf("\n");
        }
        else if (!strcmp(cmd, "keep") || !strcmp(cmd, "same")) {   /* keep NAME: the song's bytes; same NAME: still them? */
            static uint8_t store[8][1 << 16];
            static int klen[8];
            static uint8_t now[1 << 16];
            static step_t notes[8][SLOTS][NLANE][MAXSTEPS];   /* (the same steps can be saved more than one way) */
            int sl, l, k, diff = 0;
            const int i = atoi(a) & 7, len = store_song_encode(now, (int)sizeof now);
            for (sl = 0; sl < SLOTS; sl++) for (l = 0; l < NLANE; l++) for (k = 0; k < MAXSTEPS; k++) {
                const step_t *p = trk_step(&S.pat[sl].t[l], k);
                if (cmd[0] == 'k') notes[i][sl][l][k] = *p;
                else diff += p->on != notes[i][sl][l][k].on || (p->on && memcmp(p, &notes[i][sl][l][k], sizeof *p));
            }
            if (cmd[0] == 'k') { memcpy(store[i], now, (size_t)(len > 0 ? len : 0)); klen[i] = len; printf("keep %d: %d bytes\n", i, len); }
            else printf("same %d: %s (%d bytes, %d steps differ)\n", i, len == klen[i] && !memcmp(now, store[i], (size_t)len) ? "yes" : "NO", len, diff);
        }
        else if (!strcmp(cmd, "trip")) {         /* encode, decode, encode: the same bytes? */
            static uint8_t x[1 << 16], y[1 << 16];
            const int n = store_song_encode(x, (int)sizeof x), r = n > 0 ? store_song_decode(x, n) : -2, m = store_song_encode(y, (int)sizeof y);
            if (getenv("TRIPD")) { int q = 0, z; printf("len %d %d, first diff", n, m); while (q < n && q < m && x[q] == y[q]) q++; printf(" at %d:", q); for (z = q - 16; z < q + 16; z++) printf(" %02x/%02x", x[z], y[z]); printf("\n"); }
            undo_reset();
            printf("trip: %d bytes, decode %d, %s\n", n, r, n == m && !memcmp(x, y, (size_t)n) ? "same" : "DIFFERENT");
        }
        else if (!strcmp(cmd, "sharecheck")) {   /* a full-size pattern copied into all the others, edited, saved, loaded */
            static uint8_t x[1 << 16], y[1 << 16];
            int sl, l, k, bad = 0, n1, n2, m;
            song_new();
            for (l = 0; l < NLANE; l++) {
                track_t *t = &S.pat[0].t[l];
                t->len = MAXSTEPS;
                for (k = 0; k < MAXSTEPS; k += 3) { step_t *st = trk_step_w(t, k); st->on = 1; st->vol = (uint8_t)(1 + (k + l) % 7); st->len = 6; st->snd = (int8_t)(l >= TRK_PERC ? l - TRK_PERC : 0); }
            }
            n1 = store_song_encode(x, (int)sizeof x);
            for (sl = 1; sl < SLOTS; sl++) pattern_copy(sl, 0);
            m = pages_live();
            n2 = store_song_encode(x, (int)sizeof x);
            printf("sharecheck: live %d after 15 copies; song %d > %d bytes\n", m, n1, n2);
            { int r = store_song_decode(x, n2), n = store_song_encode(y, (int)sizeof y);
              if (r || n != n2 || memcmp(x, y, (size_t)n2)) bad++;
              printf("  load: decode %d, live %d, same bytes %d\n", r, pages_live(), n == n2 && !memcmp(x, y, (size_t)n2)); }
            for (sl = 1; sl < SLOTS; sl++)
                for (l = 0; l < NLANE; l++) for (k = 0; k < MAXSTEPS; k++)
                    if (memcmp(trk_step(&S.pat[sl].t[l], k), trk_step(&S.pat[0].t[l], k), sizeof(step_t))) bad++;
            /* at the limit: an edit of a shared page is refused, and nothing else changes */
            trk_step_w(&S.pat[1].t[0], 21)->vol = 5;
            if (trk_step(&S.pat[0].t[0], 21)->vol == 5 || trk_step(&S.pat[1].t[0], 21)->vol == 5 || pages_live() != m) bad++;
            /* room made: the edit lands in that pattern only */
            S.pat[0].t[1].len = 16; 
            for (sl = 0; sl < SLOTS; sl++) S.pat[sl].t[1].len = 16;
            trk_step_w(&S.pat[1].t[0], 21)->vol = 5;
            if (trk_step(&S.pat[1].t[0], 21)->vol != 5 || trk_step(&S.pat[0].t[0], 21)->vol == 5 || trk_step(&S.pat[2].t[0], 21)->vol == 5) bad++;
            { int r, n = store_song_encode(x, (int)sizeof x);
              r = store_song_decode(x, n);
              if (r || trk_step(&S.pat[1].t[0], 21)->vol != 5 || trk_step(&S.pat[2].t[0], 21)->vol == 5 || store_song_encode(y, (int)sizeof y) != n || memcmp(x, y, (size_t)n)) bad++; }
            printf("  edits: live %d, bad %d\n", pages_live(), bad);
            {   int r, n, over;
                song_new();
                for (sl = 0; sl < 2; sl++) {
                    for (l = 0; l < NLANE; l++) { track_t *t = &S.pat[sl].t[l]; t->len = MAXSTEPS;
                        for (k = 0; k < MAXSTEPS; k += 3) { step_t *st = trk_step_w(t, k); st->on = 1; st->vol = (int8_t)(2 + sl); st->len = 6; st->bln = 6; st->met = 1; st->prob = 100; st->rat = 1; st->snd = (int8_t)(l >= TRK_PERC ? l - TRK_PERC : 0); } }
                    if (!sl) { undo_break(); undo_touch(U_PATTERN, 0, 0); for (l = 0; l < NLANE; l++) trk_wipe(&S.pat[0].t[l]); }
                }
                Q.cur_slot = 0; clips_reset(0); run_ms(600);
                set("UNDO", 1); run_ms(80); set("UNDO", 0); run_ms(34);
                over = pages_live();
                n = store_song_encode(x, (int)sizeof x);
                r = store_song_decode(x, n);
                if (pages_live() != over) printf("  FAIL: %d pages after loading, %d before\n", pages_live(), over);
                printf("  over the limit: live %d, saved %d bytes, decode %d, live %d, same %d\n", over, n, r, pages_live(), store_song_encode(y, (int)sizeof y) == n && !memcmp(x, y, (size_t)n));
            }
        }
        else if (!strcmp(cmd, "sharefuzz")) {    /* sharefuzz N FULL UNDO: random edits on copied patterns with the panel; no other pattern changes */
            static const char *const KN[] = {"K1", "K2", "K3", "K4", "PRESETS"}, *const BL[] = {"K", "S", "H", "S1", "S2", "S3", "S4"};
            static step_t snap[SLOTS][NLANE][MAXSTEPS]; static uint8_t slen[SLOTS][NLANE];
            static int slk[SLOTS][NLOCK]; int lockbad = 0, lockmax = 0;
#define LOCKV(sl, i) (lk_at(sl, i) ? lk_at(sl, i) * 65536 + S.pat[sl].lk[i].tgt * 256 + (uint8_t)S.pat[sl].lk[i].val : 0)
            const int N = atoi(a), NSL = 6, full = atoi(b), undos = atoi(arg3);
            unsigned seed = 1234;
            int it, sl, l, k, bad = 0, changed = 0, max = 0, refused = 0;
            int did[10] = {0};
#define RN(m) ((int)((seed = seed * 1103515245u + 12345u) >> 16) % (m))
            song_new();
            for (l = 0; l < NLANE; l++) {
                track_t *t = &S.pat[0].t[l];
                t->len = (uint8_t)(full ? MAXSTEPS : 48);
                for (k = 0; k < trk_len(t); k += 3) { step_t *st = trk_step_w(t, k); st->on = 1; st->vol = 5; st->len = 6; st->bln = 6; st->met = 1; st->prob = 100; st->rat = 1; st->snd = (int8_t)(l >= TRK_PERC ? l - TRK_PERC : 0); }
            }
            for (sl = 1; sl < NSL; sl++) pattern_copy(sl, 0);
            for (it = 0; it < N; it++) {
                const int r = RN(NSL), op = RN(10);
                int target = r, w = RN(16), lane = RN(NLANE);
                char wk[8];
                sprintf(wk, "w%d", w + 1);
                Q.cur_slot = (uint8_t)r; clips_reset(r); Q.queued = -1;
                U.page = PG_STEP; U.full_redraw = 1; run_ms(34);
                set(BL[RN(7)], 1); run_ms(60); set(BL[0], 0);
                for (k = 0; k < 7; k++) set(BL[k], 0);
                run_ms(34);
                for (k = RN(4); k > 0; k--) { const char *o = RN(2) ? "OCT+" : "OCT-"; set(o, 1); run_ms(50); set(o, 0); run_ms(34); }
                for (sl = 0; sl < SLOTS; sl++) for (l = 0; l < NLANE; l++) {
                    slen[sl][l] = S.pat[sl].t[l].len;
                    for (k = 0; k < MAXSTEPS; k++) snap[sl][l][k] = *trk_step(&S.pat[sl].t[l], k);
                }
                did[op]++;
                if (RN(3) == 0) { const int ln = RN(NLANE), at = RN(trk_len(&S.pat[r].t[ln])); if (trk_step(&S.pat[r].t[ln], at)->on) lk_set(r, ln, at, LT_PAN, RN(41) - 20); }
                for (sl = 0; sl < SLOTS; sl++) for (k = 0; k < NLOCK; k++) slk[sl][k] = LOCKV(sl, k);
                run_ms(600); undo_break();
                if (op == 0) { set(wk, 1); run_ms(60); set(wk, 0); run_ms(34); }
                else if (op == 1) { int i, c = RN(9) - 4; const char *kn = KN[RN(5)];
                    set(wk, 1); run_ms(500); for (i = 0; i < NENC; i++) if (!strcmp(kn, ENC[i])) in.enc[i] = (int16_t)(c ? c : 3); run_ms(34); set(wk, 0); run_ms(34); }
                else if (op == 2) { const char *o = RN(2) ? "OCT+" : "OCT-"; U.page = PG_TRACK; run_ms(34); set(o, 1); run_ms(60); set(o, 0); run_ms(34); }
                else if (op == 3) { const int x = RN(3), y = (x + 1 + RN(2)) % 3; U.page = PG_TRACK; run_ms(34);
                    set(BL[x], 1); run_ms(300); set(BL[y], 1); run_ms(80); set(BL[y], 0); run_ms(34); set(BL[x], 0); run_ms(34); }
                else if (op == 4) { set("ARP", 1); run_ms(80); set("ARP", 0); run_ms(50); }
                else if (op == 5) { set(wk, 1); run_ms(400); set(BL[3 + RN(4)], 1); run_ms(80); for (k = 3; k < 7; k++) set(BL[k], 0); run_ms(34); set(wk, 0); run_ms(34); }
                else if (op == 6) { set("CLEAR", 1); run_ms(60); set(wk, 1); run_ms(80); set(wk, 0); run_ms(34); set("CLEAR", 0); run_ms(34); }
                else if (op == 7) { char src[8], dst[8]; target = (r + 1 + RN(NSL - 1)) % NSL; sprintf(src, "w%d", r + 1); sprintf(dst, "w%d", target + 1); U.page = PG_PATTERN; run_ms(34); set(src, 1); run_ms(120); set(dst, 1); run_ms(80); set(dst, 0); run_ms(34); set(src, 0); run_ms(34); Q.queued = -1; }
                else if (op == 8) { static uint8_t x[1 << 16]; const int len = store_song_encode(x, (int)sizeof x); if (len < 0 || store_song_decode(x, len)) bad++; target = -1; }
                else { undo_break(); undo_touch(U_TRACK, r, lane); { track_t *t = &S.pat[r].t[lane]; step_t *st = trk_step_w(t, RN(trk_len(t))); st->on ^= 1; st->vol = 2; st->len = 6; st->bln = 6; st->met = 1; st->prob = 100; st->rat = 1; st->snd = (int8_t)(lane >= TRK_PERC ? lane - TRK_PERC : 0); } }
                run_ms(34);
                for (sl = 0; sl < SLOTS; sl++) {
                    int diff = 0;
                    for (l = 0; l < NLANE; l++) {
                        const track_t *t = &S.pat[sl].t[l];
                        const int n = trk_len(t) < (slen[sl][l] ? slen[sl][l] : 16) ? trk_len(t) : (slen[sl][l] ? slen[sl][l] : 16);
                        if (sl != target && t->len != slen[sl][l]) diff++;
                        /* (hidden steps past a track's end may be given up for room) */
                        for (k = 0; k < n; k++) {
                            const step_t *p = trk_step(t, k);
                            if (p->on != snap[sl][l][k].on || (p->on && memcmp(p, &snap[sl][l][k], sizeof *p))) diff++;
                        }
                    }
                    if (sl == target) changed += diff != 0;
                    else if (diff) { if (bad < 5) printf("  it %d op %d on %d: pattern %d changed (%d)\n", it, op, r, sl, diff); bad++; }
                }
                if (undos && op != 8 && op != 7 && RN(2)) {   /* UNDO straight after: the other patterns stay */
                    int mine = 0, d = 0;
                    for (l = 0; l < NLANE; l++) { const track_t *t = &S.pat[r].t[l];
                        mine += t->len != slen[r][l];
                        for (k = 0; k < trk_len(t); k++) mine += trk_step(t, k)->on != snap[r][l][k].on; }
                    if (mine) {
                        set("UNDO", 1); run_ms(80); set("UNDO", 0); run_ms(34);
                        for (sl = 0; sl < SLOTS; sl++) if (sl != r) for (l = 0; l < NLANE; l++) for (k = 0; k < (slen[sl][l] ? slen[sl][l] : 16); k++) {
                            const step_t *p = trk_step(&S.pat[sl].t[l], k);
                            d += p->on != snap[sl][l][k].on || (p->on && memcmp(p, &snap[sl][l][k], sizeof *p)); }
                        if (d) { printf("  it %d: undo changed another pattern\n", it); bad++; }
                    }
                }
                for (sl = 0; sl < SLOTS; sl++) if (sl != target && !(op == 7 && sl == r)) {
                    int gone = 0, held = 0;       /* the same locks, in whatever order */
                    for (k = 0; k < NLOCK; k++) { int j; held += LOCKV(sl, k) != 0;
                        if (slk[sl][k]) { for (j = 0; j < NLOCK && LOCKV(sl, j) != slk[sl][k]; j++) {} gone += j == NLOCK; } }
                    if (held > lockmax) lockmax = held;
                    if (gone) { if (lockbad < 5) printf("  it %d op %d on %d: pattern %d lost %d locks\n", it, op, r, sl, gone); lockbad++; }
                }
                if (pages_live() > max) max = pages_live();
                if (strstr(U.toast, "no room")) { refused++; U.toast[0] = 0; }
            }
            printf("sharefuzz %d (%s): changed their own pattern %d, another pattern changed %d, pages max %d, no room %d\n  ops", N, full ? "full" : "roomy", changed, bad, max, refused);
            for (k = 0; k < 10; k++) printf(" %d", did[k]);
            printf("\n  locks: a pattern holding up to %d, another pattern's lost %d times", lockmax, lockbad);
            printf("\n");
        }
        else if (!strcmp(cmd, "mergecheck")) {   /* repeats are one page: in a track, after OCT+, by hand; an edit splits */
            static uint8_t x[1 << 16], y[1 << 16];
            track_t *t; int k, n, r, l0, l1, l2, bad = 0;
            static step_t was[MAXSTEPS];
            song_new(); t = &S.pat[0].t[0]; t->len = 16; Q.cur_slot = 0; clips_reset(0); Q.cur = 0; U.page = PG_TRACK; U.full_redraw = 1;
            for (k = 0; k < 16; k += 3) { step_t *st = trk_step_w(t, k); st->on = 1; st->vol = 5; st->len = 6; st->bln = 6; st->met = 1; st->prob = 100; st->rat = 1; }
            run_ms(100);
            for (k = 0; k < 3; k++) { set("OCT+", 1); run_ms(60); set("OCT+", 0); run_ms(700); }
            l0 = pages_live();
            for (k = 0; k < MAXSTEPS; k++) was[k] = *trk_step(t, k);
            for (k = 16; k < MAXSTEPS; k++) if (was[k].on != was[k % 16].on) bad++;
            n = store_song_encode(x, (int)sizeof x); r = store_song_decode(x, n); l1 = pages_live();
            if (r || l1 != l0 || store_song_encode(y, (int)sizeof y) != n || memcmp(x, y, (size_t)n)) bad++;
            for (k = 0; k < MAXSTEPS; k++) if (trk_step(t, k)->on != was[k].on) bad++;
            printf("mergecheck: 16 doubled to %d steps: pages %d, loaded %d, %d bytes\n", t->len, l0, l1, n);
            /* an edit of one repeat: that one only */
            trk_step_w(t, 49)->on = 1; trk_step_w(t, 49)->vol = 7; trk_step_w(t, 49)->len = 6; trk_step_w(t, 49)->bln = 6; trk_step_w(t, 49)->met = 1; trk_step_w(t, 49)->prob = 100; trk_step_w(t, 49)->rat = 1;
            run_ms(100);
            l1 = pages_live();
            for (k = 0; k < MAXSTEPS; k++) if (k != 49 && trk_step(t, k)->on != was[k].on) bad++;
            /* and taken out again by hand: joined again */
            trk_step_w(t, 49)->on = 0; run_ms(100);
            l2 = pages_live();
            /* a page emptied gives its room back; lengthening later finds it empty */
            for (k = 32; k < 48; k++) if (trk_step(t, k)->on) trk_step_w(t, k)->on = 0;
            run_ms(100);
            for (k = 32; k < 48; k++) if (trk_step(t, k)->on) bad++;
            if (!trk_step(t, 48)->on && was[48].on) bad++;
            printf("  edited one repeat: pages %d, undone by hand %d, a page cleared %d, bad %d\n", l1, l2, pages_live(), bad);
            {   int sl, l, wrong = 0;          /* one page named hundreds of times: the counts stop at 255 */
                song_new();
                for (l = 0; l < 3; l++) { t = &S.pat[0].t[l]; t->len = MAXSTEPS;
                    for (k = 16; k < MAXSTEPS; k += 4) { step_t *st = trk_step_w(t, k); st->on = 1; st->vol = 3; st->len = 6; st->bln = 6; st->met = 1; st->prob = 100; st->rat = 1; st->snd = 0; } }
                run_ms(100);
                for (sl = 1; sl < SLOTS; sl++) pattern_copy(sl, 0);
                run_ms(100);
                l0 = pages_live();
                trk_step_w(&S.pat[7].t[1], 40)->vol = 8; run_ms(100);
                for (sl = 0; sl < SLOTS; sl++) for (l = 0; l < 3; l++) for (k = 16; k < MAXSTEPS; k++) {
                    const step_t *p = trk_step(&S.pat[sl].t[l], k);
                    wrong += p->on != !(k % 4) || (p->on && p->vol != (sl == 7 && l == 1 && k == 40 ? 8 : 3)); }
                printf("  one page named %d times: pages %d, then %d, wrong %d\n", 16 * 3 * 7, l0, pages_live(), wrong);
            }
        }
        else if (!strcmp(cmd, "maskcheck")) {    /* pages that fit together are one, masked: each reads as it did */
            static uint8_t x[1 << 16], y[1 << 16];
            static const unsigned HITS[7] = {0x1111, 0x0101, 0x5555, 0x1110, 0x2222, 0x1111, 0x8421};   /* pages 2..8 */
            track_t *t = &S.pat[0].t[0];
            int k, n, r, bad = 0, l0, l1, l2;
#define WANT(i) ((i) >= 16 && ((HITS[(i) / 16 - 1] >> ((i) % 16)) & 1u))
#define PUT(st, v) do { (st)->on = 1; (st)->vol = (v); (st)->len = 6; (st)->bln = 6; (st)->met = 1; (st)->prob = 100; (st)->rat = 1; } while (0)
#define VERIFY(skip) for (k = 16; k < MAXSTEPS; k++) if (k != (skip) && (trk_step(t, k)->on != WANT(k) || (WANT(k) && trk_step(t, k)->vol != 3))) bad++
            song_new(); t->len = MAXSTEPS; Q.cur_slot = 0; clips_reset(0);
            for (k = 16; k < MAXSTEPS; k++) if (WANT(k)) { step_t *st = trk_step_w(t, k); PUT(st, 3); }
            run_ms(100); l0 = pages_live(); VERIFY(-1);
            n = store_song_encode(x, (int)sizeof x); r = store_song_decode(x, n); run_ms(100);
            if (r || store_song_encode(y, (int)sizeof y) != n || memcmp(x, y, (size_t)n)) bad++;
            VERIFY(-1); l1 = pages_live();
            /* a note added to page 3, different on page 6 at the same place: those two only */
            { step_t *st = trk_step_w(t, 32 + 3); PUT(st, 7); } run_ms(100);
            VERIFY(35); if (trk_step(t, 35)->vol != 7) bad++;
            { step_t *st = trk_step_w(t, 80 + 3); PUT(st, 2); } run_ms(100);
            for (k = 16; k < MAXSTEPS; k++) if (k != 35 && k != 83 && trk_step(t, k)->on != WANT(k)) bad++;
            if (trk_step(t, 35)->vol != 7 || trk_step(t, 83)->vol != 2) bad++;
            /* a masked page's lock stays its own, and it copies and doubles */
            pattern_copy(1, 0); trk_step_w(&S.pat[1].t[0], 16)->on = 0; run_ms(100);
            if (!trk_step(t, 16)->on || trk_step(&S.pat[1].t[0], 16)->on) bad++;
            l2 = pages_live();
            n = store_song_encode(x, (int)sizeof x); r = store_song_decode(x, n); run_ms(100);
            if (r || store_song_encode(y, (int)sizeof y) != n || memcmp(x, y, (size_t)n)) bad++;
            if (!trk_step(t, 16)->on || trk_step(&S.pat[1].t[0], 16)->on || trk_step(t, 35)->vol != 7 || trk_step(t, 83)->vol != 2) bad++;
            printf("maskcheck: 7 pages that fit together: %d page, loaded %d; after edits %d; bad %d\n", l0, l1, l2, bad);
        }
        else if (!strcmp(cmd, "songcheck")) {    /* songcheck (a.bin): a real song, joined and reloaded, step for step */
            static uint8_t x[1 << 16], y[1 << 16]; static step_t was[SLOTS][NLANE][MAXSTEPS];
            FILE *f = fopen("a.bin", "rb"); int len = f ? (int)fread(x, 1, sizeof x, f) : 0;
            int sl, l, k, n, r, d = 0, a0, a1, a2, pass;
            if (f) fclose(f);
            r = store_song_decode(x, len); a0 = pages_live();
            for (sl = 0; sl < SLOTS; sl++) for (l = 0; l < NLANE; l++) for (k = 0; k < MAXSTEPS; k++) was[sl][l][k] = *trk_step(&S.pat[sl].t[l], k);
            run_ms(100); a1 = pages_live();
            for (pass = 0; pass < 2; pass++) {
                for (sl = 0; sl < SLOTS; sl++) for (l = 0; l < NLANE; l++) for (k = 0; k < MAXSTEPS; k++) { const step_t *p = trk_step(&S.pat[sl].t[l], k), *q = &was[sl][l][k];
                    d += p->on != q->on || (p->on && memcmp(p, q, sizeof *p)); }
                if (!pass) { n = store_song_encode(y, (int)sizeof y); r |= store_song_decode(y, n); run_ms(100); }
            }
            a2 = pages_live();
            printf("songcheck: decode %d, pages %d, joined %d, reloaded %d, %d > %d bytes, steps differ %d\n", r, a0, a1, a2, len, n, d);
        }
        else if (!strcmp(cmd, "nopack")) { extern int pages_nopack; pages_nopack = atoi(a); }
        else if (!strcmp(cmd, "playsong")) {     /* playsong LOCKS: long patterns that pack, with everything a step holds */
            unsigned seed = n > 2 ? (unsigned)atoi(b) : 77;
            const int locks = atoi(a);
            static const int TGT[] = {LT_LEVEL, LT_PITCH, LT_PAN, LT_DECAY, LT_TONE, LT_DSEND, LT_VERB, LT_CUTOFF, LT_ATTACK, LT_SUS};
            int sl, l, k, pg, nl = 0;
#define R(m) ((int)((seed = seed * 1103515245u + 12345u) >> 16) % (m))
            song_new();
            for (sl = 0; sl < 4; sl++) {
                for (l = 0; l < 5; l++) {
                    track_t *t = &S.pat[sl].t[l];
                    step_t motif[16];
                    memset(motif, 0, sizeof motif);
                    for (k = 0; k < 16; k++) if (R(3) == 0 || k % 8 == 0) { step_t *m = &motif[k];
                        m->on = 1; m->vol = 2 + R(7); m->len = 1 + R(12); m->pit = R(13) - 6; m->bnd = R(5) ? 0 : R(9) - 4; m->bln = 1 + R(12);
                        m->snd = l >= TRK_PERC ? l - TRK_PERC : 0; m->dly = R(4) ? 0 : R(15) - 7; m->pan = R(9) - 4;
                        m->met = 1; m->mph = 0; if (R(5) == 0) cond_set(m, 1 + R(6)); m->prob = R(6) ? 100 : 60; m->rat = R(6) ? 1 : 2 + R(3); }
                    t->len = (uint8_t)(l == 0 ? 64 : l == 1 ? 48 : 32);
                    for (k = 0; k < 16; k++) if (motif[k].on) t->s0[k] = motif[k];
                    for (pg = 1; pg < (t->len + 15) / 16; pg++) {
                        step_t buf[16];
                        memcpy(buf, motif, sizeof buf);
                        for (k = 0; k < 16; k++) {           /* hits dropped, hits added: what packing feeds on */
                            if (buf[k].on && R(5) == 0) buf[k].on = 0;
                            else if (!buf[k].on && R(12) == 0) { buf[k] = motif[0]; buf[k].vol = 1 + pg % 8; }
                        }
                        trk_page_put(t, pg, buf);
                    }
                }
                for (k = 0; k < 60; k++) {               /* locks all over, on steps with notes */
                    const int ln = R(5), st = R(trk_len(&S.pat[sl].t[ln]));
                    if (!trk_step(&S.pat[sl].t[ln], st)->on) continue;
                    if (locks) { if (R(8) == 0) lk_set_sound(sl, ln, st, R(20)); else lk_set(sl, ln, st, TGT[R(10)], R(81) - 40); nl++; }
                    else { if (R(8) == 0) (void)R(20); else { (void)R(10); (void)R(81); } }
                }
                row_set_all(&S.list.row[sl], sl); S.list.row[sl].rep = 1; S.list.row[sl].mute = 0;
            }
            S.list.n = 4; S.song_on = 1; S.bpm = 150; S.space.damt = 60; S.space.vsend = 100; S.mix.verb = 80;
            Q.cur_slot = 0; clips_reset(0); kit_send_all(); mix_send(); ui_mark_dirty();
            printf("playsong: locks set %d, pages %d\n", nl, pages_live());
        }
        else if (!strcmp(cmd, "pagesnow")) printf("pages now %d\n", pages_live());
        else if (!strcmp(cmd, "rnddump")) {      /* rnddump FILE: every style rolls the kit and every lane, twice: the song after each, to FILE */
            FILE *f = fopen(a, "wb");
            static uint8_t buf[1 << 16];
            int st, k, l, n, total = 0;
            for (st = 0; f && st < NSTYLES; st++) {
                SET.rnd_style = (uint8_t)st;
                rnd_kit();
                for (k = 0; k < 2; k++) for (l = 0; l < NLANE; l++) {
                    rnd_track(l);
                    n = store_song_encode(buf, (int)sizeof buf);
                    if (n > 0) { fwrite(buf, 1, (size_t)n, f); total += n; }
                }
            }
            if (f) fclose(f);
            printf("rnddump: %d styles, %d bytes\n", NSTYLES, total);
        }
        else if (!strcmp(cmd, "kitsweep")) {     /* kitsweep: all 16 patterns with a kit of 16 sounds of their own (256 distinct): encode, decode, encode */
            static uint8_t x[1 << 16], y[1 << 16];
            int n, i, s, len, r, len2;
            unsigned h = 2166136261u;
            for (n = 0; n < SLOTS; n++) {
                S.kown[n] = 1;
                for (i = 0; i < NTRK; i++) for (s = 0; s < 4; s++) { S.kit[n][i][s].p[1] = 100.5f + (float)(n * 16 + i * 4 + s); S.kit[n][i][s].p[2] = (float)n; }
                S.pat[n].t[0].s0[0].on = 1;
            }
            len = store_song_encode(x, (int)sizeof x);
            r = len > 0 ? store_song_decode(x, len) : -2;
            len2 = store_song_encode(y, (int)sizeof y);
            for (i = 0; i < len; i++) h = (h ^ x[i]) * 16777619u;
            printf("kitsweep: encode %d bytes hash %08x, decode %d, again %d bytes, same %d\n", len, h, r, len2, len == len2 && !memcmp(x, y, (size_t)(len > 0 ? len : 0)));
        }
        else if (!strcmp(cmd, "longroll")) {    /* longroll LEN: every style, every lane rolled at that length, twice */
            const int len = atoi(a);
            int st, l, k, i, bad = 0, thin = 0, pages = 0, lost = 0;
            for (st = 0; st < NSTYLES; st++) {
                SET.rnd_style = (uint8_t)st;
                rnd_kit();
                for (k = 0; k < 2; k++) for (l = 0; l < NLANE; l++) {
                    track_t *t = &S.pat[Q.cur_slot].t[l];
                    int first = 0;
                    t->len = (uint8_t)len;
                    static uint8_t p0[1 << 16], p1[1 << 16], p2[1 << 16];
                    char lab[64];
                    int n0, n1, n2;
                    n0 = store_song_encode(p0, (int)sizeof p0);
                    undo_break();
                    undo_touch(U_PATTERN, Q.cur_slot, 0);
                    rnd_track(l);
                    n1 = store_song_encode(p1, (int)sizeof p1);
                    if (n0 != n1 || memcmp(p0, p1, (size_t)n0)) {   /* undo and redo, byte for byte */
                        if (!undo_undo(lab, sizeof lab)) lost++;
                        n2 = store_song_encode(p2, (int)sizeof p2);
                        if (n2 != n0 || memcmp(p2, p0, (size_t)n0)) lost++;
                        undo_redo(lab, sizeof lab);
                        n2 = store_song_encode(p2, (int)sizeof p2);
                        if (n2 != n1 || memcmp(p2, p1, (size_t)n1)) lost++;
                    }
                    if (trk_len(t) != len) bad++;
                    for (i = 0; i < 16; i++) first += trk_step(t, i)->on;
                    for (i = 0; first && i < len / 16; i++) {
                        int q, c = 0;
                        for (q = 0; q < 16; q++) c += trk_step(t, i * 16 + q)->on;
                        pages++; thin += !c;
                    }
                }
                { static uint8_t x[1 << 16], y[1 << 16];
                  const int n = store_song_encode(x, (int)sizeof x), r = n > 0 ? store_song_decode(x, n) : -2, m = store_song_encode(y, (int)sizeof y);
                  if (r || n != m || memcmp(x, y, (size_t)n)) bad++; }
                if (pages_live() > PAGE_LIVE) bad++;
            }
            printf("longroll %d: %d styles, pages checked %d, empty %d, bad %d, undo wrong %d\n", len, NSTYLES, pages, thin, bad, lost);
        }
        else if (!strcmp(cmd, "chordset")) {    /* chordset T HARMSTEP: track T's sound the CHORD engine */
            sound_t *v = &KIT(atoi(a) & 3, 0);
            v->p[0] = 4; v->p[1] = (float)(HORT_PLAITS + 6); v->p[2] = 0; v->p[4] = (float)(int)((atoi(b) + 0.5f) * 127.0f / 11.22f);
            kit_send_all();
        }
        else if (!strcmp(cmd, "chordcheck")) {   /* every chord engine and HARM: bass, then the chords rolled: in one key? */
            static const uint16_t CT[11] = {0x001, 0x081, 0x0A1, 0x089, 0x489, 0x40D, 0x429, 0x215, 0x815, 0x891, 0x091};
            static const int E[3] = {6, 22, 23};
            int e, h, k, i, m, r, rolls = 0, out = 0, whole = 0, name = 0;
            for (e = 0; e < 3; e++) for (h = 0; h < 11; h++) for (k = 0; k < 20; k++) {
                sound_t *v = &KIT(1, 0);
                uint32_t all = 0, notes = 0;
                int base, off[2], ok = 0, ok1 = 0;
                char txt[20];
                v->p[0] = 4; v->p[1] = (float)(HORT_PLAITS + E[e]); v->p[2] = 0; v->p[4] = (float)(int)((h + 0.5f) * 127.0f / 11.22f);
                if (h == 10) v->p[4] = 120;
                if (lab_chord(v->p) != h) name++;
                lab_text(1, 0, 4, txt, sizeof txt);
                SET.rnd_style = (uint8_t)(k % NSTYLES);
                rnd_track(0); rnd_track(1); rolls++;
                for (i = 0; i < 2; i++) { base = rnd_note(KIT(i, 0).p, SHAPE(i, 0).tune, 0); off[i] = ((base % 12) + 12) % 12; }
                for (i = 0; i < 16; i++) {
                    const step_t *a = trk_step(&S.pat[Q.cur_slot].t[0], i), *b = trk_step(&S.pat[Q.cur_slot].t[1], i);
                    if (a->on) { const int pc = (((a->pit + off[0]) % 12) + 12) % 12; all |= 1u << pc; notes |= 1u << pc; }
                    if (b->on) { const int pc = (((b->pit + off[1]) % 12) + 12) % 12; all |= ((CT[h] << pc) | (CT[h] >> (12 - pc))) & 0xFFFu; notes |= 1u << pc; }
                }
                for (m = 0; m < 2; m++) for (r = 0; r < 12; r++) {
                    const uint32_t sc = m ? 0x9AD : 0xAB5, key = ((sc << r) | (sc >> (12 - r))) & 0xFFFu;
                    if (!(all & ~key)) ok = 1;
                    if (!(notes & ~key)) ok1 = 1;
                }
                out += !ok1; whole += !ok;
                if (!k && !e) printf("  harm %d: %s\n", (int)v->p[4], txt);
            }
            printf("chordcheck: %d rolls, notes out of key %d, chords with a tone outside %d, chord misread %d\n", rolls, out, whole, name);
        }
        else if (!strcmp(cmd, "mtx")) {          /* the matrix slots in use: lane row slot: source target amount */
            int r, l, i;
            for (r = 0; r < SLOTS; r++) for (l = 0; l < NLANE; l++) for (i = 0; i < NMTX; i++) {
                const mtx_t *x = &S.mtx[r][l][i];
                if (x->tgt) printf("mtx row %d lane %d slot %d: src %d tgt %d amt %d\n", r + 1, l, i + 1, x->src, x->tgt, mtx_pct(x));
            }
        }
        else if (!strcmp(cmd, "songtrip")) {     /* the song out to bytes and back in (what a save and a load do) */
            static uint8_t sb[1 << 17];
            int len = store_song_encode(sb, (int)sizeof sb), r = len > 0 ? store_song_decode(sb, len) : -2;
            printf("songtrip: %d bytes, decode %d\n", len, r);
        }
        else if (!strcmp(cmd, "songout")) {      /* the song as the viewer page gets it for a WAV, to a file */
            int len = store_snap();
            FILE *f = fopen(a, "wb");
            if (f && len > 0) { fwrite(store_snap_bytes(), 1, (size_t)len, f); }
            if (f) fclose(f);
            printf("songout: %d bytes\n", len);
        }
        else if (!strcmp(cmd, "songin") || !strcmp(cmd, "libput") || !strcmp(cmd, "userput")) {
            /* the viewer page's upload: songin FILE (asks to load it), libput N FILE (restore: slot N, "-" empty),
             * userput FILE (restore: user sounds) */
            const char *fn = cmd[0] == 'l' ? b : a;
            uint8_t *bl = store_upload();
            int len = 0, r;
            FILE *f = strcmp(fn, "-") ? fopen(fn, "rb") : 0;
            if (f) { len = (int)fread(bl, 1, (size_t)store_blob_max(), f); fclose(f); }
            if (cmd[0] == 's') r = ui_xfer_ask(1, len);
            else if (cmd[0] == 'l') r = ui_xfer_slot(atoi(a), len);
            else r = ui_xfer_user(len);
            printf("%s: %d bytes, %d\n", cmd, len, r);
        }
        else if (!strcmp(cmd, "libout") || !strcmp(cmd, "userout")) {   /* libout N FILE: a slot as it lies; userout FILE */
            int len = cmd[0] == 'l' ? store_slot_raw(atoi(a)) : store_user_raw();
            FILE *f = fopen(cmd[0] == 'l' ? b : a, "wb");
            if (f && len > 0) fwrite(store_snap_bytes(), 1, (size_t)len, f);
            if (f) fclose(f);
            printf("%s: %d bytes\n", cmd, len);
        }
        else if (!strcmp(cmd, "syncid") || !strcmp(cmd, "syncask") || !strcmp(cmd, "syncdump") || !strcmp(cmd, "syncload") || !strcmp(cmd, "syncplay")) {
            sync_cmd(cmd, a, ms);
        }
        else if (!strcmp(cmd, "xarm")) printf("xarm: %d\n", ui_xfer_ask(2, 0));
        else if (!strcmp(cmd, "xstate")) printf("xstate: %d\n", ui_xfer_state());
        else if (!strcmp(cmd, "loadslot")) printf("loadslot: %d\n", plat_load_slot(atoi(a)));
        else if (!strcmp(cmd, "xdone")) { ui_xfer_done(); printf("xdone\n"); }
        else if (!strcmp(cmd, "lib")) {     /* the library: each slot's tempo and patterns, or - */
            int k, bp, pt; printf("lib");
            for (k = 1; k <= 16; k++) { if (plat_slot_info(k, &bp, &pt)) printf(" %d:%d/%d", k, bp, pt); else printf(" %d:-", k); }
            printf("\n");
        }
        else if (!strcmp(cmd, "kitsave") || !strcmp(cmd, "kitload")) {   /* the viewer page's kit file, as bytes */
            static uint8_t kb[16][128];
            static int kn[16];
            int i, ok = 0;
            if (cmd[3] == 's') for (i = 0; i < 16; i++) kn[i] = ui_kit_out(i, kb[i], 128);
            else { for (i = 0; i < 16; i++) ok += ui_kit_in(i, kb[i], kn[i]); ui_kit_in_done(); }
            printf("%s %d bytes a sound%s\n", cmd, kn[0], cmd[3] == 'l' ? (ok == 16 ? ", 16 taken" : ", not all taken") : "");
        }
        else if (!strcmp(cmd, "rollsyn")) {  /* roll everything: synths on B S M, drums on D's parts */
            int tk;
            rnd_new_cuts(); rnd_kit();
            for (tk = 0; tk < NLANE; tk++) rnd_track((TRK_PERC + tk) % NLANE);
            printf("rolled\n");
        }
        else if (!strcmp(cmd, "syn") || !strcmp(cmd, "tonal")) {    /* every lane: its sound, key, length, clock, notes */
            int i, t;
            printf("%s\n", style_name(SET.rnd_style));
            for (t = 0; t < NLANE; t++) {
                const track_t *tr = &S.pat[Q.cur_slot].t[t];
                const int trk = lane_trk(t), k = t >= TRK_PERC ? t - TRK_PERC : 0;
                static const char *const LN[NLANE] = {"B", "S", "M", "D-K", "D-S", "D-H", "D-P"};
                printf("  %-3s %-9s %-5s key %+d len %2d /%d |", LN[t], KIT(trk, k).name, lab_synth(KIT(trk, k).p) || lab_role(&KIT(trk, k)) >= ROLE_BASS ? "synth" : "drum",
                       SHAPE(trk, k).tune, tr->len, trk_div(tr));
                for (i = 0; i < 16; i++) { const step_t *x = &trk_step(tr, i)[0]; if (x->on) printf(" %d:%+d/%d%s", i, x->pit, x->len, x->met == 2 ? (x->mph == 2 ? "b" : "a") : ""); }
                printf("\n");
            }
        }
        else if (!strcmp(cmd, "kitdump")) {  /* the current kit: per sound pitch, decay, mod, noise, cutoff, tune/dec/tone */
            int t, k;
            for (t = 0; t < NTRK; t++) for (k = 0; k < 4; k++) {
                const sound_t *v = &KIT(t, k); const shape_t *h = &SHAPE(t, k);
                printf("snd %d %d %.1f %.3f %.0f %.2f %.0f %d %d %d\n", t, k, (double)v->p[1], (double)v->p[3], (double)v->p[4], (double)v->p[13], (double)v->p[8], h->tune, h->dec, h->tone);
            }
        }
        else if (!strcmp(cmd, "kits")) {     /* each pattern's kit: a checksum, and whether it has its own */
            int nn; printf("kits");
            for (nn = 0; nn < SLOTS; nn++) {
                const uint8_t *q = (const uint8_t *)S.kit[nn]; uint32_t h = 2166136261u; size_t i;
                for (i = 0; i < sizeof S.kit[nn]; i++) h = (h ^ q[i]) * 16777619u;
                printf(" %02d:%04x%s", nn + 1, (unsigned)(h & 0xFFFF), S.kown[nn] ? "" : "-");
            }
            printf("\n");
        }
        else if (!strcmp(cmd, "fxbits")) printf("fx shown %04x\n", Q.shown_bits);
        else if (!strcmp(cmd, "note")) {     /* note STATUS NOTE VEL (hex status): MIDI IN, as the jack or USB gives it */
            ui_notes_in((uint8_t)strtol(a, 0, 16), (uint8_t)atoi(b), (uint8_t)atoi(arg3));
            printf("note %s %s %s -> last %d %d %d sel %c\n", a, b, arg3, notes_last[0], notes_last[1], notes_last[2], "KSHP"[Q.cur]);
        }
        else if (!strcmp(cmd, "lfo")) { int k; for (k = 0; k < NLFOS; k++) if (k < NLFO || CUR_LFO[k].tgt) printf("lfo %d: shape %d rate %d tgt %d dep %d\n", k, CUR_LFO[k].shape, CUR_LFO[k].rate, CUR_LFO[k].tgt, CUR_LFO[k].dep); }
        else if (!strcmp(cmd, "stepv")) {        /* the current track's notes: step:vol/pitch/delay/pan */
            int i, t = a[0] ? atoi(a) : Q.cur;
            printf("track %d:", t);
            for (i = 0; i < 16; i++) {
                const step_t *st = &trk_step(&S.pat[Q.cur_slot].t[t], i)[0];
                if (st->on) printf(" %d:%d/%d/%d/%d", i + 1, st->vol, st->pit, st->dly, st->pan);
                if (st->on && st->met > 1) { char m[5]; sub_text(st, m); printf("%s", m); }
            }
            printf("\n");
        }
        else if (!strcmp(cmd, "preset")) {        /* the shown sound's list place and role */
            char nm[40];
            lab_browse_name(Q.cur, CH[Q.cur].last.snd & 3, nm, sizeof nm);
            printf("preset: %s (%s)\n", nm, lab_role_name(lab_role(&KIT(Q.cur, CH[Q.cur].last.snd & 3))));
        }
        else if (!strcmp(cmd, "setmodel")) {     /* setmodel T S MODEL [K0 .. K11]: a sustained voice-engine sound (MODEL as costall lists) into slot S of track T, its knobs as given */
            sound_t w;
            int k;
            memset(&w, 0, sizeof w);
            w.p[0] = 4.0f; w.p[1] = (float)atoi(arg3); w.p[17] = 1.0f;
            {   /* the knobs: the numbers after the model */
                const char *q = line;
                char *end;
                int t;
                for (t = 0; t < 4 && *q; t++) { while (*q == ' ') q++; while (*q && *q != ' ') q++; }
                for (k = 0; k < 12; k++) { long v = strtol(q, &end, 10); if (end == q) break; w.p[2 + k] = (float)v; q = end; }
            }
            w.x[X_SUS] = 127; w.x[X_REL] = 40;
            snprintf(w.name, NAME_N, "model%d", atoi(arg3));
            KIT(atoi(a) & 3, atoi(b) & 3) = w;
            kit_send_all();
        }
        else if (!strcmp(cmd, "setpreset")) {    /* setpreset T S I: preset I (the number costall prints: the factory sounds, then the LXR presets) into slot S of track T */
            sound_t w;
            const int i = atoi(arg3);
            if (i < LAB_NF) w = lab_factory(i);
            else {
                uint8_t set[LXR_NPARAM];
                int lk, j;
                memset(&w, 0, sizeof w);
                lxr_preset(i - LAB_NF, &lk, set);
                w.p[0] = (float)PL_LXR; w.p[1] = (float)lk;
                for (j = 0; j < LXR_NPARAM; j++) lxr_put(w.p, j, set[j]);
                w.p[17] = 1.0f;
                lxr_preset_name(i - LAB_NF, w.name, NAME_N);
            }
            KIT(atoi(a) & 3, atoi(b) & 3) = w;
            kit_send_all();
        }
        else if (!strcmp(cmd, "costall")) costall();
        else if (!strcmp(cmd, "costwave")) costwave();
        else if (!strcmp(cmd, "clipnote")) {     /* clipnote SLOT LANE STEP [PIT]: a default note into that clip of that part (0..6: B S M K S H P) */
            const int lane = atoi(b) % NLANE;
            step_t *st = trk_step_w(&S.pat[atoi(a) % SLOTS].t[lane], atoi(arg3) % MAXSTEPS);
            *st = step_default(lane < TRK_PERC ? lane : TRK_PERC);
            if (lane >= TRK_PERC) st->snd = (int8_t)(lane - TRK_PERC);
            if (n >= 5) st->pit = (int8_t)atoi(arg4);
        }
        else if (!strcmp(cmd, "clipsteps")) {    /* clipsteps SLOT LANE: that clip's first 16 steps */
            int i;
            const int slot = atoi(a) % SLOTS, lane = atoi(b) % NLANE;
            char row[17];
            for (i = 0; i < 16; i++) { const step_t *st = trk_step(&S.pat[slot].t[lane], i); row[i] = st->on ? (char)('0' + st->vol) : '.'; }
            row[16] = 0;
            printf("clip %d %c: %s snd %d\n", slot + 1, "BSMKSHP"[lane], row, trk_step(&S.pat[slot].t[lane], 0)->snd);
        }
        else if (!strcmp(cmd, "gate")) {         /* gate T: how long the note sounding on track T (0..3) holds its gate: 1e9 s, a key held down; or "none" */
            float secs = 0.0f, gate = 0.0f;
            const int t = atoi(a) & 3;
            if (eng_voice_age(t == TRK_PERC ? TRK_PERC + (CH[t].last.snd & 3) : t, t == TRK_PERC ? CH[t].last.snd & 3 : 0, &secs, &gate))
                printf("gate %d: %s\n", t, gate > 1e8f ? "held" : "closed");
            else printf("gate %d: none\n", t);
        }
        else if (!strcmp(cmd, "steplen")) {      /* the current track's notes: step:length (1..12) */
            int i, t = a[0] ? atoi(a) : Q.cur;
            printf("lengths %d:", t);
            for (i = 0; i < 16; i++) { const step_t *st = trk_step(&S.pat[Q.cur_slot].t[t], i); if (st->on) printf(" %d:%d", i + 1, st->len); }
            printf("\n");
        }
        else if (!strcmp(cmd, "setstep")) {      /* setstep T I [SND]: a default note on track T (0..3), step I (0..15) of the pattern in use */
            const int lane = (atoi(a) & 3) == TRK_PERC ? TRK_PERC + (n >= 4 ? atoi(arg3) & 3 : 0) : atoi(a) & 3;
            step_t *st = trk_step_w(&S.pat[Q.cur_slot].t[lane], atoi(b) % MAXSTEPS);
            *st = step_default(atoi(a) & 3);
            if (n >= 4) st->snd = (int8_t)(atoi(arg3) & 3);
            if (n >= 5) st->pit = (int8_t)atoi(arg4);
        }
        else if (!strcmp(cmd, "setsnd")) {       /* setsnd T S NAME: a factory sound (by name) into slot S of track T */
            int f;
            char *u;
            for (u = arg3; *u; u++) if (*u == '_') *u = ' ';   /* sub_bass: "sub bass" */
            for (f = 0; f < LAB_NF; f++) if (!strcmp(lab_f(f).name, arg3)) break;
            if (f < LAB_NF) { KIT(atoi(a) & 3, atoi(b) & 3) = lab_factory(f); kit_send_all(); }
            else printf("no sound %s\n", arg3);
        }
        else if (!strcmp(cmd, "envv")) {         /* the Filter and ADSR pages' eight values of the current sound */
            const sound_t *v = &KIT(Q.cur, CH[Q.cur].last.snd & 3);
            int e;
            printf("env %s:", v->name);
            for (e = 0; e < 8; e++) { char t[20]; env_text(v, e, t, sizeof t); printf(" %s", t); }
            printf("\n");
        }
        else if (!strcmp(cmd, "env2v")) {        /* the Filter 2 page's four */
            const sound_t *v = &KIT(Q.cur, CH[Q.cur].last.snd & 3);
            int e;
            printf("env2 %s:", v->name);
            for (e = EV_CUT2; e <= EV_ENV2; e++) { char t[20]; env_text(v, e, t, sizeof t); printf(" %s", t); }
            printf("\n");
        }
        else if (!strcmp(cmd, "env3v")) {        /* the ENV 2 page's four */
            const sound_t *v = &KIT(Q.cur, CH[Q.cur].last.snd & 3);
            int e;
            printf("env3 %s:", v->name);
            for (e = EV_E2ATK; e <= EV_E2DEST; e++) { char t[20]; env_text(v, e, t, sizeof t); printf(" %s", t); }
            printf("\n");
        }
        else if (!strcmp(cmd, "fill")) {         /* a big song: every step of every pattern, a kit of its own each */
            int nn, t, i, k;
            for (nn = 0; nn < SLOTS; nn++) {
                S.kown[nn] = 1;
                for (t = 0; t < NLANE; t++) {
                    for (i = 0; i < 16; i++) { step_t *st = trk_step_w(&S.pat[nn].t[t], i); st->on = 1; st->vol = (uint8_t)(1 + (i * 7 + nn) % 7); }
                    if (nn < 4 && t < NTRK) for (k = 0; k < 4; k++) S.kit[nn][t][k].p[1] += 0.001f * (float)(nn + 1);
                }
            }
            ui_mark_dirty();
            printf("song bytes: %d\n", store_song_encode(scratch, sizeof scratch));
        }
        else if (!strcmp(cmd, "lp")) {      /* lp NOTE 1|0: a pad (11..88) or a button (CC 19..89, 91..98) */
            int d1 = atoi(a), on = n >= 3 ? atoi(b) : 1, cc = d1 % 10 == 9 || d1 > 90;
            grid_event((uint8_t)(cc ? 0xB0 : on ? 0x90 : 0x80), (uint8_t)d1, (uint8_t)(on ? 127 : 0));
        }
        else if (!strcmp(cmd, "model")) sim_model = atoi(a);
        else if (!strcmp(cmd, "modelwalk")) modelwalk();
        else if (!strcmp(cmd, "presetwalk")) presetwalk(lxr_preset_count());
        else if (!strcmp(cmd, "mono")) { sim_model = atoi(a) ? 4 : 0; sim_cols = atoi(a); memset(mono_lv, 0, sizeof mono_lv); mono_sent = 0; }   /* mono 16|8|0: a monome grid of that many columns */
        else if (!strcmp(cmd, "mkey")) grid_mono_key(atoi(a), atoi(b), n >= 4 ? atoi(arg3) : 1);   /* mkey X Y 1|0 */
        else if (!strcmp(cmd, "mdump")) {          /* the grid's levels, a row a line (0..9 a..f), and how many words went out */
            int x, y;
            printf("mono %d cols, %d words\n", sim_cols, mono_sent);
            for (y = 0; y < 8; y++) { for (x = 0; x < sim_cols; x++) putchar("0123456789abcdef"[mono_lv[x][y]]); putchar('\n'); }
        }
        else if (!strcmp(cmd, "pad")) grid_event((uint8_t)(atoi(b) ? 0x99 : 0x89), (uint8_t)atoi(a), (uint8_t)(atoi(b) ? (n >= 4 ? atoi(arg3) : 100) : 0));   /* pad NOTE 1|0, ch 10 */
        else if (!strcmp(cmd, "lpshot")) lpshot(outdir, a);
        else if (!strcmp(cmd, "song")) {          /* the rows: pattern x repeats, /mutes in hex; the selected one starred */
            int k; printf("song");
            for (k = 0; k < S.list.n; k++) printf(" %s%dx%d/%02x", k == U.sel_slot ? "*" : "", row_clip(&S.list.row[k], 0) + 1, S.list.row[k].rep, S.list.row[k].mute);
            printf(" | page %d\n", U.page);
        }
        else if (!strcmp(cmd, "padat")) grid_event(0xA9, (uint8_t)atoi(a), (uint8_t)atoi(b));   /* padat NOTE PRESSURE */
        else if (!strcmp(cmd, "chanat")) grid_event(0xD9, (uint8_t)atoi(a), 0);                    /* chanat PRESSURE */
        else if (!strcmp(cmd, "fxamt")) printf("fxamt %.2f\n", (double)S.fxamt[atoi(a) % NFX]);
        else if (!strcmp(cmd, "cur")) printf("cur track %d\n", Q.cur);                              /* the selected track 0..3 */
        else if (!strcmp(cmd, "fxlive")) { int k; printf("fxlive"); for (k = 0; k < NFX; k++) if (Q.fx_live[k]) printf(" %d", k + 1); printf("\n"); }   /* the punch-ins held now */
        else if (!strcmp(cmd, "evkey")) {   /* evkey N [AMT [voices]]: B S M lines in the major key on semitone N, 3000
                                             * bars of evolve: sounding notes outside it, ratchets, a lost bass downbeat,
                                             * the turnarounds. "voices": B MODAL (its note 0 is E), S a major chord */
            static const int8_t B[] = {0, -1, -1, -1, -5, -1, -1, -1, 9, -1, -1, -1, -3, -1, -1, -1};
            static const int8_t C[] = {-1, -1, 4, -1, -1, -1, 7, -1, -1, -1, 5, -1, -1, -1, 4, -1};
            static const int8_t CH_[] = {-1, -1, 0, -1, -1, -1, 7, -1, -1, -1, 5, -1, -1, -1, 0, -1};
            static const int8_t M[] = {12, -1, 14, 16, -1, -1, 11, -1, 9, -1, 12, -1, -1, -1, -1, -1};
            static const uint16_t WANT[5] = {0x922, 0x189, 0xA48, 0x918, 0x8A4};
            const int up = atoi(a), voices = n > 3 && arg3[0] == 'v';
            const int amt = b[0] ? atoi(b) : 100;
            const int8_t *L[3] = {B, voices ? CH_ : C, M};
            int t, k, x, bar, out = 0, rats = 0, root = 0, moved = 0, added = 0, tri = 0, trane = 0, subbad = 0, off[3];
            int unshared = 0, landed = 0;
            const track_t *tr;
            pattern_clear(Q.cur_slot);
            for (t = 0; t < 3; t++) {
                float *p = KIT(t, 0).p;
                const int e = voices && t == 0 ? 12 : voices && t == 1 ? 6 : 0;   /* MODAL, CHORD, VA */
                SHAPE(t, 0).tune = 0;
                p[0] = 4; p[1] = (float)(HORT_PLAITS + e); p[2] = 0; p[4] = e == 6 ? 120.0f : 64.0f;
                off[t] = e == 12 ? 4 : 0;
                for (k = 0; k < STEPS; k++)
                    if (L[t][k] != -1) {          /* (-1: a rest; the lines have no B below) */
                        step_t *st = trk_step_w(&S.pat[Q.cur_slot].t[t], k);
                        *st = step_default(0);
                        st->pit = (int8_t)(L[t][k] + up - off[t]);
                    }
            }
            memset(Q.ev, 0, sizeof Q.ev);
            Q.ev_amt = amt; Q.ev_every = 0;
            for (bar = 1; bar <= 3000; bar++) {
                ev_bar((uint32_t)bar);
                Q.ev_fill = 0;
                tri += Q.ev_sub == 1; trane += Q.ev_sub == 2;
                for (t = 0; t < 3; t++) {
                    tr = &S.pat[Q.cur_slot].t[t];
                    for (k = 0; k < STEPS; k++) {
                        const step_t *e = ev_step(t, tr, k, STEPS);
                        const int turn = Q.ev_sub == 1 ? k >= 12 : Q.ev_sub == 2 ? k >= 8 : 0;
                        const int ci = Q.ev_sub == 2 ? 1 + (k - 8) / 2 : 0;
                        const int wide = Q.ev_sub == 2 ? 2 : 4, from = Q.ev_sub == 2 ? k & ~1 : 12;
                        unsigned held = 0, mine = 0;
                        int l, q;
                        if (!t && !k && (!e || !e->on || e->pit != trk_step(tr, 0)[0].pit)) root++;
                        if (turn)                          /* the original chord here, from the tonic */
                            for (l = 0; l < 3; l++) {
                                const track_t *o = &S.pat[Q.cur_slot].t[l];
                                unsigned h = 0;
                                for (q = from; q < from + wide; q++)
                                    if (trk_step(o, q)[0].on) for (x = 0; x < (voices && l == 1 ? 3 : 1); x++)
                                        h |= 1u << (((trk_step(o, q)[0].pit + off[l] + (x == 1 ? 4 : x == 2 ? 7 : 0) - up) % 12 + 12) % 12);
                                for (q = from + STEPS - 1; !h && q > from; q--)
                                    if (trk_step(o, q % STEPS)[0].on) for (x = 0; x < (voices && l == 1 ? 3 : 1); x++)
                                        h |= 1u << (((trk_step(o, q % STEPS)[0].pit + off[l] + (x == 1 ? 4 : x == 2 ? 7 : 0) - up) % 12 + 12) % 12);
                                held |= h;
                            }
                        if (e && e->on && trk_step(tr, k)[0].on && e->pit != trk_step(tr, k)[0].pit) {
                            int first = 0;
                            while (!trk_step(tr, first)[0].on) first++;
                            if (k == first && !turn) landed++;
                        }
                        if (!e || !e->on) continue;
                        for (x = 0; x < (voices && t == 1 ? 3 : 1); x++) {
                            const int rel = ((e->pit + off[t] + (x == 1 ? 4 : x == 2 ? 7 : 0) - up) % 12 + 12) % 12;
                            mine |= 1u << rel;
                            if (turn && (WANT[ci] & held)) { if (!((WANT[ci] >> rel) & 1)) subbad++; }
                            else if (!((0xAB5 >> rel) & 1)) out++;
                        }
                        if (turn && (WANT[ci] & held) && t && !(voices && t == 1) && !(mine & WANT[ci] & held)) unshared++;
                        if (turn && !(WANT[ci] & held) && trk_step(tr, k)[0].on && Q.ev[t][k].op == 0 && e->pit != trk_step(tr, k)[0].pit) unshared++;
                        if (e->rat > 1) rats++;
                        if (trk_step(tr, k)[0].on && e->pit != trk_step(tr, k)[0].pit) moved++;
                        if (!trk_step(tr, k)[0].on) added++;
                    }
                }
            }
            Q.ev_amt = 0; Q.ev_sub = 0;
            printf("evkey %d at %d%s: out of key %d, ratchets %d, downbeat lost %d, moved %s, added %s, tritone %s, coltrane %s, wrong in them %d, without a common tone %d, line starts moved %d\n",
                   up, amt, voices ? " voices" : "", out, rats, root, moved > 20 ? "yes" : "no", added > 20 ? "yes" : "no",
                   tri ? "yes" : "none", trane ? "yes" : "none", subbad, unshared, landed);
        }
        else if (!strcmp(cmd, "subroll")) {   /* subroll: 60 rolls of everything per style: notes with a sub-sequence per
                                               * lane (B S M K S H P) */
            const int was = SET.rnd_style;
            int st, r, l, k;
            for (st = 0; st < NSTYLES; st++) {
                int c[NLANE] = {0};
                SET.rnd_style = (uint8_t)st;
                for (r = 0; r < 60; r++) {
                    rnd_new_cuts();
                    rnd_kit();
                    for (l = 0; l < NLANE; l++) rnd_track((TRK_PERC + l) % NLANE);
                    for (l = 0; l < NLANE; l++) {
                        const track_t *tr = &S.pat[Q.cur_slot].t[l];
                        for (k = 0; k < (tr->len ? tr->len : STEPS); k++) c[l] += trk_step(tr, k)[0].on && trk_step(tr, k)[0].met > 1;
                    }
                }
                printf("subroll %-9s B%d S%d M%d K%d S%d H%d P%d\n", style_name(st), c[0], c[1], c[2], c[3], c[4], c[5], c[6]);
            }
            SET.rnd_style = (uint8_t)was;
        }
        else if (!strcmp(cmd, "keyroll")) {   /* keyroll N: every style, 25 times each: B S M rolled one at a time against two
                                               * lines holding the major scale on semitone N, and rolls of everything with a
                                               * bass whose voice's note 0 is E: sounding notes outside the one key */
            const int up = atoi(a), was = SET.rnd_style;
            int st, r, l, k, x, bad = 0, badall = 0, rolled = 0;
            for (st = 0; st < NSTYLES; st++) {
                SET.rnd_style = (uint8_t)st;
                for (r = 0; r < 25; r++) {
                    const int lane = r % 3, all = r >= 21;
                    const int voice[3] = {all || r % 2 ? 12 : 0, lane == 1 && r % 4 < 2 ? 6 : 0, 0};   /* MODAL CHORD VA */
                    int off[3] = {voice[0] == 12 ? 4 : 0, 0, 0}, n7 = 0;
                    pattern_clear(Q.cur_slot);
                    rnd_new_cuts();
                    rnd_kit();
                    for (l = 0; l < 3; l++) {
                        float *p = KIT(l, 0).p;
                        p[0] = 4; p[1] = (float)(HORT_PLAITS + voice[l]); p[2] = 0; p[4] = voice[l] == 6 ? 120.0f : 64.0f;
                        SHAPE(l, 0).tune = 0;
                    }
                    if (!all)
                        for (l = 0; l < 3; l++) {
                            static const int8_t SC[7] = {0, 2, 4, 5, 7, 9, 11};
                            if (l == lane) continue;
                            for (k = 0; k < 4 && n7 < 7; k++, n7++) {
                                step_t *s = trk_step_w(&S.pat[Q.cur_slot].t[l], k * 4);
                                *s = step_default(0);
                                s->pit = (int8_t)(SC[n7] + up - off[l]);
                            }
                        }
                    if (all) for (l = 0; l < NLANE; l++) rnd_track((TRK_PERC + l) % NLANE);
                    else rnd_track(lane);
                    for (l = 0; l < 3; l++) {          /* what sounds now (a tonal style swaps in its synths) */
                        const float *p = KIT(l, 0).p;
                        const int engine = p[0] > 3.5f && p[0] < 4.5f;
                        const int hz = !engine && p[1] > 1.0f ? (int)lrintf(12.0f * log2f(p[1] / 440.0f)) + 69 : 0;
                        off[l] = (engine ? ((int)p[1] - HORT_PLAITS == 12 ? 4 : 0) : hz % 12) + (int)lrintf(SHAPE(l, 0).tune);
                    }
                    if (!all) {
                        for (k = 0; k < STEPS; k++) {
                            const step_t *s = &trk_step(&S.pat[Q.cur_slot].t[lane], k)[0];
                            if (!s->on) continue;
                            rolled++;
                            for (x = 0; x < (voice[lane] == 6 && KIT(lane, 0).p[0] > 3.5f && KIT(lane, 0).p[0] < 4.5f ? 3 : 1); x++)
                                bad += !((0xAB5 >> ((((s->pit + off[lane] + (x == 1 ? 4 : x == 2 ? 7 : 0) - up) % 12) + 12) % 12)) & 1);
                        }
                    } else {
                        static const uint16_t SCALES[2] = {0xAB5, 0x9AD};
                        int m, root, least = 1000;
                        for (m = 0; m < 2; m++)
                            for (root = 0; root < 12; root++) {
                                const uint32_t kk = (SCALES[m] << root | SCALES[m] >> (12 - root)) & 0xFFF;
                                int out = 0;
                                for (l = 0; l < 3; l++)
                                    for (k = 0; k < STEPS; k++) {
                                        const step_t *s = &trk_step(&S.pat[Q.cur_slot].t[l], k)[0];
                                        if (s->on) out += !((kk >> (((s->pit + off[l]) % 12 + 12) % 12)) & 1);
                                    }
                                if (out < least) least = out;
                            }
                        badall += least;
                    }
                }
            }
            SET.rnd_style = (uint8_t)was;
            printf("keyroll %d: notes rolled %s, out of key %d, in rolls of everything %d\n", up, rolled > 500 ? "yes" : "no", bad, badall);
        }
        else if (!strcmp(cmd, "ev")) {      /* evolve: the changes in force, per track, and the die */
            int t, k, c[NLANE] = {0};
            for (t = 0; t < NLANE; t++) for (k = 0; k < STEPS; k++) c[t] += Q.ev[t][k].op != 0;
            printf("ev amt %d every %d face %d fill %d ops B%d S%d M%d DK%d DS%d DH%d DP%d\n", Q.ev_amt, 1 << Q.ev_every, Q.ev_face,
                   Q.ev_fill, c[0], c[1], c[2], c[3], c[4], c[5], c[6]);
        }
        else if (!strcmp(cmd, "touch")) { if (a[0] == '-' || n < 3) touch(-1, 0); else touch(atoi(a), atoi(b)); }
        else if (!strcmp(cmd, "pal")) { palette = atoi(a) % PL_NPAL; invert = atoi(b) & 1; }   /* look only (no UI): pal INDEX INVERT */
        else if (!strcmp(cmd, "stems")) { stems_watch = 1; eng_set_stems(atoi(a)); stem_pk[0] = stem_pk[1] = stem_pk[2] = stem_pk[3] = 0; }
        else if (!strcmp(cmd, "stempk")) printf("stems K %.3f S %.3f H %.3f P %.3f\n", (double)stem_pk[0], (double)stem_pk[1], (double)stem_pk[2], (double)stem_pk[3]);
        else if (!strcmp(cmd, "pat")) {           /* the notes of patterns 1 and 2 (K S H P), and what plays */
            int sl, t, st;
            printf("t=%u slot=%d song_pos=%d |", ms, Q.cur_slot, Q.song_pos);
            for (sl = 0; sl < 2; sl++) {
                printf(" P%d:", sl + 1);
                for (t = 0; t < 4; t++) {
                    unsigned m = 0;
                    for (st = 0; st < 16; st++) if (trk_step(&S.pat[sl].t[t], st)[0].on) m |= 1u << st;
                    printf(" %04x/%d", m, S.pat[sl].t[t].len);
                }
            }
            printf(" | pos:");
            for (t = 0; t < 4; t++) printf(" %d", CH[t].pos);
            printf(" tick%%16=%u\n", Q.tick_count % 16u);
        }
        else if (!strcmp(cmd, "songmode")) { /* song mode: on, the playing row and time through, the pattern, mutes */
            printf("song on=%d row=%d play=%d slot=%d mutes=%d%d%d%d/%x\n", S.song_on, song_row_playing() + 1,
                   Q.song_play, Q.cur_slot + 1, CH[0].mute, CH[1].mute, CH[2].mute, CH[3].mute, CH[3].smute);
        }
        else if (!strcmp(cmd, "plock")) {       /* plock LANE STEP TGT VAL, without playing anything; TGT "sound": VAL a preset */
            if (!strcmp(arg3, "sound")) lk_set_sound(Q.cur_slot, atoi(a), atoi(b) - 1, atoi(arg4));
            else lk_set(Q.cur_slot, atoi(a), atoi(b) - 1, atoi(arg3), atoi(arg4));
        }
        else if (!strcmp(cmd, "locks")) print_locks();
        else if (!strcmp(cmd, "tmix")) {     /* the track mixer: level pan drive reverb, K S H P */
            int c;
            printf("tmix");
            for (c = 0; c < NTRK; c++) printf(" %c=%d/%d/%d/%d%s", TRK_LETTERS[c], MX.tmix[c].lev, MX.tmix[c].pan, MX.tmix[c].drive, MX.tmix[c].verb, MX.tmix[c].dly ? "+dly" : "");
            for (c = 0; c < 4; c++) printf(" D-%c=%d/%d/%d/%d", PART_LETTERS[c], MX.pmix[c].lev, MX.pmix[c].pan, MX.pmix[c].drive, MX.pmix[c].verb);
            printf("\n");
        }
        else if (!strcmp(cmd, "stat")) printf("t=%u playing=%d page=%d slot=%d bpm=%d peak=%.3f erases=%d play_erases=%d rt=%d bg=%d wait=%d brk=%d tick=%u dirty=%d toast='%s'\n", ms, Q.playing, U.page,
                                            Q.cur_slot, S.bpm, (double)peak, erases, play_erases, rt_writes, U.bg, U.save_slot, Q.brk, (unsigned)Q.tick_count, U.dirty, U.toast_on ? U.toast : "");
        else { fprintf(stderr, "bad line: %s\n", line); return 2; }
    }
    wav_end();
    fclose(sf);
    return 0;
}
