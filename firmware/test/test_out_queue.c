/* audio/out_queue.h -- the stereo out's blocks against a clock: steady, a
 * slow block, one too slow, a pause. test/run.sh. */

#include <assert.h>
#include <stdio.h>

#include "out_queue.h"

#define BLOCK_US 333u
static uint32_t s_now;
static tiles_out_queue_t s_q;
static uint32_t playing(void) {
    return s_now / BLOCK_US % TILES_OUT_QUEUE_BLOCKS;
}
/* For `us`: fills what is due, a block taking `cost`. */
static void run(uint32_t us, uint32_t cost) {
    for (uint32_t end = s_now + us; s_now < end;) {
        int32_t b = tiles_out_queue_due(&s_q, playing());
        if (b < 0) {
            s_now += 50u;
            continue;
        }
        assert((uint32_t)b != playing()); /* never the one being heard */
        s_now += cost;
        tiles_out_queue_done(&s_q, playing());
    }
}

/* One block that takes `cost`, the rest filled before it. */
static void slow(uint32_t cost) {
    while (tiles_out_queue_due(&s_q, playing()) >= 0) {
        s_now += 100u;
        tiles_out_queue_done(&s_q, playing());
    }
    while (tiles_out_queue_due(&s_q, playing()) < 0) {
        s_now += 50u;
    }
    s_now += cost;
    tiles_out_queue_done(&s_q, playing());
}

int main(void) {
    run(20000u, 150u);
    uint32_t start = s_q.late;
    run(100000u, 300u); /* 90 % */
    assert(s_q.late == start && s_q.ready >= 1u);
    for (uint32_t i = 0; i < 20u; i++) { /* one block at 6 times its length, then steady */
        slow(6u * BLOCK_US), run(20000u, 200u);
    }
    assert(s_q.late == start);
    slow((TILES_OUT_QUEUE_BLOCKS - 1u) * BLOCK_US + 300u); /* longer than all that's ready */
    assert(s_q.late > start);
    run(20000u, 200u);

    /* Reached while being filled: late, though it's done by the next look. */
    tiles_out_queue_t q = {.playing = 1u, .ready = 0u};
    assert(tiles_out_queue_due(&q, 1u) == 2);
    tiles_out_queue_done(&q, 2u);
    assert(q.late == 1u && tiles_out_queue_due(&q, 2u) == 3 && q.late == 1u);

    /* A pause on silence isn't late. */
    tiles_out_queue_restart(&q, TILES_OUT_QUEUE_BLOCKS - 1u);
    assert(tiles_out_queue_due(&q, TILES_OUT_QUEUE_BLOCKS - 1u) == 0 && q.late == 1u); /* round again */
    tiles_out_queue_done(&q, 0u); /* the first one after it, reached while being filled */
    assert(q.late == 1u && q.filling && tiles_out_queue_due(&q, 0u) == 1);
    tiles_out_queue_done(&q, 0u);
    assert(q.filling && tiles_out_queue_due(&q, 0u) == 2);
    tiles_out_queue_done(&q, 0u);
    assert(!q.filling && q.late == 1u);
    (void)tiles_out_queue_due(&q, 5u); /* playing again: past all that's ready */
    assert(q.late > 1u);
    printf("out queue: all checks passed\n");
    return 0;
}
