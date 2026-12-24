#include "grain_voice.h"

/* The granular factory sounds' grain settings; their patches (place,
 * filter, envelopes, levels) are in factory_presets.c. In flash: a track
 * plays a RAM copy (presets.h). Tuned on rendered demos (2026-11-23): clouds of
 * 5-6 grains rather than a full 8, smoother and cheaper. */
const tiles_grain_params_t g_grain_factory[TILES_GRAIN_FACTORY_COUNT] = {
    /* A wide pad of saw and square grains, an octave and a fifth above
     * now and then; pressure makes them shorter and denser, slide
     * scatters them. */
    [TILES_GRAIN_CLOUD] = {
        .source = TILES_GRAIN_SRC_WAVE,
        .size_ms = 240.0f, .density = 15.0f, .jitter = 0.6f, .spray = 0.12f,
        .scatter_cents = 8.0f, .octave_up = 0.15f, .fifth = 0.05f,
        .spread = 0.9f,
        .size_pressure = -0.6f, .density_pressure = 1.0f, .spray_pressure = 0.2f, .spray_slide = 0.3f,
        .scatter_slide = 30.0f,
    },
    /* Particles: tiny vowel ticks scattered at random, an octave or a
     * fifth above now and then; pressure pours them into a stream. */
    [TILES_GRAIN_DUST] = {
        .source = TILES_GRAIN_SRC_WAVE,
        .size_ms = 12.0f, .density = 14.0f, .jitter = 1.0f, .spray = 0.8f, .scan = 0.1f,
        .octave_up = 0.3f, .fifth = 0.15f,
        .spread = 1.0f, .skew = 0.8f,
        .size_pressure = 0.3f, .density_pressure = 1.2f, .spray_slide = 0.2f,
    },
    /* Twinkling glass: short struck grains, half of them an octave up, some a
     * fifth; pressure makes them denser. */
    [TILES_GRAIN_SHIMMER] = {
        .source = TILES_GRAIN_SRC_WAVE,
        .size_ms = 70.0f, .density = 55.0f, .jitter = 1.0f, .spray = 0.3f,
        .scatter_cents = 4.0f, .octave_up = 0.5f, .fifth = 0.25f,
        .spread = 1.0f, .skew = 0.7f,
        .size_pressure = -0.3f, .density_pressure = 0.8f,
    },
    /* Drum slot 8 (or the last one loaded) stretched to a quarter of its
     * speed; slide scrubs through it, pressure lengthens the grains. */
    [TILES_GRAIN_SCATTER] = {
        .source = TILES_GRAIN_SRC_TAPE, .slot = 7u, .root = 60u,
        .size_ms = 120.0f, .density = 28.0f, .jitter = 0.7f, .spray = 0.15f, .scan = 0.25f,
        .scatter_cents = 10.0f, .reverse = 0.25f,
        .spread = 0.8f, .skew = 0.15f,
        .size_pressure = 0.7f, .density_pressure = 1.0f, .spray_pressure = 0.3f,
    },
    /* The talk bank's vowels changing at the pace of syllables, a few
     * voices out of tune with each other: a crowd murmuring; pressure
     * thickens it, slide spreads the vowels. */
    [TILES_GRAIN_WHISPER] = {
        .source = TILES_GRAIN_SRC_WAVE,
        .size_ms = 80.0f, .density = 32.0f, .jitter = 0.5f, .spray = 0.08f, .scan = 0.6f,
        .scatter_cents = 30.0f, .octave_up = 0.1f,
        .spread = 1.0f, .skew = 0.3f,
        .size_pressure = 0.5f, .density_pressure = 1.0f, .spray_slide = 0.4f,
    },
    /* Slow swells of glass, each from its own frame, some an octave
     * down: it breathes; pressure makes them denser and shorter. */
    [TILES_GRAIN_FROST] = {
        .source = TILES_GRAIN_SRC_WAVE,
        .size_ms = 560.0f, .density = 2.5f, .jitter = 0.3f, .spray = 0.4f,
        .scatter_cents = 3.0f, .octave_down = 0.25f,
        .spread = 1.0f,
        .size_pressure = -0.5f, .density_pressure = 1.0f, .spray_pressure = 0.2f, .spray_slide = 0.3f,
    },
    /* Grains of a saw through a resonant filter, the place sweeping:
     * pressure makes them denser and shorter, slide sprays them. */
    [TILES_GRAIN_WASH] = {
        .source = TILES_GRAIN_SRC_WAVE,
        .size_ms = 200.0f, .density = 18.0f, .jitter = 0.6f, .spray = 0.3f, .scan = 0.2f,
        .scatter_cents = 8.0f, .octave_down = 0.1f, .reverse = 0.2f,
        .spread = 1.0f, .skew = 0.3f,
        .size_pressure = -0.4f, .density_pressure = 1.0f, .spray_pressure = 0.2f, .spray_slide = 0.3f,
    },
    /* Flakes: struck glass, far apart, most an octave up, some a fifth
     * over that; pressure lets more fall, slide moves them about. */
    [TILES_GRAIN_FLAKES] = {
        .source = TILES_GRAIN_SRC_WAVE,
        .size_ms = 260.0f, .density = 5.0f, .jitter = 1.0f, .spray = 0.3f,
        .scatter_cents = 5.0f, .octave_up = 0.7f, .fifth = 0.3f,
        .spread = 1.0f, .skew = 0.92f,
        .size_pressure = -0.2f, .density_pressure = 1.6f, .spray_slide = 0.3f,
    },
};
