#pragma once

/* A drum pad's hits (drum_seq.c, deck.c). Every hit is measured alike: a
 * fixed time after the key passes the strike depth, the depth reached by
 * then is how hard it was. The key coming part of the way back up makes the
 * pad ready again, finger on it or not. Tested in test_drum_strike.c. */

#include <stdbool.h>
#include <stdint.h>

#include "tune.h"

#define TILES_DRUM_STRIKE_PADS 8u
/* After a hit the key springs back and rings: not another hit. First guess. */
#define TILES_DRUM_STRIKE_MASK_MS 30u

/* One pass of drum `d` (0-7): its touch, and its depth as read at
 * `sample_ms`. `full` is the depth that is as hard as it gets. True on a
 * hit, `*peak` the depth it reached. */
bool tiles_drum_strike_feed(uint8_t d, bool touched, float depth, uint32_t sample_ms, uint32_t now_ms, float full,
                            float *peak);

/* The finger on it is doing something else: no hit until it lifts. */
void tiles_drum_strike_ignore(uint8_t d);

/* Hit, or ignored, and not ready again yet. */
bool tiles_drum_strike_is_down(uint8_t d);

/* The last hits, for tuning: the depth at each reading from the crossing,
 * and the deepest until the key came up. */
#define TILES_DRUM_STRIKE_TRACE 8u
typedef struct {
    uint8_t drum, velocity, count;
    uint16_t depth[TILES_DRUM_STRIKE_TRACE];
    uint16_t deepest;
} tiles_drum_strike_log_t;
#define TILES_DRUM_STRIKE_LOG 12u
/* The hit just returned went out at this velocity. */
void tiles_drum_strike_sent(uint8_t d, uint8_t velocity);
/* `back` hits ago (0 the last); false past the log. */
bool tiles_drum_strike_log(uint8_t back, tiles_drum_strike_log_t *out);
