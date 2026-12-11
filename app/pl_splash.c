/* SPDX-License-Identifier: GPL-3.0-only
 * DreamLoop FM (a Sleepy Circuits fork of PlayLoop FM): the boot sequence, 4 s, white on black. The Sleepy face draws
 * itself while it turns once, slowly, and comes to rest upright; on the FM-1 the white keys light one by one, the
 * playhead then runs the groove over them and plays a little pentatonic run, then on the downbeat (kick and clap) the
 * wordmark appears letter by letter, a small raised FM after it, the two lines under it spaced to its width. Reveal:
 * six bands slide off sideways. Any key skips. */
#include "pl_ui.h"
#include "pl_gfx.h"
#include "pl_port.h"

#define T_REVEAL 178.0f                  /* in 20 ms units: 3.56 s, the app shows through (2.0.2: the finished logo stands 1 s) */
#define T_END 200.0f                     /* 4.0 s */
#define T_CUBES 4.0f
#define FLY 30.0f
#define T_GROOVE 52.0f
#define T_HIT 86.0f
#define CXS 120                          /* the face: its middle and radius */
#define CYS 72
#define FACE_R 52.0f
#define T_FACE 4.0f
#define T_TURNED 108.0f                  /* upright again (the wordmark comes at T_HIT + 4) */

#define NWORD 9                          /* DREAMLOOP */
#define WORD_W (NWORD * 4 - 1 + 2)       /* .. in the font's units: its M is 5 wide, not 3 */
static const uint8_t GROOVE[16] = {1, 0, 1, 0, 1, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 1};
static float DLY[16];                    /* when white key i lights */
static float f;                          /* the timeline, 20 ms units */
static uint32_t t0;
static int active;

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static float ease_out(float t) { float u = 1.0f - t; return 1.0f - u * u * u; }
static float expo_out(float t) { return t >= 1.0f ? 1.0f : 1.0f - pl_exp2f(-10.0f * t); }
static float ease_in(float t) { return t * t * t; }
static float phase(float a, float b) { return clamp01((f - a) / (b - a)); }

void splash_start(uint32_t ms)
{
    int i;
    for (i = 0; i < 16; i++) DLY[i] = (float)(i / 4) * 3.0f + (float)(i % 4) * 1.5f;
    t0 = ms;
    f = 0.0f;
    active = 1;
}

int splash_active(void) { return active; }

/* The Sleepy face, from the logo's own drawing (SleepyLogoNoWords.svg: a circle of radius 215.3 and two closed eyes,
 * each a cubic curve; the points here are from the circle's middle), drawn with a round 3 px pen, turned by cs, sn */
static const float EYE[2][8] = {{-48.0f, -42.1f, -79.5f, -12.0f, -129.3f, -13.2f, -159.3f, -44.6f},
                                {159.6f, -42.1f, 128.1f, -12.0f, 78.3f, -13.2f, 48.3f, -44.6f}};

static void pen(float x, float y)
{
    int px = (int)pl_floorf(x), py = (int)pl_floorf(y);
    g_fill(px - 1, py, 3, 1, C_PAPER);
    g_fill(px, py - 1, 1, 3, C_PAPER);
}

static void face(float turn, float ring, float eyes)     /* turn in radians; ring, eyes: how much is drawn, 0..1 */
{
    float cs = pl_cosf(turn), sn = pl_sinf(turn), k = FACE_R / 215.3f;
    int i, e, n = (int)(360.0f * ring);
    for (i = 0; i <= n && ring > 0.0f; i++) {            /* (from the top, round with the turn) */
        float a = (float)i / 360.0f * PL_TWO_PI + turn - 0.25f * PL_TWO_PI;
        pen((float)CXS + pl_cosf(a) * FACE_R + 0.5f, (float)CYS + pl_sinf(a) * FACE_R + 0.5f);
    }
    for (e = 0; e < 2 && eyes > 0.0f; e++) {
        const float *c = EYE[e];
        n = (int)(40.0f * eyes);
        for (i = 0; i <= n; i++) {
            float t = (float)i / 40.0f, u = 1.0f - t;
            float b0 = u * u * u, b1 = 3.0f * u * u * t, b2 = 3.0f * u * t * t, b3 = t * t * t;
            float x = (b0 * c[0] + b1 * c[2] + b2 * c[4] + b3 * c[6]) * k;
            float y = (b0 * c[1] + b1 * c[3] + b2 * c[5] + b3 * c[7]) * k;
            pen((float)CXS + x * cs - y * sn + 0.5f, (float)CYS + x * sn + y * cs + 0.5f);
        }
    }
}

static void wide_m(int x, int y, int sc)         /* the small font's 3 wide M reads as an H this big */
{
    static const uint8_t ROW[5] = {0x11, 0x1B, 0x15, 0x11, 0x11};
    int r, k;
    for (r = 0; r < 5; r++)
        for (k = 0; k < 5; k++)
            if (ROW[r] >> (4 - k) & 1) g_fill(x + k * sc, y + r * sc, sc, sc, C_PAPER);
}

static void draw_frame(void)
{
    static const char *WORD = "DREAMLOOP", *TAG = "DREAM MACHINE\nFOR THE FM-1";  /* 13 and 12: both spread to the wordmark's width */
    int i;
    g_clear(C_INK);
    {   /* the version, small, bottom middle (2.0.2): which firmware this is, at a glance */
        const char *v = plat_version();
        char b[16];
        int n = 0;
        while (*v && !(*v >= '0' && *v <= '9')) v++;               /* "PLAYLOOP FM 2.0.2": from the first digit */
        while (*v && *v != ' ' && n < 15) b[n++] = *v++;
        b[n] = 0;
        g_caps_c(b, GW / 2, 225, 1, C_PAPER);
    }
    {   /* one slow turn, easing in and out */
        float t = phase(T_FACE, T_TURNED), turn = t * t * (3.0f - 2.0f * t) * PL_TWO_PI;
        face(turn, ease_out(phase(T_FACE, T_FACE + 36.0f)), phase(T_FACE + 20.0f, T_FACE + 36.0f));
    }
    if (f >= T_HIT + 4) {                          /* the wordmark, letter by letter */
        int ws = 4, wx = (GW - WORD_W * ws) / 2, wy = 140;
        int lx = wx;
        for (i = 0; i < NWORD; lx += (WORD[i] == 'M' ? 6 : 4) * ws, i++) {
            float t = phase(T_HIT + 4 + i * 2, T_HIT + 10 + i * 2);
            if (t > 0.0f) {
                int y = wy + (int)((1.0f - expo_out(t)) * 3.0f + 0.5f);
                char ch[2] = {WORD[i], 0};
                if (WORD[i] == 'M') wide_m(lx, y, ws);
                else g_caps(ch, lx, y, ws, C_PAPER);
            }
        }
        {
            int lw = (int)(WORD_W * ws * expo_out(phase(T_HIT + 18, T_HIT + 32)) + 0.5f);
            if (lw > 0) g_fill(wx, wy + 5 * ws + 7, lw, 1, C_PAPER);
        }
        {   /* a small FM, raised, after the wordmark (2.0.2) */
            float t = phase(T_HIT + 20, T_HIT + 26);
            if (t > 0.0f) g_caps("FM", wx + WORD_W * ws + 4, wy + (int)((1.0f - expo_out(t)) * 3.0f + 0.5f), 2, C_PAPER);
        }
        {   /* the two lines typed out, spaced to the wordmark's width (2.0.2) */
            int n = (int)((f - (T_HIT + 20)) / 0.6f), k = 0, line = 0, col = 0, w = WORD_W * ws;
            const char *c;
            for (c = TAG; *c && k < n; c++, k++) {
                if (*c == '\n') { line++; col = 0; continue; }
                {
                    char ch[2] = {*c, 0};
                    int gaps = line ? 11 : 12;
                    int x = wx + (col * (w - 6) * 2 + gaps) / (2 * gaps), y = wy + 5 * ws + 14 + line * 14;
                    if (*c == 'M') wide_m(x - 2, y, 2);
                    else g_caps(ch, x, y, 2, C_PAPER);
                }
                col++;
            }
        }
    }
}

static void boot_leds(void)
{
    int i, step = f >= T_GROOVE ? (int)((f - T_GROOVE) / 2.0f) : -1;
    for (i = 0; i < NLEDS; i++) pl_leds[i] = LED_OFF;
    for (i = 0; i < 16; i++) {
        float t = (f - T_CUBES - DLY[i]) / FLY;
        uint8_t *l = &pl_leds[NBTN + WHITE_KEY[i]];
        if (t >= 1.0f) *l = LED_GLOW;
        if (t >= 1.0f && f - (T_CUBES + DLY[i] + FLY) < 3.0f) *l = LED_ON;
        if (step >= i && GROOVE[i] && f < T_HIT) *l = LED_MID;
        if (step == i && f < T_HIT) *l = LED_ON;
        if (f >= T_HIT && f < T_HIT + 6) *l = LED_ON;
    }
    if (f >= T_HIT) for (i = 0; i < NBTN; i++) pl_leds[i] = f < T_HIT + 6 ? LED_ON : LED_GLOW;
}

/* returns 0 while the splash owns the screen, 1 while the app shows through (draw it, then
 * splash_overlay), 2 when it is over */
int splash_update(uint32_t ms, int any_key)
{
    f = pl_u2f(ms - t0) / 20.0f;
    if (any_key && f < T_REVEAL) { t0 = ms - pl_f2u(T_REVEAL * 20.0f); f = T_REVEAL; }
    if (f >= T_END) { active = 0; return 2; }
    if (f >= T_REVEAL) return 1;
    boot_leds();
    draw_frame();
    return 0;
}

void splash_overlay(void)                    /* six bands slide off to alternating sides */
{
    float a = f - T_REVEAL;
    int b;
    for (b = 0; b < 6; b++) {
        float t = ease_in(clamp01((a - b * 1.5f) / 13.0f));
        if (t < 1.0f) {
            int dir = (b % 2 == 0) ? -1 : 1, x = (int)pl_floorf(dir * t * 250.0f + 0.5f);
            g_fill(x, b * 40, GW, 40, C_INK);
        }
    }
}
