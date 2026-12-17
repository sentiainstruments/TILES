#pragma once

/* The master: what every track and the drums go through last, built to
 * colour a little and stay clean. Glue compression (2:1, soft knee, a
 * detector that doesn't hear the lowest bass, under a full mix and over a
 * single sound, which keeps its dynamics), +2 dB of makeup, a gentle cubic
 * saturation (no averaging that would dull the top) and a 0.5 ms look-ahead
 * limiter at -1 dBFS for the peaks that get through: the output never
 * passes it. Everything is 0.5 ms late (the look-ahead). Plain C, tested on
 * the computer (test/test_master.c). */

#include <stdint.h>

#define TILES_MASTER_LOOKAHEAD 24u /* samples, 0.5 ms */
#define TILES_MASTER_CEILING 0.891f /* -1 dBFS: the usual true-peak margin */

void tiles_master_init(void);

/* In place, full scale 1.0; n a multiple of 8. */
void tiles_master_process(float *l, float *r, uint32_t n);

/* The compressor's and the limiter's gain reduction now, dB (0 or more),
 * and samples the limiter has turned down since init. */
float tiles_master_comp_gr_db(void);
float tiles_master_limit_gr_db(void);
uint32_t tiles_master_limited(void);

/* SYNTH BENCH (only while no audio streams): cycles per sample on noise, then a fresh start. */
uint32_t tiles_master_bench(uint32_t frames, uint32_t (*cycles)(void));
