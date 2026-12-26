#pragma once

/* A string as two waves travelling between the bow, the bridge and the
 * finger, in 16-bit lines: every harmonic there is. The bow's friction is
 * solved each sample, with its memory of sticking or slipping. A force is
 * counted as the speed it gives (synth-engines.md, "Bowed"). */

#include <stdbool.h>
#include <stdint.h>

/* The lines' memory comes in units (the engine's pool): one carries a
 * period of TILES_STRING_UNIT_PERIOD samples (C2 and up), two a C1. */
#define TILES_STRING_UNIT 848u
#define TILES_STRING_UNIT_PERIOD 739u
#define TILES_STRING_PLACE_MAX 0.21f /* the farthest bow the bridge's side of a unit holds */

typedef struct {
    int16_t *near, *far;       /* the bow to the bridge and back, the bow to the finger and back */
    uint16_t near_n, far_n, near_w, far_w;
    float longest;             /* the period its memory holds */
    float period, place;       /* where the delays stand (they move in a ramp over a block) */
    float loss, gain, loss_hz; /* a trip's one-pole and gain, for this pitch */
    float late;                /* the one-pole's own delay */
    float lp, hair;
    bool slips;
} tiles_string_t;

/* The bow over a block, speeds as the string's. */
typedef struct {
    bool on;            /* the string (false: lifted, or not yet) */
    float limit;        /* the grip's most */
    float rasp, jitter; /* the hair's noise: on the grip while it slips, on the bow's speed */
    float speed, ramp, to, k; /* its speed: `ramp` more a sample up to `to`, then eased there */
} tiles_string_bow_t;

void tiles_string_init(tiles_string_t *s, int16_t *lines, uint32_t units, float period, float place);
/* A trip's loss: rings ring_s at the lowest harmonic, top_s at 5 kHz. */
void tiles_string_loss(tiles_string_t *s, float hz, float ring_s, float top_s);
/* Already in one slip a period, under a bow at `speed`. */
void tiles_string_seed(tiles_string_t *s, float speed);
/* Let go by a finger at `at` of its length from the bridge. */
void tiles_string_pluck(tiles_string_t *s, float at, float amount);
/* n samples at the bridge; the bow's speed is left where it got to. */
void tiles_string_run(tiles_string_t *s, tiles_string_bow_t *b, float period, float place, uint32_t *rng, float *out,
                      uint32_t n);

/* The body's dense part: eight short lines fed back on each other, a
 * resonance every ~50 Hz. Four go to the middle, four to the sides. */
#define TILES_BODY_NET_LINES 8u
#define TILES_BODY_NET_SAMPLES 1024u
typedef struct {
    int16_t *lines; /* NULL: not set */
    uint8_t len[TILES_BODY_NET_LINES], pos[TILES_BODY_NET_LINES];
    float gain[TILES_BODY_NET_LINES], lp[TILES_BODY_NET_LINES], loss;
    float hp, k_hp; /* what goes in, high-passed */
} tiles_body_net_t;

/* Its memory cleared: size 1 a violin's, up to 1.15. */
void tiles_body_net_set(tiles_body_net_t *b, int16_t *lines, float size, float from_hz);
/* Adds the body's answer to `in`, n <= 16 samples, into l and r. */
void tiles_body_net_run(tiles_body_net_t *b, const float *in, float level, float *l, float *r, uint32_t n);
