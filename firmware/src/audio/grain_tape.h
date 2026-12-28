#pragma once

/* The recordings granular sounds play (a sample slot each, sample_slot.h),
 * read straight from flash as the grains move: no RAM of their own. Plain
 * 16-bit slots, or packed ones: 4 bits a sample in blocks of 128 that can
 * each be started at, so a grain begins anywhere ("The packed recording",
 * audio/README.md; packed by tools/grain). Plain C, tested on the computer
 * (test/test_grain_tape.c). */

#include <stdbool.h>
#include <stdint.h>

#define TILES_TAPE_SLOTS 8u
#define TILES_TAPE_BLOCK 128u       /* samples */
#define TILES_TAPE_BLOCK_BYTES 80u  /* the 4 samples before it, scales and predictor, 64 bytes of codes */
#define TILES_TAPE_HEAD_BYTES 160u  /* 16 predictors (4 taps, Q12, the oldest first), its RMS level (u16), 30 spare */
#define TILES_TAPE_PREDICTORS 16u

typedef struct {
    const uint8_t *data; /* whole 32-bit words */
    uint32_t frames;     /* 0: nothing there */
    uint8_t channels;    /* 1 or 2; 0: packed */
    float gain;          /* brings it to one loudness */
} tiles_tape_t;

/* Where a reader is: the sample it decodes next (even: it goes by pairs),
 * and the two pairs before it, each the older sample below. */
typedef struct {
    uint32_t next;
    uint32_t past, before;
} tiles_tape_reader_t;
#define TILES_TAPE_NOWHERE 0xFFFFFFFFu /* a reader's `next` before its first read */

/* Core 0, as a slot changes. */
void tiles_tape_clear(uint8_t slot);
void tiles_tape_set(uint8_t slot, const uint8_t *data, uint32_t frames, uint8_t channels);

/* The slot's recording, else the last slot's that has one; NULL: none. */
const tiles_tape_t *tiles_tape_find(uint8_t slot);

/* Bytes a packed recording of `frames` takes. */
uint32_t tiles_tape_packed_bytes(uint32_t frames);

/* Samples from..from + n - 1 (inside the recording; a stereo one mixed to
 * mono), in room (n + TILES_TAPE_SPARE samples): where the first is. Reading
 * on from where the last read ended is cheap. */
#define TILES_TAPE_SPARE 6u
const int16_t *tiles_tape_read(const tiles_tape_t *t, tiles_tape_reader_t *r, uint32_t from, uint32_t n,
                               int16_t *room);
