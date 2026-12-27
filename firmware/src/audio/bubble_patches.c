#include "bubble_voice.h"

/* The factory bubbles (tuned by render and by ear; the sounds that play
 * them in factory_presets.c). */
const tiles_bubble_params_t g_bubble_factory[TILES_BUBBLE_SOUNDS] = {
    /* One round pop a strike, on the note, rising a little: a bubbly pluck. */
    [TILES_BUBBLE_POP] = {.rate = 0.0f, .rate_pressure = 6.0f, .size = 0.35f, .size_spread = 0.15f,
                          .size_velocity = -0.3f, .rise = 0.45f, .decay_ms = 260.0f, .pitch_spread = 0.0f,
                          .scale_lock = 1.0f, .spread = 0.3f, .tone = 0.15f, .burst = 1.0f},
    /* Fine fizz around the note, more as you lean: a sparkling air. */
    [TILES_BUBBLE_FIZZ] = {.rate = 5.0f, .rate_pressure = 40.0f, .size = 0.15f, .size_spread = 0.6f,
                           .size_velocity = 0.0f, .rise = 0.8f, .decay_ms = 140.0f, .pitch_spread = 12.0f,
                           .scale_lock = 0.85f, .spread = 0.9f, .tone = 0.05f, .burst = 3.0f},
    /* One deep drop, long, its rise slow: water under a bass or keys. */
    [TILES_BUBBLE_DROP] = {.rate = 0.0f, .rate_pressure = 3.0f, .size = 0.8f, .size_spread = 0.1f,
                           .size_velocity = 0.2f, .rise = 0.3f, .decay_ms = 700.0f, .pitch_spread = 0.0f,
                           .scale_lock = 1.0f, .spread = 0.2f, .tone = 0.0f, .burst = 1.0f},
    /* A slow boil in key, wide: a pad of bubbles. */
    [TILES_BUBBLE_BOIL] = {.rate = 9.0f, .rate_pressure = 22.0f, .size = 0.5f, .size_spread = 0.8f,
                           .size_velocity = 0.0f, .rise = 0.4f, .decay_ms = 380.0f, .pitch_spread = 7.0f,
                           .scale_lock = 1.0f, .spread = 1.0f, .tone = 0.1f, .burst = 2.0f},
    /* Soft glass; leaned on, more of it an octave up and down, in time. */
    [TILES_BUBBLE_PEBBLE] = {.size = 0.45f, .size_spread = 0.12f, .size_velocity = -0.1f, .rise = 0.3f,
                             .decay_ms = 900.0f, .pitch_spread = 12.0f, .scale_lock = 1.0f, .spread = 0.8f,
                             .burst = 1.0f, .settle = 1.0f, .settle_ms = 26.0f, .shine = 0.18f, .ratio = 2.0f,
                             .shine_life = 0.25f, .shine_rest = 0.1f, .grid = 1.0f, .hits_pressure = 8.0f, .weave = 1.0f, .loose_ms = 5.0f},
    /* Big slow bubbles an octave down, rising far: a low gurgle. */
    [TILES_BUBBLE_LAVA] = {.rate = 3.0f, .rate_pressure = 9.0f, .size = 0.9f, .size_spread = 0.3f,
                           .size_velocity = -0.2f, .rise = 0.9f, .decay_ms = 900.0f, .pitch_spread = 5.0f,
                           .scale_lock = 1.0f, .spread = 0.6f, .tone = 0.2f, .burst = 1.0f},
    /* A dense hiss of tiny bubbles in key, wide: air that sparkles. */
    [TILES_BUBBLE_SELTZER] = {.rate = 18.0f, .rate_pressure = 60.0f, .size = 0.08f, .size_spread = 0.4f,
                              .size_velocity = 0.0f, .rise = 1.2f, .decay_ms = 90.0f, .pitch_spread = 19.0f,
                              .scale_lock = 0.9f, .spread = 1.0f, .tone = 0.0f, .burst = 4.0f},
    /* An icy pluck; leaned on, it climbs the held chord, or the key by thirds. */
    [TILES_BUBBLE_ICICLE] = {.size = 0.4f, .size_spread = 0.08f, .size_velocity = -0.2f, .rise = 0.5f,
                             .decay_ms = 560.0f, .spread = 0.7f, .burst = 2.0f, .settle = 1.0f, .settle_ms = 17.0f,
                             .shine = 0.26f, .ratio = 4.0f, .shine_life = 0.16f, .shine_rest = 0.05f, .reach = 1.5f,
                             .climb = 1.0f, .stride = 2.0f, .grid = 1.0f, .hits_pressure = 9.0f, .weave = 1.0f,
                             .loose_ms = 3.0f},
    /* Wet drops for a bass: one a strike; leaned on, they bounce from an octave up. */
    [TILES_BUBBLE_PUDDLE] = {.size = 0.55f, .size_spread = 0.1f, .size_velocity = 0.2f, .rise = 1.3f,
                             .decay_ms = 330.0f, .spread = 0.5f, .burst = 1.0f, .settle = 1.0f, .settle_ms = 34.0f,
                             .shine = 0.16f, .ratio = 2.0f, .shine_life = 0.3f, .shine_rest = 0.1f, .reach = 2.0f,
                             .climb = 0.6f, .stride = 4.0f, .from = 1.0f, .grid = 1.0f, .hits_pressure = 8.0f,
                             .loose_ms = 3.0f},
};
