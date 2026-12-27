#pragma once

/* The bowed engine: a string as waves travelling along it (bowed_string.h),
 * a bar or a glass as up to TILES_BOWED_MODES resonators (each mode a
 * decaying rotation), played by a bow through a friction curve, so it
 * sticks and slips as a real bow does. Pressure is the bow (its speed and
 * its weight), slide its rasp and tone, bend the pitch, the track's
 * Macro 2 the bow's place; a hard strike plucks it as the bow comes down,
 * a quick lift lets it ring. What's heard is the bridge; the body's
 * resonances are the track's, once for all its notes
 * (tiles_bowed_body_render). A voice fits the engine's voice slot; its
 * string and the body borrow memory from a wavetable slot. Plain C, tested
 * on the computer (test/test_bowed.c); docs/architecture/synth-engines.md,
 * "Bowed". */

#include "bowed_string.h"
#include "synth_voice.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TILES_BOWED_MODES 22u

enum { TILES_BOWED_STRING = 0, TILES_BOWED_BAR, TILES_BOWED_GLASS, TILES_BOWED_MATERIALS };

typedef struct tiles_bowed_params {
    uint8_t material;
    uint8_t modes;        /* a bar or a glass: at most this many (few sound best), 1..TILES_BOWED_MODES; a string: only in its picture */
    float stiffness;      /* not used: a string's waves all travel at one speed */
    float position;       /* where the bow touches, 0.03..0.5 of the length */
    float position_slide; /* slide moves it by this much (-: toward the bridge) */
    float position_pressure; /* and pressure: a loud bow plays nearer the bridge, brighter */
    float decay_s;        /* the lowest mode rings this long free (-60 dB) */
    float brightness;     /* 0: the high dies fast; 1: a bar's or glass's as slowly as the low */
    float force, force_pressure; /* the bow's weight, 0..1: at rest, added at full pressure */
    float force_slide;    /* added at full slide: a heavier bow, brighter (the timbre control) */
    float speed, speed_pressure; /* its speed, 0..1: velocity's share at rest, added at full pressure */
    float noise;          /* rosin: noise in the bow's grip while the string slips, 0..1 */
    float body_hz, body_res, body_mix; /* the body: its lowest resonance, how sharp (0..1), mixed in */
    float pulse;          /* a bar or a glass: the bow's pulse mixed in, 0..1; a string: its edge */
    float pulse_pressure, pulse_slide; /* pressure and slide add to it (x 1 + these; a string's edge is only these): a harder bow rasps, brighter */
    float attack_ms, release_ms; /* the bow speeding up; slowing and lifting */
} tiles_bowed_params_t;

typedef struct {
    union {
        struct { /* a bar or a glass */
            float zr[TILES_BOWED_MODES], zi[TILES_BOWED_MODES]; /* each mode's state */
            float cr[TILES_BOWED_MODES], ci[TILES_BOWED_MODES]; /* its turn and decay a sample */
        };
        tiles_string_t str; /* a string */
    };
    const synth_patch_t *patch;
    uint8_t modes;
    uint8_t units;        /* of line memory its string holds, from str.near on (0: none) */
    bool str_let_go;      /* the string's loss is the one for ringing out */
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
    float hp_x, hp_y;     /* the pulse's DC blocker; a string's edge, what lies under it */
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

static inline bool tiles_bowed_is_string(const synth_patch_t *p) {
    return p != NULL && p->engine == SYNTH_ENGINE_BOWED && p->bowed != NULL && p->bowed->material == TILES_BOWED_STRING;
}

/* Units of line memory (TILES_STRING_UNIT samples each) a note needs to
 * bend `down` semitones: 0 for a bar or a glass. */
uint32_t tiles_bowed_voice_units(const synth_patch_t *patch, float note, uint32_t down);
/* lines: that many `units`, the voice's until it ends (NULL: none; a string
 * stays silent). A legato note keeps the ones it has. */
void tiles_bowed_voice_start(tiles_bowed_voice_t *v, const synth_patch_t *patch, const synth_input_t *in,
                             uint32_t seed, bool legato, int16_t *lines, uint32_t units);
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
float tiles_bowed_body_cost(const tiles_bowed_params_t *b); /* once a track */

/* The body: a string's (an instrument's plates and air) as the eight
 * resonances of a violin's below ~1.5 kHz, scaled to body_hz, and a dense
 * net of small ones (bowed_string.h), different left and right, all
 * through the bridge, a resonant low-pass. A bar's or a glass's: one
 * resonance. A track's, run on its bowed notes' sum (they're mono). */
#define TILES_BOWED_BODY_LOW 8u
typedef struct {
    float hz, res, mix;   /* what the coefficients are for */
    uint8_t material, low;
    bool bridge;
    float b[TILES_BOWED_BODY_LOW], a1[TILES_BOWED_BODY_LOW], a2[TILES_BOWED_BODY_LOW];
    float y1[TILES_BOWED_BODY_LOW], y2[TILES_BOWED_BODY_LOW];
    float x1, x2;
    float lb, la1, la2;   /* the bridge: b0 = b2 = lb, b1 = 2 lb */
    float lx[2][2], ly[2][2];
    float dc_x, dc_y;     /* the DC blocker's last input and output */
    tiles_body_net_t net;
} tiles_bowed_body_t;

/* The notes' sum in l (they're mono), the two sides out in l and r; n even,
 * at most 16. b NULL: the body as it was (its sound has gone, it rings on).
 * lines: the track's TILES_BODY_NET_SAMPLES (NULL: a string's body does
 * without its net). */
void tiles_bowed_body_render(tiles_bowed_body_t *body, const tiles_bowed_params_t *b, int16_t *lines, float *l, float *r,
                             uint32_t n);

/* The bowed factory sounds' settings (audio/bowed_patches.c). */
enum { TILES_BOWED_CELLO = 0, TILES_BOWED_VIOLIN, TILES_BOWED_BASS, TILES_BOWED_VIBES, TILES_BOWED_GLASSES, TILES_BOWED_DRONE,
       TILES_BOWED_SOUNDS };
extern const tiles_bowed_params_t g_bowed_params[TILES_BOWED_SOUNDS];
