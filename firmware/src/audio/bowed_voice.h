#pragma once

/* The bowed engine: a string, a bar or a glass as up to TILES_BOWED_MODES
 * resonators (each mode a decaying rotation), played by a bow through a
 * friction curve, so it sticks and slips as a real bow does. Pressure is
 * the bow (its speed and its weight), slide its rasp and tone, bend the
 * pitch, the track's Macro 2 the bow's place; a hard strike
 * plucks it as the bow comes down, a quick lift lets it ring. What's heard
 * is the bridge (every mode's speed) and a little of the bow's own pulse
 * (the brightness a low note's few modes can't reach); the body's
 * resonances are the track's, once for all its notes
 * (tiles_bowed_body_render). A voice fits the engine's voice slot: no RAM
 * of its own. Plain C, tested on the computer (test/test_bowed.c);
 * docs/architecture/synth-engines.md, "Bowed". */

#include "synth_voice.h"

#include <stdbool.h>
#include <stdint.h>

#define TILES_BOWED_MODES 22u

enum { TILES_BOWED_STRING = 0, TILES_BOWED_BAR, TILES_BOWED_GLASS, TILES_BOWED_MATERIALS };

typedef struct tiles_bowed_params {
    uint8_t material;
    uint8_t modes;        /* at most this many (a bar or glass sounds best with few), 1..TILES_BOWED_MODES */
    float stiffness;      /* a string's inharmonicity (0: ideal), 0..0.002 */
    float position;       /* where the bow touches, 0.03..0.5 of the length */
    float position_slide; /* slide moves it by this much (-: toward the bridge) */
    float position_pressure; /* and pressure: a loud bow plays nearer the bridge, brighter */
    float decay_s;        /* the lowest mode rings this long free (-60 dB) */
    float brightness;     /* 0: high modes die fast; 1: as slowly as the low */
    float force, force_pressure; /* the bow's weight, 0..1: at rest, added at full pressure */
    float force_slide;    /* added at full slide: a heavier bow, brighter (the timbre control) */
    float speed, speed_pressure; /* its speed, 0..1: velocity's share at rest, added at full pressure */
    float noise;          /* rosin: noise in the bow's grip while the string slips, 0..1 */
    float body_hz, body_res, body_mix; /* the body: its lowest resonance, how sharp (0..1), mixed in */
    float pulse;          /* the bow's pulse mixed in, 0..1 */
    float pulse_pressure, pulse_slide; /* pressure and slide add to it (x 1 + these): a harder bow rasps, brighter */
    float attack_ms, release_ms; /* the bow speeding up; slowing and lifting */
} tiles_bowed_params_t;

typedef struct {
    float zr[TILES_BOWED_MODES], zi[TILES_BOWED_MODES]; /* each mode's state */
    float cr[TILES_BOWED_MODES], ci[TILES_BOWED_MODES]; /* its turn and decay a sample */
    const synth_patch_t *patch;
    uint8_t modes;
    bool sounding;
    bool released;
    bool bowing;          /* the bow on the string (false: not yet, or lifted: ringing) */
    bool up;              /* an up-bow: its speed runs the other way */
    float semis;          /* the pitch the coefficients are for */
    float pitch;          /* the note with its own tuning, settled or glided so far */
    float tune;           /* this note's few cents off true (a player's intonation) */
    float bow, bow_to;    /* the bow's speed and where it's heading */
    float force;
    float x;              /* the bow's place kappa and sum_phi are for */
    float pressure_s, slide_s;
    float kappa;          /* 1 / the modes' shapes squared, summed at the bow */
    float sum_phi;        /* the modes' shapes summed: a push's share at the bridge */
    float push[4];        /* the bow's pushes over the last pass, given at the next */
    float hp_x, hp_y;     /* the pulse's DC blocker */
    float vib_phase, age; /* the vibrato's turn; seconds since the bow came on (negative: a pluck before it) */
    float hand;           /* the player's own vibrato (synth_hand_follow()) */
    float ramp;           /* the bow's speed gained a sample while it starts (0: started) */
    float bite;           /* seconds the start's extra weight holds yet */
    float stroke;         /* bow left in this stroke (seconds at full speed) */
    float turn;           /* seconds the bow change goes on yet */
    float ring;           /* let go: the time it dies away in (-60 dB), set by the lift */
    float drift[5];       /* slow wander: vibrato rate, vibrato depth, weight, speed, pitch */
    float tone[2];        /* the tone filter's state (two one-pole low-passes: 12 dB an octave) */
    float energy;         /* the output, smoothed: ringing out, and the guard */
    uint32_t rng;
} tiles_bowed_voice_t;

void tiles_bowed_voice_start(tiles_bowed_voice_t *v, const synth_patch_t *patch, const synth_input_t *in,
                             uint32_t seed, bool legato);
/* lift: 0..1, or SYNTH_LIFT_NONE. A quick lift takes the bow off and lets
 * the string ring; a slow one stops the bow on it. */
void tiles_bowed_voice_release(tiles_bowed_voice_t *v, float lift);

static inline bool tiles_bowed_voice_active(const tiles_bowed_voice_t *v) {
    return v->sounding;
}

/* About 0..1, for the engine's voice stealing. */
static inline float tiles_bowed_voice_level(const tiles_bowed_voice_t *v) {
    return v->energy;
}

/* Adds n frames into l and r. */
void tiles_bowed_voice_render(tiles_bowed_voice_t *v, const synth_input_t *in, float *l, float *r, uint32_t n);

/* Cycles a voice-sample before it's measured (the engine's guard). */
float tiles_bowed_cost(const tiles_bowed_params_t *b);

/* The body: a string's (an instrument's plates and air) as resonances
 * after a violin's, scaled to body_hz: eight below ~1.5 kHz shared by both
 * sides, three above a side, a little apart left and right (the radiation
 * turns from note to note up there), all through the bridge, a resonant
 * low-pass. A bar's or a glass's: one resonance. A track's, run on its
 * bowed notes' sum (they're mono). */
#define TILES_BOWED_BODY_LOW 8u
#define TILES_BOWED_BODY_HIGH 3u /* a side */
#define TILES_BOWED_BODY_SECTIONS (TILES_BOWED_BODY_LOW + 2u * TILES_BOWED_BODY_HIGH)
typedef struct {
    float hz, res, mix;   /* what the coefficients are for */
    uint8_t material, low, high;
    bool bridge;
    float b[TILES_BOWED_BODY_SECTIONS], a1[TILES_BOWED_BODY_SECTIONS], a2[TILES_BOWED_BODY_SECTIONS];
    float y1[TILES_BOWED_BODY_SECTIONS], y2[TILES_BOWED_BODY_SECTIONS];
    float x1, x2;
    float lb, la1, la2;   /* the bridge: b0 = b2 = lb, b1 = 2 lb */
    float lx[2][2], ly[2][2];
    float dc_x, dc_y;     /* the DC blocker's last input and output */
} tiles_bowed_body_t;

/* The notes' sum in l (they're mono), the two sides out in l and r; n even,
 * at most 16. b NULL: the body as it was (its sound has gone, it rings on). */
void tiles_bowed_body_render(tiles_bowed_body_t *body, const tiles_bowed_params_t *b, float *l, float *r, uint32_t n);

/* The bowed factory sounds' settings (audio/bowed_patches.c). */
enum { TILES_BOWED_CELLO = 0, TILES_BOWED_VIOLIN, TILES_BOWED_BASS, TILES_BOWED_VIBES, TILES_BOWED_GLASSES, TILES_BOWED_DRONE,
       TILES_BOWED_SOUNDS };
extern const tiles_bowed_params_t g_bowed_params[TILES_BOWED_SOUNDS];
