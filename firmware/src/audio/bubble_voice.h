#pragma once

/* The bubble engine: a note is a stream of bubbles. Each is a small tone
 * that rises as it dies away (a bubble's own sound: van den Doel, "Physically
 * based models for liquid sounds", 2005), or rises onto its note and rings
 * there. What it is made of, where it lands and when it comes are the
 * sound's. Plain C, tested on the computer (test/test_signature.c). */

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
    /* All 0: a plain bubble, coming freely. */
    float settle;        /* 0..1: the share of the rise done at once, up onto the note */
    float settle_ms;     /* the time it takes */
    float shine;         /* glass: how bright it is struck (0: a plain tone) */
    float ratio;         /* the shine's pitch against the bubble's */
    float shine_life;    /* the shine's share of the bubble's life */
    float shine_rest;    /* the share of its shine a bubble keeps while it rings */
    float reach;         /* octaves the stream climbs above the note (0: it stays) */
    float climb;         /* 1 each bubble a step above the last, 0 anywhere, -1 down */
    float stride;        /* with one note held: scale steps a climb (2: thirds) */
    float from;          /* octaves above the note the stream starts */
    float grid;          /* sixteenths a step; 0: they come freely (rate) */
    float hits;          /* bubbles in 16 steps (0: quiet until leaned on) */
    float hits_pressure; /* more at full pressure */
    float weave;         /* steps each held note's pattern sits behind the one below it */
    float loose_ms;      /* how far a bubble strays off the grid */
} tiles_bubble_params_t;

enum { TILES_BUBBLE_POP = 0, TILES_BUBBLE_FIZZ, TILES_BUBBLE_DROP, TILES_BUBBLE_BOIL, TILES_BUBBLE_PEBBLE,
       TILES_BUBBLE_LAVA, TILES_BUBBLE_SELTZER, TILES_BUBBLE_ICICLE, TILES_BUBBLE_PUDDLE, TILES_BUBBLE_SOUNDS };
extern const tiles_bubble_params_t g_bubble_factory[TILES_BUBBLE_SOUNDS];

/* What a track's bubbles follow: the tempo's place, the key, its held notes. */
typedef struct {
    float at;             /* sixteenths into the song */
    float step;           /* what a sample adds */
    uint16_t scale;       /* the key's notes, a bit a semitone from C */
    uint16_t held;        /* the held notes, the same way */
    uint8_t low[128 / 8]; /* the held notes, a bit each */
} tiles_bubble_world_t;

typedef struct {
    float phase, inc, k;  /* turns; a turn's share a sample; the rise a sample */
    float amp, decay;     /* level; its fall a sample */
    float gl, gr;         /* pan */
    float in, in_step;    /* how far in it is, 0..1, and what a control step adds */
    float dip, dip_k;     /* octaves still under its note; what a control step leaves of them */
    float shine, shine_k; /* turns of phase; its fall a sample */
    float mod, rest;      /* the shine's phase; what is left of it while it rings */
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
    float born;       /* samples since the strike */
    float wait;       /* samples until the step's bubble (< 0: none) */
    float wait_gain;
    int32_t at_step;  /* the grid's last */
    uint8_t walk;     /* bubbles climbed */
    uint32_t rng;
} tiles_bubble_voice_t;

void tiles_bubble_voice_start(tiles_bubble_voice_t *v, const synth_patch_t *patch, const synth_input_t *in,
                              uint32_t seed, bool legato);
void tiles_bubble_voice_release(tiles_bubble_voice_t *v, float lift);
bool tiles_bubble_voice_active(const tiles_bubble_voice_t *v);
float tiles_bubble_voice_level(const tiles_bubble_voice_t *v);
/* Adds n frames into l and r (l NULL: it goes on with nothing rendered); `key`: the note as played, `world`: its track's (NULL: none). */
void tiles_bubble_voice_render(tiles_bubble_voice_t *v, const synth_patch_t *patch, const tiles_bubble_world_t *world,
                               uint8_t key, const synth_input_t *in, float *l, float *r, uint32_t n);
