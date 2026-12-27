#include "drum_kit.h"

#include "sampler.h"

#include <math.h>

/* The saved byte: 0 the sampler, else the kit's number + 1. Not 1: firmware
 * from when the drum machine was the default saved that without anyone
 * picking it. */
#define SAVED(instrument) ((uint8_t)((instrument) + 1u))

static uint8_t s_selected;
static int8_t s_tune[TILES_DRUMS_COUNT][TILES_DRUM_KIT_DRUMS];
static int8_t s_decay[TILES_DRUM_KIT_DECAYS][TILES_DRUM_KIT_DRUMS];
/* As saved: a drum's kit in the mix + 1, 0 the one it starts with; its
 * steps' velocity, 0 the usual. */
static uint8_t s_mix[TILES_DRUM_KIT_DRUMS], s_step_velocity[TILES_DRUM_KIT_DRUMS];
#define KIT(k) ((uint8_t)(TILES_DRUMS_MACHINE + TILES_DRUM_KIT_##k))
static const uint8_t k_first_mix[TILES_DRUM_KIT_DRUMS] = {KIT(DEEP), KIT(STUDIO), KIT(CLUB), KIT(HARD),
                                                          KIT(CLUB), KIT(DEEP),   KIT(CRISP), KIT(STUDIO)};

static int8_t clamp_step(int32_t v, int32_t lo, int32_t hi) {
    return (int8_t)(v < lo ? lo : v > hi ? hi : v);
}

/* The sampler's decay only shortens: its top is as recorded. */
static int8_t decay_max(uint8_t instrument) {
    return instrument == TILES_DRUMS_SAMPLER ? 0 : (int8_t)TILES_DRUM_KIT_STEPS;
}

uint8_t tiles_drum_kit_mix(uint8_t drum) {
    drum %= TILES_DRUM_KIT_DRUMS;
    return s_mix[drum] != 0u ? (uint8_t)(s_mix[drum] - 1u) : k_first_mix[drum];
}

uint8_t tiles_drum_kit_plays(uint8_t drum) {
    uint8_t in = tiles_usb_audio_drum_instrument();
    return in == TILES_DRUMS_MIX ? tiles_drum_kit_mix(drum) : in;
}

/* The kit's drum on its engine, with its shape: the drum machine holds one
 * a drum, the one it plays. */
static void apply(uint8_t instrument, uint8_t drum) {
    uint8_t plays = instrument == TILES_DRUMS_MIX ? tiles_drum_kit_mix(drum) : instrument;
    float pitch = exp2f((float)s_tune[instrument][drum] / 12.0f);
    float decay = exp2f((float)tiles_drum_kit_decay(plays, drum) / 6.0f);
    tiles_usb_audio_set_drum_source(drum, plays);
    if (plays == TILES_DRUMS_SAMPLER) {
        tiles_sampler_shape(drum, pitch, decay);
    } else {
        tiles_drum_synth_shape(drum, pitch, decay);
    }
}

void tiles_drum_kit_use(uint8_t instrument) {
    if (instrument >= TILES_DRUMS_COUNT) {
        return;
    }
    for (uint8_t d = 0; d < TILES_DRUM_KIT_DRUMS; d++) {
        apply(instrument, d);
    }
    tiles_usb_audio_set_drum_instrument(instrument);
}

void tiles_drum_kit_set_mix(uint8_t drum, uint8_t instrument) {
    if (drum >= TILES_DRUM_KIT_DRUMS || instrument >= TILES_DRUMS_MIX) {
        return;
    }
    s_mix[drum] = (uint8_t)(instrument + 1u);
    s_tune[TILES_DRUMS_MIX][drum] = s_tune[instrument][drum];
    if (tiles_usb_audio_drum_instrument() == TILES_DRUMS_MIX) {
        apply(TILES_DRUMS_MIX, drum);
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
    if (in >= TILES_DRUM_KIT_DECAYS) {
        return;
    }
    s_decay[in][s_selected] = clamp_step(s_decay[in][s_selected] + detents, -TILES_DRUM_KIT_STEPS, decay_max(in));
    apply(in, s_selected);
}

int8_t tiles_drum_kit_tune(uint8_t instrument, uint8_t drum) {
    return instrument < TILES_DRUMS_COUNT && drum < TILES_DRUM_KIT_DRUMS ? s_tune[instrument][drum] : 0;
}

int8_t tiles_drum_kit_decay(uint8_t instrument, uint8_t drum) {
    return instrument < TILES_DRUM_KIT_DECAYS && drum < TILES_DRUM_KIT_DRUMS ? s_decay[instrument][drum] : 0;
}

void tiles_drum_kit_set_step_velocity(uint8_t drum, uint8_t velocity) {
    if (drum < TILES_DRUM_KIT_DRUMS && velocity <= 127u) {
        s_step_velocity[drum] = velocity;
    }
}

uint8_t tiles_drum_kit_step_velocity(uint8_t drum) {
    uint8_t v = drum < TILES_DRUM_KIT_DRUMS ? s_step_velocity[drum] : 0u;
    return v != 0u ? v : (uint8_t)TILES_DRUM_KIT_STEP_VELOCITY;
}

#define DRUM_TRACK TILES_AUDIO_TRACK_DRUMS
#define FX_UNITS ((float)(TILES_DRUM_FX_FULL - 1u))

void tiles_drum_kit_save_bytes(uint8_t out[TILES_DRUM_KIT_BYTES]) {
    uint8_t plays = tiles_usb_audio_drum_instrument();
    *out++ = plays == TILES_DRUMS_SAMPLER ? 0u : SAVED(plays);
    for (uint8_t in = 0; in < TILES_DRUMS_COUNT; in++) {
        for (uint8_t d = 0; d < TILES_DRUM_KIT_DRUMS; d++) {
            *out++ = (uint8_t)s_tune[in][d];
            if (in < TILES_DRUM_KIT_DECAYS) {
                *out++ = (uint8_t)s_decay[in][d];
            }
        }
    }
    for (uint8_t d = 0; d < TILES_DRUM_KIT_DRUMS; d++) {
        out[d] = s_mix[d];
        out[TILES_DRUM_KIT_DRUMS + d] = s_step_velocity[d];
    }
    out += 2u * TILES_DRUM_KIT_DRUMS;
    for (uint8_t k = 0; k < TILES_DRUM_FX_COUNT; k++) {
        *out++ = (uint8_t)(tiles_audio_engine_fx(DRUM_TRACK, g_tiles_drum_fx[k]) * FX_UNITS + 0.5f);
        for (uint8_t d = 0; d < TILES_DRUM_KIT_DRUMS; d++) {
            *out++ = tiles_audio_engine_drum_fx(d, k);
        }
    }
}

void tiles_drum_kit_load_bytes(const uint8_t in_bytes[TILES_DRUM_KIT_BYTES]) {
    const uint8_t *at = &in_bytes[1];
    for (uint8_t in = 0; in < TILES_DRUMS_COUNT; in++) {
        for (uint8_t d = 0; d < TILES_DRUM_KIT_DRUMS; d++) {
            s_tune[in][d] = clamp_step((int8_t)*at++, -TILES_DRUM_KIT_STEPS, TILES_DRUM_KIT_STEPS);
            if (in < TILES_DRUM_KIT_DECAYS) {
                s_decay[in][d] = clamp_step((int8_t)*at++, -TILES_DRUM_KIT_STEPS, decay_max(in));
            }
        }
    }
    for (uint8_t d = 0; d < TILES_DRUM_KIT_DRUMS; d++) {
        uint8_t kit = at[d], velocity = at[TILES_DRUM_KIT_DRUMS + d];
        s_mix[d] = kit <= TILES_DRUMS_MIX ? kit : 0u;
        s_step_velocity[d] = velocity <= 127u ? velocity : 0u;
    }
    at += 2u * TILES_DRUM_KIT_DRUMS;
    for (uint8_t k = 0; k < TILES_DRUM_FX_COUNT; k++) {
        tiles_audio_engine_set_fx(DRUM_TRACK, g_tiles_drum_fx[k], (float)*at++ / FX_UNITS);
        for (uint8_t d = 0; d < TILES_DRUM_KIT_DRUMS; d++) {
            tiles_audio_engine_set_drum_fx(d, k, *at++);
        }
    }
    uint8_t plays = in_bytes[0];
    tiles_drum_kit_use(TILES_DRUMS_SAMPLER); /* its slots keep their shapes; the drum machine holds one kit's */
    if (plays >= SAVED(TILES_DRUMS_MACHINE) && plays < SAVED(TILES_DRUMS_COUNT)) {
        tiles_drum_kit_use((uint8_t)(plays - 1u));
    }
}
