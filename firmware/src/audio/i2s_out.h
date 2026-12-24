#pragma once

/* The First Edition's stereo out (first-edition.md, section 6): PIO I2S to
 * the PCM5102A from a ring of blocks of 32 frames, one DMA channel going
 * round it for good; core 1 keeps the blocks ahead filled (out_queue.h),
 * so one that takes longer than it lasts isn't heard. Its
 * clocks run on zeros before XSMT unmutes the DAC and amp, and the level
 * ramps from silence. Core 1; not on Rev A0. */

#include <stdbool.h>
#include <stdint.h>

/* Claims a PIO state machine and a DMA channel, starts the clocks on
 * zeros. False if either is missing (the output stays muted). */
bool tiles_i2s_out_start(void);

#define TILES_I2S_OUT_BLOCK_FRAMES 16u /* 0.33 ms; 7-8 of them are the output's latency */

/* The block (TILES_I2S_OUT_BLOCK_FRAMES frames) that wants filling now, or
 * NULL. One reached before it was filled (core 1 late: old sound, a pop)
 * counts an underrun. */
int32_t *tiles_i2s_out_due(void);
uint32_t tiles_i2s_out_underruns(void);
/* Times the DAC's clock stood still for want of data (once at the start). */
uint32_t tiles_i2s_out_stalls(void);
/* The fewest blocks ready since last asked. */
uint32_t tiles_i2s_out_low(void);

/* Core 0, with core 1 paused (a flash write): every block silent, so the
 * channel loops on silence until it's back. */
void tiles_i2s_out_silence(void);

/* Before filling a due block: true while it must be zeros, the DAC and amp
 * waking for a sound that's waiting (`wake`: a note, hit or click came);
 * after a second of exact zeros and nothing `sounding`, turns them off. */
bool tiles_i2s_out_hold(bool wake, bool sounding);

/* TEST AMP ON (core 0): the DAC and amp stay on in silence, for measuring
 * the jack's noise; false gives them back to the sound. */
void tiles_i2s_out_force_on(bool on);

/* Scales the due block in place (interleaved L/R, 24 bits in the top of each
 * int32) to `gain`, ramped from the last block's; it's ready to play. */
void tiles_i2s_out_done(int32_t *block, float gain);
