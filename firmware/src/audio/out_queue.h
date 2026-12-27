#pragma once

/* The stereo out's ring of blocks, by number: which to fill next, and
 * whether one was reached before it was filled. The block playing is never
 * written. No hardware; tested (test/test_out_queue.c). */

#include <stdbool.h>
#include <stdint.h>

#define TILES_OUT_QUEUE_BLOCKS 8u /* a power of 2: small blocks and many, for the most slack in the RAM there is */

typedef struct {
    uint32_t playing; /* as last looked at */
    uint32_t ready;   /* filled, after the one playing */
    uint32_t late;    /* blocks heard before they were filled */
    uint32_t low;     /* the fewest ready when one was due (set by whoever reads it) */
    bool filling;     /* after a pause: silence plays until two are ready, none late */
} tiles_out_queue_t;

static inline uint32_t tiles_out_queue_went(const tiles_out_queue_t *q, uint32_t playing) {
    return (playing - q->playing) & (TILES_OUT_QUEUE_BLOCKS - 1u);
}

/* The block to fill now, or -1. */
static inline int32_t tiles_out_queue_due(tiles_out_queue_t *q, uint32_t playing) {
    uint32_t went = tiles_out_queue_went(q, playing);
    q->playing = playing;
    if (went > q->ready) {
        q->late += q->filling ? 0u : went - q->ready;
        q->ready = 0u;
    } else {
        q->ready -= went;
    }
    q->low = q->ready < q->low && !q->filling ? q->ready : q->low;
    return q->ready < TILES_OUT_QUEUE_BLOCKS - 1u
               ? (int32_t)((playing + 1u + q->ready) & (TILES_OUT_QUEUE_BLOCKS - 1u))
               : -1;
}

/* That block is filled. Reached while it was being written, it's late too. */
static inline void tiles_out_queue_done(tiles_out_queue_t *q, uint32_t playing) {
    if (tiles_out_queue_went(q, playing) > q->ready && !q->filling) {
        q->late++;
    }
    q->ready++;
    q->filling = q->filling && q->ready < 2u;
}

/* After a pause (a flash write, on silence): nothing is ready, none late. */
static inline void tiles_out_queue_restart(tiles_out_queue_t *q, uint32_t playing) {
    q->playing = playing;
    q->ready = 0u;
    q->filling = true;
}
