#include "bubble_voice.h"

/* The factory bubbles (first guesses, tuned by render; the sounds that play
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
    /* Glassy bubbles that ring: a bell with water in it. */
    [TILES_BUBBLE_GLASS] = {.rate = 0.0f, .rate_pressure = 8.0f, .size = 0.3f, .size_spread = 0.3f,
                            .size_velocity = -0.2f, .rise = 0.12f, .decay_ms = 1100.0f, .pitch_spread = 0.0f,
                            .scale_lock = 1.0f, .spread = 0.5f, .tone = 0.8f, .burst = 2.0f},
    /* Big slow bubbles an octave down, rising far: a low gurgle. */
    [TILES_BUBBLE_LAVA] = {.rate = 3.0f, .rate_pressure = 9.0f, .size = 0.9f, .size_spread = 0.3f,
                           .size_velocity = -0.2f, .rise = 0.9f, .decay_ms = 900.0f, .pitch_spread = 5.0f,
                           .scale_lock = 1.0f, .spread = 0.6f, .tone = 0.2f, .burst = 1.0f},
    /* A dense hiss of tiny bubbles in key, wide: air that sparkles. */
    [TILES_BUBBLE_SELTZER] = {.rate = 18.0f, .rate_pressure = 60.0f, .size = 0.08f, .size_spread = 0.4f,
                              .size_velocity = 0.0f, .rise = 1.2f, .decay_ms = 90.0f, .pitch_spread = 19.0f,
                              .scale_lock = 0.9f, .spread = 1.0f, .tone = 0.0f, .burst = 4.0f},
};
