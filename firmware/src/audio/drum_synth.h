#pragma once

/* The drum machine: the drum track's second instrument beside the sampler,
 * eight models synthesized on core 1, no samples (sound-roadmap.md, "Drum
 * synth"): kick, snare, hat, clap, tom, rim, cymbal and zap, a pad each in
 * the sampler's slot order. Each model is one voice: a new hit restarts it.
 * Plain C, tested on the computer (test/test_drum_synth.c). */

#include <stdint.h>

enum {
    TILES_DRUM_KICK = 0,
    TILES_DRUM_SNARE,
    TILES_DRUM_HAT,
    TILES_DRUM_CLAP,
    TILES_DRUM_TOM,
    TILES_DRUM_RIM,
    TILES_DRUM_CYMBAL,
    TILES_DRUM_ZAP,
    TILES_DRUM_MODELS
};

/* Silences every model and works out the filters; once at the engine's init. */
void tiles_drum_synth_init(void);
/* Its hits end now, the shapes kept. */
void tiles_drum_synth_rest(void);

/* Core 0: a model's tune (a ratio on its frequencies, 0.5-2) and decay (a
 * factor on its times, 0.25-4), from its next hit. */
void tiles_drum_synth_shape(uint8_t model, float pitch, float decay);

/* Core 1: model 0-7 struck at velocity 1-127 (0 does nothing). */
void tiles_drum_synth_hit(uint8_t model, uint8_t velocity);

/* Core 1: adds n frames of the ringing models into l and r. */
void tiles_drum_synth_render(float *l, float *r, uint32_t n);

/* Models ringing. */
uint8_t tiles_drum_synth_voices(void);
