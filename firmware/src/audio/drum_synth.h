#pragma once

/* The drum machine: the drum track's kits beside the sampler, synthesized on
 * core 1, no samples (sound-roadmap.md, "Drum synth"). A kit is eight drums,
 * a pad each in the sampler's slot order, each a row of settings
 * (drum_kits.h) for the one drum voice. A new hit restarts its drum; a kit
 * picked while another rings lets it ring out. Plain C, tested on the
 * computer (test/test_drum_synth.c). */

#include <stdint.h>

#define TILES_DRUM_MODELS 8u

enum {
    TILES_DRUM_KIT_MACHINE = 0, /* kick, snare, hat, clap, tom, rim, cymbal, zap */
    TILES_DRUM_KIT_DEEP,        /* from here: kick, snare, hat, clap, open hat, rim or bell, cymbal, low */
    TILES_DRUM_KIT_CLUB,
    TILES_DRUM_KIT_CRISP,
    TILES_DRUM_KIT_STUDIO,
    TILES_DRUM_KIT_HARD,
    TILES_DRUM_SYNTH_KITS
};

/* Silences every drum, its tune and decay as made; once at the engine's init. */
void tiles_drum_synth_init(void);
/* Its hits end now, the shapes kept. */
void tiles_drum_synth_rest(void);

/* Core 0: a drum's tune (a ratio on its frequencies, 0.5-2) and decay (a
 * factor on its times, 0.25-4), from its next hit. */
void tiles_drum_synth_shape(uint8_t drum, float pitch, float decay);

/* Core 1: drum 0-7 of a kit struck at velocity 1-127 (0 does nothing). */
void tiles_drum_synth_hit(uint8_t kit, uint8_t drum, uint8_t velocity);

/* Core 1: adds n frames of the ringing drums into l and r: those of `drums`
 * (a bit a drum), each drum once a block. */
void tiles_drum_synth_render(uint8_t drums, float *l, float *r, uint32_t n);

/* A drum's energy now (feel.h). */
float tiles_drum_synth_felt(uint8_t drum);

/* Drums ringing. */
uint8_t tiles_drum_synth_voices(void);
