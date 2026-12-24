#pragma once

/* The drum track's kit: the selected drum (a touch on the drum pads) and
 * each drum's tune and decay, per instrument (the sampler's 8 slots, the
 * drum machine's 8 models), sent to the engines and kept in flash by
 * play_state.c. Tested in test_play_state.c. */

#include <stdint.h>

#define TILES_DRUM_KIT_DRUMS 8u
#define TILES_DRUM_KIT_STEPS 12 /* tune and decay, either way */
/* The record: the instrument, then per instrument each drum's tune and decay. */
#define TILES_DRUM_KIT_BYTES (1u + 2u * 2u * TILES_DRUM_KIT_DRUMS)

void tiles_drum_kit_select(uint8_t drum);
uint8_t tiles_drum_kit_selected(void);

/* The encoder with a drum held: its tune, a semitone a detent. */
void tiles_drum_kit_turn_tune(int16_t detents);
/* Its decay, a sixth of an octave of time a detent (the sampler's only
 * shortens a sample: 0 is as recorded); no control turns it yet. */
void tiles_drum_kit_turn_decay(int16_t detents);

/* instrument: TILES_DRUMS_SAMPLER or TILES_DRUMS_MACHINE (usb_audio.h). */
int8_t tiles_drum_kit_tune(uint8_t instrument, uint8_t drum);
int8_t tiles_drum_kit_decay(uint8_t instrument, uint8_t drum);

/* The record play_state.c saves; loading it sets the instrument and sends
 * every drum's shape to the engines. */
void tiles_drum_kit_save_bytes(uint8_t out[TILES_DRUM_KIT_BYTES]);
void tiles_drum_kit_load_bytes(const uint8_t in[TILES_DRUM_KIT_BYTES]);
