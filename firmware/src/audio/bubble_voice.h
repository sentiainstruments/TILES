#pragma once

/* The bubble engine: a note is a stream of bubbles, each a sine whose pitch
 * rises as it dies away (a bubble's own sound: van den Doel, "Physically
 * based models for liquid sounds", 2005). Bigger bubbles are deeper and
 * longer. The strike sets the first ones, pressure how many keep coming;
 * tilt and the morph glide them up to a fifth higher and make new ones
 * smaller. Plain C, tested on the computer (test/test_signature.c). */

#include "synth_dsp.h"
#include "synth_voice.h"

#include <stdbool.h>
#include <stdint.h>

#define TILES_BUBBLES_MAX 6u /* sounding at once a note: the quietest gives way */

typedef struct tiles_bubble_params {
    float rate;          /* bubbles a second while held (0: the strike's only) */
    float rate_pressure; /* more a second at full pressure */
    float size;          /* 0 small (high, quick) .. 1 big (deep, long) */
    float size_spread;   /* 0..1: how much each bubble's size differs */
    float size_velocity; /* -1..1: a hard strike's bubbles bigger */
    float rise;          /* octaves a bubble rises over its life */
    float decay_ms;      /* a middle-sized bubble's time to fade by 60 dB */
    float pitch_spread;  /* semitones a bubble may sit off its place */
    float scale_lock;    /* 0..1: a bubble off the note lands on an octave or a fifth */
    float spread;        /* 0..1: stereo */
    float tone;          /* 0 a pure sine .. 1 glassy (odd harmonics) */
    float burst;         /* bubbles at the strike, 1..6 */
} tiles_bubble_params_t;

enum { TILES_BUBBLE_POP = 0, TILES_BUBBLE_FIZZ, TILES_BUBBLE_DROP, TILES_BUBBLE_BOIL, TILES_BUBBLE_GLASS,
       TILES_BUBBLE_LAVA, TILES_BUBBLE_SELTZER, TILES_BUBBLE_SOUNDS };
extern const tiles_bubble_params_t g_bubble_factory[TILES_BUBBLE_SOUNDS];

typedef struct {
    float phase, inc, k;  /* turns; a turn's share a sample; the rise a sample */
    float amp, decay;     /* level; its fall a sample */
    float gl, gr;         /* pan */
    float in, in_step;    /* how far in it is, 0..1, and what a control step adds */
} tiles_bubble_t;

typedef struct {
    tiles_bubble_t b[TILES_BUBBLES_MAX];
    synth_env_t amp;
    float pitch, glide_coef;
    float pressure_s, morph_s;
    float shift;      /* semitones the tilt and morph have moved the bubbles */
    float level;      /* last block's */
    float until_next; /* to the next bubble: falls by the rate a sample, one at 0 */
    float bright;     /* the strike's brightness, fading */
    uint32_t rng;
} tiles_bubble_voice_t;

void tiles_bubble_voice_start(tiles_bubble_voice_t *v, const synth_patch_t *patch, const synth_input_t *in,
                              uint32_t seed, bool legato);
void tiles_bubble_voice_release(tiles_bubble_voice_t *v, float lift);
bool tiles_bubble_voice_active(const tiles_bubble_voice_t *v);
float tiles_bubble_voice_level(const tiles_bubble_voice_t *v);
/* Adds n frames into l and r. */
void tiles_bubble_voice_render(tiles_bubble_voice_t *v, const synth_patch_t *patch, const synth_input_t *in, float *l,
                               float *r, uint32_t n);
