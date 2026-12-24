#include "drum_kit.h"

#include "drum_synth.h"
#include "sampler.h"
#include "usb_audio.h"

#include <math.h>

/* The saved byte for the drum machine. Not 1: firmware from when it was the
 * default saved that without anyone picking it. */
#define SAVED_MACHINE 2u

static uint8_t s_selected;
static int8_t s_tune[2][TILES_DRUM_KIT_DRUMS], s_decay[2][TILES_DRUM_KIT_DRUMS];

static int8_t clamp_step(int32_t v, int32_t lo, int32_t hi) {
    return (int8_t)(v < lo ? lo : v > hi ? hi : v);
}

/* The sampler's decay only shortens: its top is as recorded. */
static int8_t decay_max(uint8_t instrument) {
    return instrument == TILES_DRUMS_MACHINE ? (int8_t)TILES_DRUM_KIT_STEPS : 0;
}

static void apply(uint8_t instrument, uint8_t drum) {
    float pitch = exp2f((float)s_tune[instrument][drum] / 12.0f);
    float decay = exp2f((float)s_decay[instrument][drum] / 6.0f);
    if (instrument == TILES_DRUMS_MACHINE) {
        tiles_drum_synth_shape(drum, pitch, decay);
    } else {
        tiles_sampler_shape(drum, pitch, decay);
    }
}

void tiles_drum_kit_select(uint8_t drum) {
    if (drum < TILES_DRUM_KIT_DRUMS) {
        s_selected = drum;
    }
}

uint8_t tiles_drum_kit_selected(void) {
    return s_selected;
}

void tiles_drum_kit_turn_tune(int16_t detents) {
    uint8_t in = tiles_usb_audio_drum_instrument();
    s_tune[in][s_selected] =
        clamp_step(s_tune[in][s_selected] + detents, -TILES_DRUM_KIT_STEPS, TILES_DRUM_KIT_STEPS);
    apply(in, s_selected);
}

void tiles_drum_kit_turn_decay(int16_t detents) {
    uint8_t in = tiles_usb_audio_drum_instrument();
    s_decay[in][s_selected] = clamp_step(s_decay[in][s_selected] + detents, -TILES_DRUM_KIT_STEPS, decay_max(in));
    apply(in, s_selected);
}

int8_t tiles_drum_kit_tune(uint8_t instrument, uint8_t drum) {
    return instrument < 2u && drum < TILES_DRUM_KIT_DRUMS ? s_tune[instrument][drum] : 0;
}

int8_t tiles_drum_kit_decay(uint8_t instrument, uint8_t drum) {
    return instrument < 2u && drum < TILES_DRUM_KIT_DRUMS ? s_decay[instrument][drum] : 0;
}

void tiles_drum_kit_save_bytes(uint8_t out[TILES_DRUM_KIT_BYTES]) {
    out[0] = tiles_usb_audio_drum_instrument() == TILES_DRUMS_MACHINE ? SAVED_MACHINE : 0u;
    uint8_t *at = &out[1];
    for (uint8_t in = 0; in < 2u; in++) {
        for (uint8_t d = 0; d < TILES_DRUM_KIT_DRUMS; d++) {
            *at++ = (uint8_t)s_tune[in][d];
            *at++ = (uint8_t)s_decay[in][d];
        }
    }
}

void tiles_drum_kit_load_bytes(const uint8_t in_bytes[TILES_DRUM_KIT_BYTES]) {
    tiles_usb_audio_set_drum_instrument(in_bytes[0] == SAVED_MACHINE ? TILES_DRUMS_MACHINE : TILES_DRUMS_SAMPLER);
    const uint8_t *at = &in_bytes[1];
    for (uint8_t in = 0; in < 2u; in++) {
        for (uint8_t d = 0; d < TILES_DRUM_KIT_DRUMS; d++) {
            s_tune[in][d] = clamp_step((int8_t)*at++, -TILES_DRUM_KIT_STEPS, TILES_DRUM_KIT_STEPS);
            s_decay[in][d] = clamp_step((int8_t)*at++, -TILES_DRUM_KIT_STEPS, decay_max(in));
            apply(in, d);
        }
    }
}
