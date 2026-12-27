#pragma once

/* The recorded piano's voice: 17 notes of a grand at two strengths, each
 * its first moments as recorded, then a loop that fades and darkens as that
 * note does. In stereo, kept at 3 bits a sample and decoded from flash as
 * it plays (audio/README.md, "The recorded piano"; made by tools/piano).
 * Plain C, tested on the computer (test/test_piano.c). */

#include "synth_dsp.h"
#include "synth_voice.h"

#include <stdbool.h>
#include <stdint.h>

#define TILES_PIANO_BLOCK 32u /* samples decoded at once */
#define TILES_PIANO_PAST 4u   /* kept from the block before */

/* One recording (piano_set.bin). */
typedef struct {
    uint32_t at;            /* its blocks, bytes from the set's start */
    uint16_t loop, blocks;  /* the loop's first block, and the end */
    float root;             /* the note it plays as recorded, tuned */
    float step;             /* its samples a sample out, on that note */
    float gain;
    float quick, tau_quick, tau_slow; /* the loop's fade: a share going quickly, the rest slowly (s) */
    float unused0;
    float tau_dark, dark_hz; /* its top closes in this time (s), down to here */
    float unused1;
    uint32_t key, loud;
    uint32_t pad[2];
    float predict[8][4];
} tiles_piano_note_t;

typedef struct {
    const tiles_piano_note_t *note;
    const uint8_t *data;
    float x[2][TILES_PIANO_PAST + TILES_PIANO_BLOCK];
    float back[2][TILES_PIANO_PAST]; /* the four samples before the loop */
    uint32_t block;                  /* the next to decode */
    uint32_t pos;                    /* in x, 16.16 */
    float ic[2][2];
    float a1, a2, a3;                /* the filter's */
    float oct;                       /* the brightness they are for */
    synth_env_t amp;
    float pitch, glide_coef;
    float pressure_s, slide_s;
    float quick, slow, open;         /* what is left of the fade, and of its top */
    float touch;                     /* the strike's brightness, octaves over 1 kHz */
    float level;
    bool looping;
} tiles_piano_voice_t;

void tiles_piano_voice_start(tiles_piano_voice_t *v, const synth_patch_t *patch, const synth_input_t *in, bool legato);
void tiles_piano_voice_release(tiles_piano_voice_t *v, float lift);
static inline bool tiles_piano_voice_active(const tiles_piano_voice_t *v) {
    return v->amp.stage != SYNTH_ENV_IDLE;
}
float tiles_piano_voice_level(const tiles_piano_voice_t *v);
/* Adds n (a multiple of SYNTH_CTRL) frames into l and r; l NULL: it goes on with nothing rendered. */
void tiles_piano_voice_render(tiles_piano_voice_t *v, const synth_patch_t *patch, const synth_input_t *in, float *l,
                              float *r, uint32_t n);
