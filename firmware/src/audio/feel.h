#pragma once

/* What the motors take from the sound: how loud each note really is, its
 * tremolo, chop, bubbles and decay with it, and how a sound wants to be
 * felt (synth_patch_t.feel). The motors' side is services/feel_core.h. */

#include <stdint.h>

struct synth_patch;

enum { TILES_FEEL_STRIKE = 0, TILES_FEEL_FOLLOW, TILES_FEEL_EDGE };
#define TILES_FEEL_AS_MADE 0u /* a setting left to the sound's kind */
#define TILES_FEEL_BYTE(x) ((uint8_t)(1.5f + 200.0f * (x)))
#define TILES_FEEL_BYTE_MAX 201u
#define TILES_FEEL_ANY_NOTE 0xFFu /* any on the channel: a chord's (tiles_audio_engine_feel()) */

/* A sound's feel, 0..1 each. */
typedef struct {
    float strike; /* the knock as the note starts: 0 none, 1 the whole of it */
    float follow; /* what it does after: 0 the hand's pressure, 1 the sound */
    float edge;   /* 0 smooth, 1 every rise and fall sharpened */
} tiles_feel_t;

/* `p`'s own settings, the rest as its group or its engine does. */
tiles_feel_t tiles_feel_of(const struct synth_patch *p);

/* A note's energy, smoothed over ~12 ms from two samples a block: what a
 * voice adds to l and r, `was` from before it (feel_before()). The highs
 * count for more, as they do to the ear: a filter opening is felt. */
#define TILES_FEEL_SMOOTH (1.0f / 36.0f)
#define TILES_FEEL_BRIGHT 12.0f
typedef struct {
    float l0, l1, r0, r1;
} tiles_feel_was_t;

static inline tiles_feel_was_t tiles_feel_before(const float *l, const float *r, uint32_t n) {
    return (tiles_feel_was_t){l[n - 2u], l[n - 1u], r[n - 2u], r[n - 1u]};
}

/* `g`: the gain it goes on through. */
static inline float tiles_feel_after(float e, const float *l, const float *r, uint32_t n, tiles_feel_was_t was, float g) {
    float x = l[n - 1u] - was.l1, y = r[n - 1u] - was.r1, dx = x - (l[n - 2u] - was.l0), dy = y - (r[n - 2u] - was.r0);
    float now = g * g * (x * x + y * y + TILES_FEEL_BRIGHT * (dx * dx + dy * dy));
    return e + (now - e) * TILES_FEEL_SMOOTH;
}
