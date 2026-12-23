#pragma once

/* The First Edition's stereo out (first-edition.md, section 6): PIO I2S to
 * the PCM5102A from two halves of 32 frames, two DMA channels taking turns
 * (each chained to the other); core 1 refills the half just played. Its
 * clocks run on zeros before XSMT unmutes the DAC and amp, and the level
 * ramps from silence. Core 1; not on Rev A0. */

#include <stdbool.h>
#include <stdint.h>

/* Claims a PIO state machine and a DMA channel, starts the clocks on
 * zeros. False if either is missing (the output stays muted). */
bool tiles_i2s_out_start(void);

#define TILES_I2S_OUT_HALF_FRAMES 32u /* 0.67 ms: the output buffer's latency, 1-2 of them */

/* The half (TILES_I2S_OUT_HALF_FRAMES frames) that wants filling now, or
 * NULL. A half played again before it was filled (core 1 late) counts an
 * underrun. */
int32_t *tiles_i2s_out_due(void);
uint32_t tiles_i2s_out_underruns(void);

/* Core 0, with core 1 paused (a flash write): both halves silent, so the
 * channels loop on silence until it's back. */
void tiles_i2s_out_silence(void);

/* Before filling a due half: true while it must be zeros, the DAC and amp
 * waking for a sound that's waiting (`wake`: a note, hit or click came);
 * after a second of exact zeros and nothing `sounding`, turns them off. */
bool tiles_i2s_out_hold(bool wake, bool sounding);

/* TEST AMP ON (core 0): the DAC and amp stay on in silence, for measuring
 * the jack's noise; false gives them back to the sound. */
void tiles_i2s_out_force_on(bool on);

/* Scales the due half in place (interleaved L/R, 24 bits in the top of each
 * int32) to `gain`, ramped from the last half's, and hands it back to its
 * DMA channel. */
void tiles_i2s_out_done(int32_t *half, float gain);
