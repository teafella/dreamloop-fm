/* SPDX-License-Identifier: GPL-3.0-only
 * The knobs that change a note while it sounds (envelope 2 can move them): one bit a setting, per LXR type and per
 * Hortator model. Measured by rendering; most Hortator drums fix their knobs when the note starts. */
static const uint32_t E2_LIVE_LXR[LXR_NTYPE] = {0x07bcfc3bu, 0x07bcfc3bu, 0x07bce1bbu, 0x07bca1bbu};
static const uint8_t E2_LIVE_HORT[HORT_PLAITS] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 124, 0, 28, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
#define E2_LIVE_WTAB 4088                     /* WAVE: knobs 3 .. 11 are read as the note sounds */
