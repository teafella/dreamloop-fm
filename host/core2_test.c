/* SPDX-License-Identifier: GPL-3.0-only
 * The two-core render (eng_set_worker) with a real second thread: every kind of voice on the four tracks. Build with
 * -fsanitize=thread to have shared writes reported.
 * cc -O1 -g -fsanitize=thread -std=gnu99 -I../app core2_test.c ../app/pl_engine.c ../app/pl_hort.c ../app/pl_lxr.c
 *    ../app/pl_data.c pl_plaits.o -lm -lpthread -o /tmp/core2_test */
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "pl_engine.h"
#include "pl_hort.h"
#include "pl_lxr.h"

uint32_t plat_ticks(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_nsec / 40 + t.tv_sec * 25000000u); }
void plat_midi_rt(uint8_t st) { (void)st; }
static float kit[ENG_NBANK][ENG_NCH][ENG_NSND][ENG_NPARAM];
static void (*job)(uint32_t);
static uint32_t job_arg, jobs;
static int state;                                    /* 0 idle, 1 handed over, 2 done */

static void *core1(void *x)
{
    (void)x;
    for (;;) {
        if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != 1) { sched_yield(); continue; }
        job(job_arg);
        __atomic_store_n(&state, 2, __ATOMIC_RELEASE);
    }
    return 0;
}
static int run(void (*fn)(uint32_t), uint32_t a)
{
    job = fn; job_arg = a; jobs++;
    __atomic_store_n(&state, 1, __ATOMIC_RELEASE);
    return 1;
}
static int wait_job(void)
{
    while (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != 2) sched_yield();
    __atomic_store_n(&state, 0, __ATOMIC_RELEASE);
    return 0;
}

int main(void)
{
    static float l[256], r[256];
    pthread_t t;
    int round, c, i, bad = 0, sounding = 0;
    eng_init(44100);
    eng_set_kit_source(kit, sizeof(float) * ENG_NPARAM, 0);
    eng_set_mix(1.0f, 0.2f, 0.0f, 0.2f);
    eng_set_tempo(120.0f);
    eng_set_master(1.0f);
    eng_set_worker(run, wait_job);
    pthread_create(&t, 0, core1, 0);
    srand(3);
    for (round = 0; round < 300; round++) {
        for (c = 0; c < ENG_NCH; c++) {
            float *p = kit[0][c][0];
            int kind = rand() % 3, k;
            memset(p, 0, sizeof kit[0][c][0]);
            if (kind == 0) {
                memcpy(p, ENG_FACTORY_KIT[c][rand() % 4], sizeof kit[0][c][0]);
            } else if (kind == 1) {
                int m;
                do m = rand() % HORT_NMODEL; while (!hort_usable(m));
                p[0] = 4; p[1] = (float)m;
                for (k = 0; k < HORT_NKNOB; k++) p[2 + k] = (float)hort_knob(m, k)->def;
                p[17] = 1;
            } else {
                uint8_t set[LXR_NPARAM];
                int type = rand() % 4;
                lxr_defaults(type, set);
                p[0] = PL_LXR; p[1] = (float)type; p[17] = 1;
                for (k = 0; k < LXR_NPARAM; k++) lxr_put(p, k, set[k]);
            }
            eng_trigger(c, 0, eng_now() + 8, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f, 0);
        }
        if (round % 20 == 0) {                       /* ROOM, SPACE, none; every send full, then one not */
            static const float V[4] = {0.4f, -0.5f, 0.0f, -0.9f};
            eng_set_mix(1.0f, 0.2f, 0.1f, V[(round / 20) % 4]);
            eng_set_track(0, 1.0f, 0.0f, 0.0f, (round / 80) % 2 ? 0.4f : 1.0f);
        }
        for (i = 0; i < 12; i++) {
            int j;
            eng_render(l, r, 256);
            for (j = 0; j < 256; j++) {
                if (!isfinite(l[j]) || !isfinite(r[j])) bad++;
                if (fabsf(l[j]) > 0.05f) sounding++;
            }
        }
    }
    printf("two cores: %u jobs, %d samples sounding, %d bad: %s\n", jobs, sounding, bad, jobs && sounding && !bad ? "ok" : "FAIL");
    return !(jobs && sounding && !bad);
}
