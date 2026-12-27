#pragma once

/* The drum track's kit: which one plays (usb_audio.h's TILES_DRUMS_*: the
 * sampler, one of the drum machine's, or the mix, each drum from any of
 * them), the selected drum (a touch on the drum pads), each kit's own tune
 * and decay for each drum, and the velocity its new steps take. Sent to the
 * engines and kept in flash by play_state.c, with the drums' effects.
 * Tested in test_play_state.c. */

#include "../audio/audio_engine.h"
#include "../audio/usb_audio.h"

#include <stdint.h>

#define TILES_DRUM_KIT_DRUMS 8u
#define TILES_DRUM_KIT_STEPS 12 /* tune and decay, either way */
/* The kits whose decay can move too: the sampler and the drum machine's first. */
#define TILES_DRUM_KIT_DECAYS 2u
#define TILES_DRUM_KIT_STEP_VELOCITY 100u /* a step's, until a held hit sets it */
/* The record: the kit; then each drum's tune and decay for those; then its
 * tune for the others; its kit in the mix; its steps' velocity; the whole
 * kit's effects; its own. An older record ends sooner; there a 0 is as new. */
#define TILES_DRUM_KIT_V2_BYTES (1u + TILES_DRUM_KIT_DECAYS * 2u * TILES_DRUM_KIT_DRUMS)
#define TILES_DRUM_KIT_BYTES                                                                                           \
    (TILES_DRUM_KIT_V2_BYTES + (TILES_DRUMS_COUNT - TILES_DRUM_KIT_DECAYS + 2u) * TILES_DRUM_KIT_DRUMS +               \
     (TILES_DRUM_KIT_DRUMS + 1u) * TILES_DRUM_FX_COUNT)

/* The kit the drum track plays, with its own tunes. */
void tiles_drum_kit_use(uint8_t instrument);

/* The mix: the kit a drum comes from. Setting it brings that kit's tune of
 * the drum along; the kit itself stays as it is. */
void tiles_drum_kit_set_mix(uint8_t drum, uint8_t instrument);
uint8_t tiles_drum_kit_mix(uint8_t drum);
/* The kit that sounds this drum now, in the mix or not. */
uint8_t tiles_drum_kit_plays(uint8_t drum);

void tiles_drum_kit_select(uint8_t drum);
uint8_t tiles_drum_kit_selected(void);

/* The encoder with a drum held: its tune, a semitone a detent. */
void tiles_drum_kit_turn_tune(int16_t detents);
/* Its decay, a sixth of an octave of time a detent (the sampler's only
 * shortens a sample: 0 is as recorded); no control turns it yet. */
void tiles_drum_kit_turn_decay(int16_t detents);

int8_t tiles_drum_kit_tune(uint8_t instrument, uint8_t drum);
int8_t tiles_drum_kit_decay(uint8_t instrument, uint8_t drum);

/* The velocity a drum's new steps take, whichever kit plays. */
void tiles_drum_kit_set_step_velocity(uint8_t drum, uint8_t velocity);
uint8_t tiles_drum_kit_step_velocity(uint8_t drum);

/* The record play_state.c saves; loading it sets the kit and sends every
 * drum's shape and effects to the engines. */
void tiles_drum_kit_save_bytes(uint8_t out[TILES_DRUM_KIT_BYTES]);
void tiles_drum_kit_load_bytes(const uint8_t in[TILES_DRUM_KIT_BYTES]);
