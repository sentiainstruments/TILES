#pragma once

/* Pressure after the strike, for MIDI and CV: the part of a press the hand
 * adds once the note sounds, by the rule TILES's own sounds follow
 * (audio/synth_dsp.h, synth_press_added()). No hardware.
 * Tested in test/test_press_after.c. */

#include "../audio/synth_dsp.h"

#include <stdint.h>

typedef struct {
    synth_press_t press;
    uint32_t last_ms;
} tiles_press_after_t;

void tiles_press_after_start(tiles_press_after_t *p, uint32_t now_ms);

/* `depth` and `full` (depth of a full press) in, the depth added since the
 * strike out: 0 at first, `full` where the lean reaches it. */
float tiles_press_after_step(tiles_press_after_t *p, float depth, float full, uint32_t now_ms);
