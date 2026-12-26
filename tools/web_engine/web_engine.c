/* TILES's sound engine (firmware/src/audio) for a web page: the board's
 * own code, built to WebAssembly (build.sh), run in an AudioWorklet.
 * README.md has the calls and why. */

#include "audio_engine.h"
#include "bowed_voice.h"
#include "bubble_voice.h"
#include "presets.h"
#include "fm_voice.h"
#include "grain_voice.h"
#include "synth_voice.h"
#include "wavetable.h"

#include <math.h>
#include <stdint.h>

#define EXPORT(name) __attribute__((export_name(name)))
#define MAX_FRAMES 128u /* an AudioWorklet's block */
#define BEND_RANGE 12u  /* TILES_MIDI_MPE_PITCH_BEND_RANGE_SEMITONES */
/* The voice budget's clock: a browser runs the engine ~100x faster than
 * the board, whose 230 MHz budget sheds releasing voices for new ones. */
#define WEB_CLK_MHZ 2000u

static int32_t s_raw[2u * MAX_FRAMES];
static float s_out[2u * MAX_FRAMES];
static char s_name[TILES_PRESET_NAME_MAX + 1u];

EXPORT("te_init") void te_init(void) {
    tiles_audio_engine_init(BEND_RANGE, WEB_CLK_MHZ, 0);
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

/* Slot 0-95's engine: 0 wavetable, 1 FM, 2 granular, 3 bowed,
 * 4 bubble (SYNTH_ENGINE_*). */
EXPORT("te_engine") uint32_t te_engine(uint32_t slot) {
    return slot < TILES_PRESET_FACTORY_SLOTS ? g_factory_presets[slot].engine : SYNTH_ENGINE_WAVETABLE;
}

/* ---- What the page draws: each engine's own picture ---- */
#define FRAME_POINTS 96u
#define FRAME_HARMONICS 48u /* enough for the picture's 96 points */
static float s_frames[TILES_WT_FRAMES * FRAME_POINTS];
static float s_scratch[TILES_WT_SCRATCH_FLOATS];
static tiles_wt_spectrum_t s_spectrum;
static float s_info[24];

/* A factory bank's 8 frames (0-10; any other: the classic bank),
 * FRAME_POINTS each, -1..1 over the bank: a saved sound's picture. */
EXPORT("te_bank_frames") const float *te_bank_frames(uint32_t bank) {
    bank = tiles_wt_bank_id_valid(bank) && bank < TILES_WT_USER_FIRST ? bank : 0u;
    float peak = 1e-6f;
    for (uint32_t f = 0; f < TILES_WT_FRAMES; f++) {
        tiles_wt_design(bank, f, &s_spectrum, s_scratch);
        for (uint32_t i = 0; i < FRAME_POINTS; i++) {
            float x = 6.2831853f * (float)i / (float)FRAME_POINTS, v = 0.0f;
            for (uint32_t h = 0; h < FRAME_HARMONICS; h++) {
                v += s_spectrum.amp[h] * sinf((float)(h + 1u) * x + s_spectrum.phase[h]);
            }
            s_frames[f * FRAME_POINTS + i] = v;
            peak = fabsf(v) > peak ? fabsf(v) : peak;
        }
    }
    for (uint32_t i = 0; i < TILES_WT_FRAMES * FRAME_POINTS; i++) {
        s_frames[i] /= peak;
    }
    return s_frames;
}

/* The 8 frames of the slot's wavetable (a granular sound's source too). */
EXPORT("te_frames") const float *te_frames(uint32_t slot) {
    return te_bank_frames(slot < TILES_PRESET_FACTORY_SLOTS ? g_factory_presets[slot].bank : 0u);
}

/* Where in its wavetable the slot plays, and how far full pressure moves
 * it: {wave, wave_pressure}. */
EXPORT("te_wave") const float *te_wave(uint32_t slot) {
    const synth_patch_t *p = &g_factory_presets[slot < TILES_PRESET_FACTORY_SLOTS ? slot : 0u];
    s_info[0] = p->wave;
    s_info[1] = p->wave_pressure;
    return s_info;
}

/* An FM slot's six operators, the voice's order (operator 6 first): {ratio,
 * output level 0-1} each. */
EXPORT("te_fm_ops") const float *te_fm_ops(uint32_t slot) {
    const synth_patch_t *p = &g_factory_presets[slot < TILES_PRESET_FACTORY_SLOTS ? slot : 0u];
    for (uint32_t k = 0; k < 6u; k++) {
        const uint8_t *op = p->fm != 0 ? &p->fm->dx7[k * 21u] : 0;
        float coarse = op != 0 ? (op[18] == 0u ? 0.5f : (float)op[18]) : 1.0f;
        s_info[2u * k] = op != 0 ? coarse * (1.0f + (float)op[19] / 100.0f) : 1.0f;
        s_info[2u * k + 1u] = op != 0 ? (float)op[16] / 99.0f : 0.0f;
    }
    return s_info;
}

/* A granular slot's grains: {size_ms, density, spray, scan, jitter,
 * size_pressure, density_pressure, spray_pressure}. */
EXPORT("te_grain") const float *te_grain(uint32_t slot) {
    const synth_patch_t *p = &g_factory_presets[slot < TILES_PRESET_FACTORY_SLOTS ? slot : 0u];
    const tiles_grain_params_t *g = p->grain;
    float v[8] = {120.0f, 30.0f, 0.2f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f};
    if (g != 0) {
        v[0] = g->size_ms, v[1] = g->density, v[2] = g->spray, v[3] = g->scan;
        v[4] = g->jitter, v[5] = g->size_pressure, v[6] = g->density_pressure, v[7] = g->spray_pressure;
    }
    for (uint32_t i = 0; i < 8u; i++) {
        s_info[i] = v[i];
    }
    return s_info;
}

/* A bowed slot's string: {material (0 string, 1 bar, 2 glass), modes,
 * bow position, brightness, decay_s}. */
EXPORT("te_bowed") const float *te_bowed(uint32_t slot) {
    const synth_patch_t *p = &g_factory_presets[slot < TILES_PRESET_FACTORY_SLOTS ? slot : 0u];
    const tiles_bowed_params_t *b = p->bowed;
    s_info[0] = b != 0 ? (float)b->material : 0.0f;
    s_info[1] = b != 0 ? (float)b->modes : 8.0f;
    s_info[2] = b != 0 ? b->position : 0.13f;
    s_info[3] = b != 0 ? b->brightness : 0.5f;
    s_info[4] = b != 0 ? b->decay_s : 3.0f;
    return s_info;
}

/* A bubble slot's stream: {bubbles a second, more at full pressure, size
 * (0 small, 1 big), how much sizes differ, octaves a bubble rises, its
 * fade in ms, stereo spread, bubbles at the strike}. */
EXPORT("te_bubble") const float *te_bubble(uint32_t slot) {
    const synth_patch_t *p = &g_factory_presets[slot < TILES_PRESET_FACTORY_SLOTS ? slot : 0u];
    const tiles_bubble_params_t *b = p->bubble;
    float v[8] = {8.0f, 20.0f, 0.4f, 0.5f, 0.5f, 300.0f, 0.6f, 2.0f};
    if (b != 0) {
        v[0] = b->rate, v[1] = b->rate_pressure, v[2] = b->size, v[3] = b->size_spread;
        v[4] = b->rise, v[5] = b->decay_ms, v[6] = b->spread, v[7] = b->burst;
    }
    for (uint32_t i = 0; i < 8u; i++) {
        s_info[i] = v[i];
    }
    return s_info;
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
