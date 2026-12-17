/* SPDX-License-Identifier: GPL-3.0-only
 * PlayLoop FM: build-target glue shared by every module (device, host simulator, browser). */
#ifndef PL_PORT_H
#define PL_PORT_H
#include <stdint.h>
#include <stddef.h>
#ifndef PL_FN
#ifdef PL_SHARE
#define PL_FN __attribute__((weak, noinline))
#else
#define PL_FN static inline
#endif
#endif

/* large zero-initialised buffers: the FM-1 links them into its POOL region (firmware/app.ld) */
#ifdef PL_FM1
#define PL_POOL __attribute__((section(".pool"), aligned(4)))
#define PL_RAMBUF __attribute__((section(".ram_buf"), aligned(8)))   /* in the RAM code area; NOT zeroed at start */
#else
#define PL_POOL __attribute__((aligned(4)))
#define PL_RAMBUF __attribute__((aligned(8)))
#endif

/* no C library on the device: the few routines the app needs */
PL_FN void pl_memset(void *d, int v, size_t n)
{
    uint8_t *p = (uint8_t *)d;
    while (n--) *p++ = (uint8_t)v;
}
PL_FN void pl_memcpy(void *d, const void *s, size_t n)
{
    uint8_t *p = (uint8_t *)d;
    const uint8_t *q = (const uint8_t *)s;
    while (n--) *p++ = *q++;
}
PL_FN int pl_memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *p = (const uint8_t *)a, *q = (const uint8_t *)b;
    while (n--) {
        if (*p != *q) return *p < *q ? -1 : 1;
        p++; q++;
    }
    return 0;
}
static inline size_t pl_strlen(const char *s)
{
    size_t n = 0;
    while (s[n]) n++;
    return n;
}
PL_FN void pl_strncpy(char *d, const char *s, size_t cap)   /* always terminated */
{
    size_t i = 0;
    if (!cap) return;
    while (i + 1 < cap && s[i]) { d[i] = s[i]; i++; }
    d[i] = 0;
}
PL_FN int pl_streq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/* compiler barrier for the rings between the main loop and the audio interrupt */
#define PL_BARRIER() __asm__ volatile("" ::: "memory")

#endif
