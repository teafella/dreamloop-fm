#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pl_app.h"
#include "pl_lxr.h"
#define SRATE 44100
#define N 66150
static float L[64], R[64];
static void run(float *out, int n) { int i, k; for (i = 0; i < n; i += 64) { eng_render(L, R, 64); for (k = 0; k < 64 && i + k < n; k++) out[i + k] = 0.5f * (L[k] + R[k]); } }
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
static void note_from_clean(const step_t *st, float *out)
{
    static float *sh;
    if (!sh) sh = mmap(0, N * sizeof(float), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    fflush(stdout);
    if (!fork()) { eng_init(SRATE); kit_send_all(); seq_trigger(0, st, eng_now() + 64, 1.0f); run(sh, N); _exit(0); }
    wait(0);
    memcpy(out, sh, N * sizeof(float));
}
int main(int argc, char **argv)
{
    static float out[N];
    extern void harness_init(void);
    FILE *f;
    harness_init();
    if (!strcmp(argv[1], "presets")) {
        int idx, total = LAB_NF + lxr_preset_count();
        f = fopen(argv[2], "wb");
        fwrite(&total, 4, 1, f);
        for (idx = 0; idx < total; idx++) {
            sound_t v; char name[16] = {0}; step_t st; int meta[2];
            memset(&v, 0, sizeof v);
#ifdef NEWAPI
            lab_list_params(idx, v.p, v.x);
#else
            lab_list_params(idx, v.p);
#endif
            lab_list_name(idx, name, 16);
            eng_init(SRATE);
            KIT(0, 0) = v; kit_send_all();
            st = step_default(0);
            seq_trigger(0, &st, eng_now() + 64, 1.0f);
            run(out, N);
            meta[0] = (int)(v.p[0] + 0.5f); meta[1] = (int)(v.p[1] + 0.5f);
            fwrite(name, 16, 1, f); fwrite(meta, 4, 2, f); fwrite(out, 4, N, f);
        }
        fclose(f);
    } else if (!strcmp(argv[1], "effect")) {   /* every control on every preset: is it heard, and a lock on it */
#ifdef NEWAPI
        static float base[N];
        static const char *const KN[5] = {"classic", "synth", "engine", "acid", "lxr"};
        int bad[5][8] = {{0}}, lbad[5][8] = {{0}}, cnt[5] = {0}, idx, e, i, total = LAB_NF + lxr_preset_count(), worst = 0;
        float peak = 0;
        for (idx = 0; idx < total; idx++) {
            sound_t v; step_t st; int kind;
            memset(&v, 0, sizeof v);
            lab_list_params(idx, v.p, v.x);
            kind = lab_synth(v.p) ? 1 : lab_lxr(v.p) ? 4 : lab_engine(v.p) ? (lab_model(v.p) == HORT_ACID ? 3 : 2) : 0;
            cnt[kind]++;
            for (e = 0; e < 8; e++) {
                int lock;
                /* what the control needs in order to matter */
                sound_t from = v;
                KIT(0, 0) = v;
                if (e == EV_CUT || e == EV_RES || e == EV_ENV) {   /* a filter that is on, half way */
                    envview_t w; env_view(&KIT(0, 0), &w);
                    if (w.type == 6) for (i = 0; i < 7; i++) env_set(0, 0, EV_TYPE, -1);
                    env_view(&KIT(0, 0), &w);
                    if (w.hz > 3000.0f) env_set(0, 0, EV_CUT, -40);
                }
                if (e == EV_REL) env_set(0, 0, EV_SUS, 30);
                from = KIT(0, 0);
                st = step_default(0);
                eng_init(SRATE); kit_send_all(); seq_trigger(0, &st, eng_now() + 64, 1.0f); run(base, N);
                for (lock = 0; lock < 2; lock++) {
                    const int d = e == EV_TYPE ? ((from.p[0] > 0 && 0) ? 1 : 1) : e == EV_ENV ? 30 : e == EV_RES ? 60 : e == EV_CUT ? -24 : e == EV_DEC ? -12 : 24;
                    float diff = 0, ref = 1e-9f;
                    KIT(0, 0) = from;
                    memset(S.pat[0].lk, 0, sizeof S.pat[0].lk);
                    if (!lock) {
                        env_set(0, 0, e, d);
                        if (e == EV_TYPE && !memcmp(&KIT(0, 0), &from, sizeof from)) env_set(0, 0, e, -1);
                    } else {
                        S.pat[0].t[0].s[0] = st; S.pat[0].t[0].s[0].on = 1;
                        lk_set(0, 0, 0, env_target(from.p, e), e == EV_CUT || e == EV_DEC ? -40 : e == EV_TYPE ? 8 : 40);
                        if (e == EV_TYPE) { envview_t w; env_view(&from, &w); if (env_ftype_at(&from) == 6) lk_set(0, 0, 0, env_target(from.p, e), -8); }
                    }
                    eng_init(SRATE); kit_send_all();
                    seq_trigger(0, lock ? &S.pat[0].t[0].s[0] : &st, eng_now() + 64, 1.0f); run(out, N);
                    for (i = 0; i < N; i++) { diff += (out[i] - base[i]) * (out[i] - base[i]); ref += base[i] * base[i]; if (out[i] > peak) peak = out[i]; if (!(out[i] == out[i]) || out[i] > 8.0f || out[i] < -8.0f) worst++; }
                    if (diff / ref < 1e-5f && getenv("WHY") && atoi(getenv("WHY")) == e && (kind == 4 || kind == 2)) { float q[18]; uint8_t x[8]; char nm[16]; memcpy(q, from.p, sizeof q); memcpy(x, from.x, 8); eng_preview(q, x, EM_VDEC, -0.8f); lab_list_name(idx, nm, 16); printf("why %s %s lock %d: type %d decay %d -> %d rep %d model %d p3 %g\n", KN[kind], nm, lock, kind == 4 ? lxr_type(from.p) : -1, kind == 4 ? lxr_get(from.p, LXR_P_DECAY) : -1, kind == 4 ? lxr_get(q, LXR_P_DECAY) : -1, kind == 4 ? lxr_get(from.p, LXR_P_REPEAT) : -1, kind == 2 ? lab_model(from.p) : -1, (double)from.p[3]); }
                    if (diff / ref < 1e-5f) { if (lock) lbad[kind][e]++; else bad[kind][e]++; }
                }
            }
        }
        printf("no effect (of presets): cut res type env atk dec sus rel\n");
        for (i = 0; i < 5; i++) {
            printf("%-8s %4d  knob:", KN[i], cnt[i]); for (e = 0; e < 8; e++) printf(" %3d", bad[i][e]);
            printf("   lock:"); for (e = 0; e < 8; e++) printf(" %3d", lbad[i][e]); printf("\n");
        }
        printf("peak %.2f, bad samples %d\n", peak, worst);
#endif
    } else if (!strcmp(argv[1], "types")) {   /* bell, comb, formant on every preset */
        static float base[N];
        static const char *const KN[5] = {"classic", "synth", "engine", "acid", "lxr"};
        int idx, t, i, total = LAB_NF + lxr_preset_count(), wrong = 0, broken = 0;
        int silent[5][10] = {{0}}, same[5][10] = {{0}}, lsame[5][10] = {{0}}, cnt[5] = {0};
        float lvl[5][10] = {{0}}, mx[5][10] = {{0}}, peak = 0;
        int nl[5][10] = {{0}};
        for (idx = 0; idx < total; idx++) {
            sound_t v, off; step_t st = step_default(0); int kind; float eb = 0;
            memset(&v, 0, sizeof v);
            lab_list_params(idx, v.p, v.x);
            kind = lab_synth(v.p) ? 1 : lab_lxr(v.p) ? 4 : lab_engine(v.p) ? (lab_model(v.p) == HORT_ACID ? 3 : 2) : 0;
            cnt[kind]++;
            KIT(0, 0) = v;
            for (i = 0; i < 200; i++) { envview_t w; env_view(&KIT(0, 0), &w); if (w.hz > 900) env_set(0, 0, EV_CUT, -1); else if (w.hz < 600) env_set(0, 0, EV_CUT, 1); else break; }
            for (i = 0; i < 14; i++) env_set(0, 0, EV_TYPE, 1);        /* off (after the cutoff: turning it switches a filter on) */
            off = KIT(0, 0);
            memset(S.pat[0].lk, 0, sizeof S.pat[0].lk);
            eng_init(SRATE); kit_send_all(); seq_trigger(0, &st, eng_now() + 64, 1.0f); run(base, N);
            for (i = 0; i < N; i++) eb += base[i] * base[i];
            for (t = 0; t < 10; t++) {
                int lock;
                for (lock = 0; lock < 2; lock++) {
                    float diff = 0, en = 0, pk = 0; envview_t w;
                    KIT(0, 0) = off;
                    memset(S.pat[0].lk, 0, sizeof S.pat[0].lk);
                    if (!lock) {
                        for (i = 0; i < 10 - t; i++) env_set(0, 0, EV_TYPE, -1);
                        env_view(&KIT(0, 0), &w); if (w.type != 3 + t) wrong++;
                    } else {
                        const int val = (int)floorf((float)(t - 10) * (50.0f / 13.0f) + 0.5f);
                        float q[18]; uint8_t x[ENG_NX]; sound_t pv;
                        S.pat[0].t[0].s[0] = st; S.pat[0].t[0].s[0].on = 1;
                        lk_set(0, 0, 0, env_target(off.p, EV_TYPE), val);
                        pv = off; memcpy(q, pv.p, sizeof q); memcpy(x, pv.x, ENG_NX); eng_preview(q, x, EM_VTYPE, (float)val / 50.0f);
                        memcpy(pv.p, q, sizeof q); memcpy(pv.x, x, ENG_NX); env_view(&pv, &w); if (w.type != 3 + t) wrong++;
                    }
                    eng_init(SRATE); kit_send_all();
                    seq_trigger(0, lock ? &S.pat[0].t[0].s[0] : &st, eng_now() + 64, 1.0f); run(out, N);
                    for (i = 0; i < N; i++) { diff += (out[i] - base[i]) * (out[i] - base[i]); en += out[i] * out[i]; if (fabsf(out[i]) > pk) pk = fabsf(out[i]); if (!(out[i] == out[i]) || fabsf(out[i]) > 8.0f) broken++; }
                    if (pk > peak) peak = pk;
                    if (lock) { if (diff / (eb + 1e-9f) < 1e-5f) lsame[kind][t]++; continue; }
                    if (diff / (eb + 1e-9f) < 1e-5f) same[kind][t]++;
                    if (en < 1e-5f * eb) silent[kind][t]++;
                    else if (eb > 1e-6f) { const float db = 10.0f * log10f(en / eb); lvl[kind][t] += db; nl[kind][t]++; if (db > mx[kind][t]) mx[kind][t] = db; }
                }
            }
        }
        printf("          n    unchanged(knob/lock) bell comb U O A E I,  silent,  level vs off mean/max dB\n");
        for (i = 0; i < 5; i++) {
            printf("%-8s %4d  ", KN[i], cnt[i]);
            for (t = 0; t < 10; t++) printf(" %d/%d", same[i][t], lsame[i][t]);
            printf("   silent %d  ", silent[i][0] + silent[i][1] + silent[i][2] + silent[i][3] + silent[i][4] + silent[i][5] + silent[i][6]);
            for (t = 0; t < 10; t++) printf("  %+.1f/%+.1f", nl[i][t] ? lvl[i][t] / nl[i][t] : 0, mx[i][t]);
            printf("\n");
        }
        printf("peak %.2f, bad samples %d, wrong type shown %d\n", peak, broken, wrong);
    } else if (!strcmp(argv[1], "slide")) {   /* two notes an octave apart, with and without slide, on every preset */
        static float a[N], b[N];
        static const char *const KN[5] = {"classic", "synth", "engine", "acid", "lxr"};
        int idx, i, total = LAB_NF + lxr_preset_count(), broken = 0, same[5] = {0}, first[5] = {0}, cnt[5] = {0};
        float peak = 0;
        for (idx = 0; idx < total; idx++) {
            sound_t v; step_t s0 = step_default(0), s1; int kind, pass; float diff = 0, ref = 1e-9f, d1 = 0;
            memset(&v, 0, sizeof v);
            lab_list_params(idx, v.p, v.x);
            kind = lab_synth(v.p) ? 1 : lab_lxr(v.p) ? 4 : lab_engine(v.p) ? (lab_model(v.p) == HORT_ACID ? 3 : 2) : 0;
            cnt[kind]++;
            KIT(0, 0) = v;
            s1 = s0; s1.pit = 12;
            for (pass = 0; pass < 2; pass++) {
                float *o = pass ? b : a;
                eng_init(SRATE); kit_send_all();
                eng_set_slide(0, pass && !getenv("OFF") ? 0.7f : 0.0f);
                seq_trigger(0, &s0, eng_now() + 64, 1.0f); run(o, 8192);
                if (pass) for (i = 0; i < 8192; i++) d1 += (o[i] - a[i]) * (o[i] - a[i]);
                seq_trigger(0, &s1, eng_now() + 64, 1.0f); run(o + 8192, N - 8192);
            }
            if (d1 > 1e-9f) first[kind]++;
            for (i = 8192; i < N; i++) { diff += (a[i] - b[i]) * (a[i] - b[i]); ref += a[i] * a[i]; if (fabsf(b[i]) > peak) peak = fabsf(b[i]); if (!(b[i] == b[i]) || fabsf(b[i]) > 8.0f) broken++; }
            if (diff / ref < 1e-4f) same[kind]++;
        }
        for (i = 0; i < 5; i++) printf("%-8s %4d  second note unchanged by slide: %d   first note changed: %d\n", KN[i], cnt[i], same[i], first[i]);
        printf("peak %.2f, bad samples %d\n", peak, broken);
    } else if (!strcmp(argv[1], "pitch")) {   /* the second note's pitch over time, slide off / on */
        static float o[N];
        int idx, i, pass, total = LAB_NF + lxr_preset_count(), shown[5] = {0};
        static const char *const KN[5] = {"classic", "synth", "engine", "acid", "lxr"};
        for (idx = 0; idx < total; idx++) {
            sound_t v; step_t s0 = step_default(0), s1; int kind, w; char nm[16];
            double hz[2][5];
            int good = 1;
            memset(&v, 0, sizeof v);
            lab_list_params(idx, v.p, v.x);
            kind = lab_synth(v.p) ? 1 : lab_lxr(v.p) ? 4 : lab_engine(v.p) ? (lab_model(v.p) == HORT_ACID ? 3 : 2) : 0;
            if (shown[kind] >= 3) continue;
            if (!v.x[X_SUS]) v.x[X_SUS] = 100, v.x[X_REL] = 60;
            KIT(0, 0) = v;
            s1 = s0; s1.pit = 12; s0.len = s1.len = 12;
            for (pass = 0; pass < 2; pass++) {
                eng_init(SRATE); kit_send_all();
                eng_set_slide(0, pass ? 1.0f : 0.0f);                 /* about a second */
                seq_trigger(0, &s0, eng_now() + 64, 1.0f); run(o, 8192);
                seq_trigger(0, &s1, eng_now() + 64, 1.0f); run(o, N);
                for (w = 0; w < 5; w++) {
                    static const int AT[5] = {600, 4000, 9000, 18000, 36000};
                    int lag, best = 0; double bv = 0;
                    for (lag = 40; lag < 1400; lag++) {
                        double xy = 0, xx = 1e-12, yy = 1e-12, r;
                        for (i = AT[w]; i < AT[w] + 2800; i++) { xy += o[i] * o[i + lag]; xx += o[i] * o[i]; yy += o[i + lag] * o[i + lag]; }
                        r = xy / sqrt(xx * yy);
                        if (r > bv + 0.02) { bv = r; best = lag; }
                    }
                    hz[pass][w] = best ? (double)SRATE / best : 0;
                    if (!pass && (bv < 0.9 || (w && fabs(hz[0][w] / hz[0][0] - 1) > 0.03))) good = 0;   /* a steady, clear pitch only */
                }
            }
            if (!good) continue;
            shown[kind]++;
            lab_list_name(idx, nm, 16);
            printf("%-8s %-12s off:", KN[kind], nm); for (w = 0; w < 5; w++) printf(" %5.0f", hz[0][w]);
            printf("   slide:"); for (w = 0; w < 5; w++) printf(" %5.0f", hz[1][w]); printf("  Hz\n");
        }
    } else if (!strcmp(argv[1], "forms")) {   /* does the song use a filter type from 7 up? */
        static uint8_t b[65536]; int len, n, i, c = 0;
        f = fopen(argv[2], "rb"); len = (int)fread(b, 1, sizeof b, f); fclose(f); store_song_decode(b, len);
        for (n = 0; n < SLOTS; n++) for (i = 0; i < 16; i++) if (S.kit[n][i / 4][i % 4].x[X_FTYPE] >= 7) { c++; if (S.kown[n]) { envview_t w; env_view(&S.kit[n][i / 4][i % 4], &w); printf("P%02d track %d sound %d: type %d cutoff %.0f Hz %.12s\n", n + 1, i / 4, i % 4, S.kit[n][i / 4][i % 4].x[X_FTYPE], w.hz, S.kit[n][i / 4][i % 4].name); } }
        printf("formant sounds: %d\n", c);
    } else if (!strcmp(argv[1], "f2")) {   /* filter 2 on every preset: heard, never silent or broken, locks too */
        static float base[N], got[N];
        int idx, t, i, total = LAB_NF + lxr_preset_count(), broken = 0, wrong = 0, same[6] = {0}, silent[6] = {0}, lsame[6] = {0}, cnt = 0;
        float peak = 0;
        for (idx = 0; idx < total; idx++) {
            sound_t v, was; memset(&v, 0, sizeof v); lab_list_params(idx, v.p, v.x);
            step_t st; st = step_default(0);
            KIT(0, 0) = v; was = v;
            if (!lab_synth(v.p) && !lab_lxr(v.p) && !lab_engine(v.p)) continue;      /* (a classic drum: its noise filter) */
            cnt++;
            eng_init(SRATE); kit_send_all(); memset(S.pat[0].lk, 0, sizeof S.pat[0].lk); seq_trigger(0, &st, eng_now() + 64, 1.0f); run(base, N);
            for (t = 0; t < 6; t++) {
                int lock;
                for (lock = 0; lock < 2; lock++) {
                    float d = 0, en = 0, eb = 0;
                    KIT(0, 0) = was; memset(S.pat[0].lk, 0, sizeof S.pat[0].lk);
                    for (i = 0; i < 30; i++) env_set(0, 0, EV_CUT2, -1);
                    for (i = 0; i < 20; i++) env_set(0, 0, EV_RES2, 1);
                    for (i = 0; i < 7; i++) env_set(0, 0, EV_TYPE2, 1);   /* off */
                    if (!lock) {
                        for (i = 0; i < 6 - t; i++) env_set(0, 0, EV_TYPE2, -1);
                        if (env_f2type_at(&KIT(0, 0)) != t) wrong++;
                    } else {
                        S.pat[0].t[0].s[0] = st; lk_set(0, 0, 0, LT_F2TYPE, (int)floorf((float)(t - 6) * 50.0f / 6.0f + 0.5f));
                    }
                    eng_init(SRATE); kit_send_all(); seq_trigger(0, &st, eng_now() + 64, 1.0f); run(got, N);
                    for (i = 0; i < N; i++) {
                        if (!(got[i] == got[i]) || fabsf(got[i]) > 4) broken++;
                        if (fabsf(got[i]) > peak) peak = fabsf(got[i]);
                        d += (got[i] - base[i]) * (got[i] - base[i]); en += got[i] * got[i]; eb += base[i] * base[i];
                    }
                    if (d / (eb + 1e-9f) < 1e-5f) { if (lock) lsame[t]++; else same[t]++; }
                    if (!lock && en < 1e-5f * eb) silent[t]++;
                }
            }
        }
        printf("filter 2 on %d presets (low band high bell loshelf hishelf)\nunchanged knob", cnt);
        for (t = 0; t < 6; t++) printf(" %d", same[t]);
        printf(", lock"); for (t = 0; t < 6; t++) printf(" %d", lsame[t]);
        printf(", silent"); for (t = 0; t < 6; t++) printf(" %d", silent[t]);
        printf("\npeak %.2f, bad samples %d, wrong type %d\n", peak, broken, wrong);
    } else if (!strcmp(argv[1], "e2")) {   /* envelope 2 to every destination on every preset */
        static float base[N], got[N];
        static const char *const KN[6] = {"classic", "synth", "engine", "plaits", "acid", "lxr"};
        int idx, d, i, total = LAB_NF + lxr_preset_count(), broken = 0, cnt[6] = {0}, same[6][E2_N] = {{0}}, sil[E2_N] = {0};
        float peak = 0;
        for (idx = 0; idx < total; idx++) {
            sound_t v; memset(&v, 0, sizeof v); lab_list_params(idx, v.p, v.x);
            step_t st; int kind; float eb = 0; if (getenv("ONE") && idx != atoi(getenv("ONE"))) continue; st = step_default(0);
            kind = lab_synth(v.p) ? 1 : lab_lxr(v.p) ? 5 : lab_engine(v.p) ? (lab_model(v.p) == HORT_ACID ? 4 : lab_model(v.p) >= HORT_PLAITS ? 3 : 2) : 0;
            cnt[kind]++;
            KIT(0, 0) = v; KIT(0, 0).x[X_E2DEST] = E2_OFF + 1;
            note_from_clean(&st, base);
            for (i = 0; i < N; i++) eb += base[i] * base[i];
            for (d = 1; d < E2_N; d++) {
                float df = 0, en = 0;
                KIT(0, 0) = v; KIT(0, 0).x[X_E2DEST] = (uint8_t)(d + 1); KIT(0, 0).x[X_E2DEC] = 60; KIT(0, 0).x[X_E2DEP] = 90;
                note_from_clean(&st, got);
                for (i = 0; i < N; i++) {
                    if (!(got[i] == got[i]) || fabsf(got[i]) > 4) broken++;
                    if (fabsf(got[i]) > peak) peak = fabsf(got[i]);
                    df += (got[i] - base[i]) * (got[i] - base[i]); en += got[i] * got[i];
                }
                if (df / (eb + 1e-9f) < 1e-5f) same[kind][d]++;
                if (getenv("WHO") && df / (eb + 1e-9f) < 1e-5f) {
                    char nm[16] = {0}; lab_list_name(idx, nm, 16);
                    if (kind == 1 && (d == E2_LEVEL || d == E2_RES1)) printf("  synth %s dest %d energy %g\n", nm, d, (double)eb);
                    if (kind == 5 && d == E2_RES1) printf("LXR %d %d %d\n", lxr_get(v.p, LXR_P_FTYPE), lxr_get(v.p, LXR_P_CUTOFF), lxr_get(v.p, LXR_P_RESO));
                    if (kind == 5 && d == E2_LEVEL) printf("  lxr %s energy %g\n", nm, (double)eb);
                }
                
                if (en < 1e-5f * eb) sil[d]++;
            }
        }
        printf("unchanged per destination: cut1 res1 cut2 res2 pitch level pan drive noise timbre harm morph eqhz eqdb color sub amount rate\n");
        for (i = 0; i < 6; i++) { printf("%-8s %4d ", KN[i], cnt[i]); for (d = 1; d < E2_N; d++) printf(" %4d", same[i][d]); printf("\n"); }
        printf("silent:"); for (d = 1; d < E2_N; d++) printf(" %d", sil[d]);
        printf("\npeak %.2f, bad samples %d\n", peak, broken);
    } else if (!strcmp(argv[1], "live")) {   /* which knobs change a note while it sounds */
        static float base[N], got[N];
        static uint32_t lxr[LXR_NTYPE], cont[LXR_NTYPE];
        static uint8_t hk[HORT_PLAITS];
        int idx, j, i, sg, total = LAB_NF + lxr_preset_count(), m;
        for (idx = 0; idx < total + HORT_PLAITS; idx++) {
            sound_t v; step_t st; int nk, isl; float eb = 0;
            memset(&v, 0, sizeof v);
            if (idx < total) lab_list_params(idx, v.p, v.x);
            else {                                    /* every model at its own values */
                m = idx - total;
                if (!hort_usable(m)) continue;
                v.p[0] = 4; v.p[1] = (float)m; v.p[17] = 1.0f;
                for (j = 0; j < HORT_NKNOB; j++) v.p[2 + j] = (float)hort_knob(m, j)->def;
            }
            isl = lab_lxr(v.p);
            if (!isl && !(lab_engine(v.p) && lab_model(v.p) < HORT_PLAITS)) continue;
            st = step_default(0);
            KIT(0, 0) = v; KIT(0, 0).x[X_E2DEST] = E2_OFF + 1; note_from_clean(&st, base);
            for (i = 0; i < N; i++) eb += base[i] * base[i];
            nk = isl ? LXR_NPARAM : HORT_NKNOB;
            for (j = isl ? 0 : 2; j < nk; j++) {
                int t = isl ? lxr_type(v.p) : lab_model(v.p);
                if (isl) { if (lxr_param(t, j)->label[0] == '-' || lxr_param(t, j)->names) continue; cont[t] |= 1u << j; if ((lxr[t] >> j) & 1) continue; }
                else if ((hk[t] >> j) & 1) continue;
                for (sg = -1; sg <= 1; sg += 2) {
                    float df = 0;
                    KIT(0, 0) = v; KIT(0, 0).x[X_E2DEST] = (uint8_t)(E2_XKNOB + j); KIT(0, 0).x[X_E2DEC] = 90; KIT(0, 0).x[X_E2DEP] = (uint8_t)(int8_t)(sg * 100);
                    note_from_clean(&st, got);
                    for (i = 0; i < N; i++) df += (got[i] - base[i]) * (got[i] - base[i]);
                    if (df > 1e-3f * eb) { if (isl) lxr[t] |= 1u << j; else hk[t] |= (uint8_t)(1 << j); break; }
                }
            }
        }
        printf("static const uint32_t E2_LIVE_LXR[LXR_NTYPE] = {0x%08xu, 0x%08xu, 0x%08xu, 0x%08xu};\n", lxr[0], lxr[1], lxr[2], lxr[3]);
        printf("static const uint8_t E2_LIVE_HORT[HORT_PLAITS] = {");
        for (m = 0; m < HORT_PLAITS; m++) printf("%d%s", hk[m], m + 1 < HORT_PLAITS ? ", " : "};\n");
        for (m = 0; m < LXR_NTYPE; m++) {
            printf("# %s live:", lxr_type_name(m)); for (j = 0; j < LXR_NPARAM; j++) if ((lxr[m] >> j) & 1) printf(" %s", lxr_param(m, j)->label);
            printf(" | not:"); for (j = 0; j < LXR_NPARAM; j++) if (((cont[m] & ~lxr[m]) >> j) & 1) printf(" %s", lxr_param(m, j)->label); printf("\n");
        }
        for (m = 0; m < HORT_PLAITS; m++) {
            if (!hort_usable(m)) continue;
            printf("# %s:", hort_name(m)); for (j = 2; j < HORT_NKNOB; j++) if (hort_knob(m, j)->label[0] != '-') printf(" %s%s", hort_knob(m, j)->label, (hk[m] >> j) & 1 ? "+" : "-"); printf("\n");
        }
    } else if (!strcmp(argv[1], "who")) {    /* presets and the song's sounds by engine */
        static uint8_t buf[1 << 16]; int idx, t, k, n = 0, len, total = LAB_NF + lxr_preset_count(), c[96] = {0};
        FILE *g = fopen(argv[2], "rb"); len = (int)fread(buf, 1, sizeof buf, g); fclose(g);
        for (idx = 0; idx < total; idx++) { sound_t v; memset(&v, 0, sizeof v); lab_list_params(idx, v.p, v.x); if (lab_engine(v.p)) c[lab_model(v.p)]++; }
        for (t = 0; t < 96; t++) if (c[t]) printf("%s:%d ", hort_name(t), c[t]);
        printf("\nsong load %d\n", store_song_decode(buf, len));
        for (n = 0; n < SLOTS; n++) {
            { int s_, l_, on_ = 0; for (l_ = 0; l_ < NLANE; l_++) for (s_ = 0; s_ < STEPS; s_++) on_ |= S.pat[n].t[l_].s[s_].on; if (!on_) continue; }
            printf("P%d:", n + 1);
            Q.cur_slot = n;
            for (t = 0; t < NTRK; t++) for (k = 0; k < (t == TRK_PERC ? 4 : 1); k++) {
                const sound_t *v = &S.kit[n][t][k];
                printf(" %s", lab_lxr(v->p) ? "lxr" : lab_synth(v->p) ? "synth" : lab_engine(v->p) ? hort_name(lab_model(v->p)) : "classic");
            }
            printf("\n");
        }
    } else if (!strcmp(argv[1], "plts")) {   /* Plaits' AUX and LPG, moved mid-note */
        static float base[N], got[N];
        int idx, j, i, total = LAB_NF + lxr_preset_count(), n[8] = {0}, ch[8] = {0};
        for (idx = 0; idx < total; idx++) {
            sound_t v; step_t st; float eb = 0; memset(&v, 0, sizeof v); lab_list_params(idx, v.p, v.x);
            if (!lab_engine(v.p) || lab_model(v.p) < HORT_PLAITS) continue;
            st = step_default(0);
            KIT(0, 0) = v; KIT(0, 0).x[X_E2DEST] = E2_OFF + 1; note_from_clean(&st, base);
            for (i = 0; i < N; i++) eb += base[i] * base[i];
            for (j = 5; j <= 6; j++) {
                float df = 0;
                KIT(0, 0) = v; KIT(0, 0).x[X_E2DEST] = (uint8_t)(E2_XKNOB + j); KIT(0, 0).x[X_E2DEC] = 90; KIT(0, 0).x[X_E2DEP] = (uint8_t)(int8_t)100;
                note_from_clean(&st, got);
                for (i = 0; i < N; i++) df += (got[i] - base[i]) * (got[i] - base[i]);
                n[j]++; if (df > 1e-3f * eb) ch[j]++;
            }
        }
        printf("plaits: AUX changes %d of %d, LPG %d of %d\n", ch[5], n[5], ch[6], n[6]);
    } else if (!strcmp(argv[1], "audit")) {   /* every knob an LFO cannot reach, per voice kind */
        int idx, total = LAB_NF + lxr_preset_count();
        for (idx = 0; idx < total; idx++) {
            sound_t v; int t, sub, k, e; memset(&v, 0, sizeof v); lab_list_params(idx, v.p, v.x);
            const char *kind = lab_synth(v.p) ? "synth" : lab_lxr(v.p) ? "lxr" : lab_engine(v.p) ? "engine" : "classic";
            for (t = 0; t < 4; t++) KIT(t, 0) = v;
            KIT(3, 1) = v; KIT(3, 2) = v; KIT(3, 3) = v;
            for (sub = 0; sub < lab_ncols(0, 0); sub++)
                for (k = 0; k < 4; k++) {
                    const int pk = lab_col(0, 0, sub, k);
                    int to; char tx[24] = "";
                    if (pk == 255) continue;
                    to = lab_lock_target(v.p, pk);
                    if (to == LKT_NONE || (to >= 0 && !lfo_tgt_shown(0, to)))
                        printf("%s|EDIT %s knob %d (p%d)|%s|%s\n", kind, lab_colname(0, 0, sub), k + 1, pk, to == LKT_NONE ? "no target" : "not offered", lab_rowname(0, 0, k));
                }
            for (e = 0; e <= EV_E2DEST; e++) {
                const char *lb = env_label(&v, e);
                int to = env_target(v.p, e);
                if (!lb[0]) continue;
                if (to == LKT_NONE || (to >= 0 && !lfo_tgt_shown(0, to)))
                    printf("%s|env knob %d %s|%s|\n", kind, e, lb, to == LKT_NONE ? "no target" : "not offered");
            }
        }
    } else if (!strcmp(argv[1], "vlocks")) {
        static unsigned char b[16384]; FILE *f = fopen(argv[2], "rb"); int len = (int)fread(b, 1, sizeof b, f), n, s, c = 0, l = 0; fclose(f);
        store_song_decode(b, len);
        for (n = 0; n < SLOTS; n++) for (s = 0; s < NLOCK; s++) if (S.pat[n].lk[s].at) { l++; if (S.pat[n].lk[s].tgt == LT_VTYPE) c++; }
        printf("locks %d, on filter type %d\n", l, c);
    } else if (!strcmp(argv[1], "offsets")) {   /* PRESETS clicks from P01's sounds to the stress sounds */
        static uint8_t b[65536];
        static const int AT[4][2] = {{1, 0}, {2, 0}, {3, 1}, {3, 2}};
        static const char *const WANT[4] = {"chords", "strings", "swarmhit", "steelpan"};
        int len, i, n;
        f = fopen(argv[2], "rb"); len = (int)fread(b, 1, sizeof b, f); fclose(f);
        store_song_decode(b, len); Q.cur_slot = 0; Q.playing = 1;
        for (i = 0; i < 4; i++) {
            char now[13] = {0};
            memcpy(now, KIT(AT[i][0], AT[i][1]).name, 12);
            for (n = 1; n < 1400; n++) { lab_browse(AT[i][0], AT[i][1], 1); if (!strcmp(KIT(AT[i][0], AT[i][1]).name, WANT[i])) break; }
            printf("%d.%d %s -> %s: %d\n", AT[i][0], AT[i][1], now, WANT[i], n);
        }
    } else if (!strcmp(argv[1], "same")) {   /* two backups: what differs */
        static uint8_t b[65536]; static pattern_t pat[SLOTS]; static sound_t kit[SLOTS][NTRK][4]; static shape_t sh[SLOTS][NTRK][4];
        int len, n, i, own[SLOTS], bpm;
        f = fopen(argv[2], "rb"); len = (int)fread(b, 1, sizeof b, f); fclose(f); store_song_decode(b, len);
        memcpy(pat, S.pat, sizeof pat); memcpy(kit, S.kit, sizeof kit); memcpy(sh, S.shape, sizeof sh); bpm = S.bpm;
        for (n = 0; n < SLOTS; n++) own[n] = S.kown[n];
        f = fopen(argv[3], "rb"); len = (int)fread(b, 1, sizeof b, f); fclose(f); store_song_decode(b, len);
        printf("bpm %d / %d\n", bpm, S.bpm);
        for (n = 0; n < SLOTS; n++) {
            int notes = 0, bits = memcmp(&pat[n], &S.pat[n], sizeof pat[n]) != 0, kd = memcmp(kit[n], S.kit[n], sizeof kit[n]) != 0, s2 = memcmp(sh[n], S.shape[n], sizeof sh[n]) != 0;
            for (i = 0; i < NLANE; i++) { int k; for (k = 0; k < 16; k++) notes += S.pat[n].t[i].s[k].on; }
            if (bits || kd || s2 || own[n] != S.kown[n] || n == 15) printf("P%02d pattern %s kit %s shapes %s own %d/%d notes now %d\n", n + 1, bits ? "DIFFERS" : "same", kd ? "DIFFERS" : "same", s2 ? "DIFFERS" : "same", own[n], S.kown[n], notes);
        }
    } else {                      /* song FILE PATTERN OUT: two bars of that pattern */
        static uint8_t b[65536];
        static float s1[32 * 6000];
        int len, pat = atoi(argv[3]), s, lane, sp = SRATE * 15 / 120;
        f = fopen(argv[2], "rb"); len = (int)fread(b, 1, sizeof b, f); fclose(f);
        if (store_song_decode(b, len)) { puts("decode failed"); return 1; }
        eng_init(SRATE); kit_send_all(); Q.cur_slot = pat;
        sp = SRATE * 15 / (S.bpm ? S.bpm : 120);
        f = fopen(argv[4], "wb");
        for (s = 0; s < 32; s++) {
            for (lane = 0; lane < NLANE; lane++) {
                const track_t *t = &S.pat[pat].t[lane];
                const step_t *st = &t->s[s % (t->len ? t->len : 16)];
                if (st->on) seq_trigger(lane, st, eng_now() + 64, 1.0f);
            }
            run(s1, sp);
            fwrite(s1, 4, sp, f);
        }
        fclose(f);
    }
    return 0;
}
