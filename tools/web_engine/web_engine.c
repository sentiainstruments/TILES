/* TILES's sound engine (firmware/src/audio) for a web page: the board's
 * own code, built to WebAssembly (build.sh), run in an AudioWorklet.
 * README.md has the calls and why. */

#include "audio_engine.h"
#include "presets.h"

#include <stdint.h>

#define EXPORT(name) __attribute__((export_name(name)))
#define MAX_FRAMES 128u /* an AudioWorklet's block */
#define BEND_RANGE 12u  /* TILES_MIDI_MPE_PITCH_BEND_RANGE_SEMITONES */

static int32_t s_raw[2u * MAX_FRAMES];
static float s_out[2u * MAX_FRAMES];
static char s_name[TILES_PRESET_NAME_MAX + 1u];

EXPORT("te_init") void te_init(void) {
    tiles_audio_engine_init(BEND_RANGE, 230u, 0);
    tiles_audio_engine_set_tempo(120.0f);
}

EXPORT("te_rate") uint32_t te_rate(void) {
    return TILES_AUDIO_RATE_HZ;
}

EXPORT("te_slots") uint32_t te_slots(void) {
    return TILES_PRESET_FACTORY_SLOTS;
}

/* Slot 0-95's name ("" for an empty one), valid until the next call. */
EXPORT("te_name") const char *te_name(uint32_t slot) {
    s_name[0] = '\0';
    if (slot < TILES_PRESET_FACTORY_SLOTS) {
        tiles_preset_name((uint8_t)slot, s_name);
    }
    return s_name;
}

/* Track 0-3 plays slot 0-95 (its wavetable built at once if needed). */
EXPORT("te_set_patch") void te_set_patch(uint32_t track, uint32_t slot) {
    if (track < TILES_AUDIO_TRACKS && slot < TILES_PRESET_FACTORY_SLOTS) {
        tiles_audio_engine_set_patch((uint8_t)track, (uint8_t)slot);
    }
}

/* One channel message, as TILES sends them: channels 1-8 (0-based) are
 * the MPE notes, on the live track. */
EXPORT("te_midi") void te_midi(uint32_t status, uint32_t d1, uint32_t d2) {
    tiles_audio_engine_midi((uint8_t)status, (uint8_t)(d1 & 0x7Fu), (uint8_t)(d2 & 0x7Fu));
}

EXPORT("te_set_live_track") void te_set_live_track(uint32_t track) {
    tiles_audio_engine_set_live_track((uint8_t)track);
}

/* A track's effect send or setting (fx.h), 0-1. */
EXPORT("te_set_fx") void te_set_fx(uint32_t target, uint32_t param, float value) {
    tiles_audio_engine_set_fx((uint8_t)target, (uint8_t)param, value);
}

/* `frames` (a multiple of 8, up to 128) of interleaved stereo floats. */
EXPORT("te_render") const float *te_render(uint32_t frames) {
    frames = frames > MAX_FRAMES ? MAX_FRAMES : frames & ~7u;
    tiles_audio_engine_render(s_raw, frames);
    for (uint32_t i = 0; i < 2u * frames; i++) {
        s_out[i] = (float)s_raw[i] * (1.0f / 2147483648.0f);
    }
    return s_out;
}

EXPORT("te_voices") uint32_t te_voices(void) {
    return tiles_audio_engine_active_voices();
}
