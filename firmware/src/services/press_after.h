#pragma once

/* Pressure after the strike, no hardware: the part of a press the hand adds
 * once the note sounds. Where the strike settled counts as 0 and only follows
 * down, so easing off and leaning in swells again (synth_dsp.h's
 * synth_press_t does the same for TILES's own sounds).
 * Tested in test/test_press_after.c. */

#include <stdint.h>

#define TILES_PRESS_AFTER_STRIKE_MS 90u
#define TILES_PRESS_AFTER_DEAD 0.03f     /* of a full press */
#define TILES_PRESS_AFTER_REST_MAX 0.75f /* a hard strike held still leaves room to press */

typedef struct {
    uint32_t on_ms;
    float rest; /* depth */
} tiles_press_after_t;

void tiles_press_after_start(tiles_press_after_t *p, uint32_t now_ms);

/* `depth` and `full` (depth of a full press) in, the depth added since the
 * strike out: 0 at first, `full` where the whole press reaches it. */
float tiles_press_after_step(tiles_press_after_t *p, float depth, float full, uint32_t now_ms);
