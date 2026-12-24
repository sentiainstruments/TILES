/* services/arp_core.c: the order held pads play in, the grid and the gate. */

#include "arp_core.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static tiles_arp_t a;
static uint32_t at;
static uint8_t heard[64], heard_n; /* pads, in the order they started */
static uint32_t heard_at[64], ended_at;

static void go(uint32_t pulses) {
    for (uint32_t i = 0; i < pulses; i++) {
        uint8_t before = a.sounding;
        tiles_arp_step_t s = tiles_arp_advance(&a, ++at, false);
        assert(s.off == 0u || s.off == before); /* only what sounds ends */
        assert(s.on == 0u || before == 0u || s.off == before); /* one at a time */
        if (s.off != 0u) {
            ended_at = at;
        }
        if (s.on != 0u) {
            heard[heard_n] = s.on;
            heard_at[heard_n++] = at;
        }
    }
}

static void reset(uint32_t from) {
    memset(&a, 0, sizeof(a));
    heard_n = 0u;
    at = from;
    (void)tiles_arp_advance(&a, at, true);
}

static void test_order(void) {
    reset(0u);
    assert(tiles_arp_press(&a, 5u, 60u, 100u)); /* the first plays at once */
    assert(!tiles_arp_press(&a, 1u, 67u, 90u) && !tiles_arp_press(&a, 9u, 64u, 80u));
    go(12u * 6u);
    static const uint8_t up[] = {9u, 1u, 5u, 9u, 1u, 5u};
    assert(heard_n == 6u && memcmp(heard, up, 6u) == 0);
    for (uint8_t i = 0; i < 6u; i++) {
        assert(heard_at[i] == 12u * (i + 1u)); /* eighths */
    }
    go(TILES_ARP_GATE_PULSES);
    assert(ended_at == 72u + TILES_ARP_GATE_PULSES);
    /* One joins, one leaves, both where they belong in the round. */
    assert(!tiles_arp_press(&a, 12u, 62u, 70u));
    assert(!tiles_arp_release(&a, 9u)); /* it isn't sounding: nothing to end */
    heard_n = 0u;
    go(36u);
    static const uint8_t then[] = {12u, 1u, 5u};
    assert(heard_n == 3u && memcmp(heard, then, 3u) == 0);
    /* The same note on two pads: both, by pad. */
    reset(0u);
    (void)tiles_arp_press(&a, 3u, 60u, 100u);
    (void)tiles_arp_press(&a, 7u, 60u, 100u);
    go(24u);
    assert(heard_n == 2u && heard[0] == 7u && heard[1] == 3u);
    /* One alone repeats. */
    assert(tiles_arp_release(&a, 3u) || a.sounding == 0u);
    heard_n = 0u;
    go(24u);
    assert(heard_n == 2u && heard[0] == 7u && heard[1] == 7u);
}

static void test_grid(void) {
    /* Just before a step: that step was its first note's. */
    reset(100u); /* the next eighth is 108 */
    go(4u);
    assert(tiles_arp_press(&a, 1u, 60u, 100u)); /* at 104 */
    go(20u);
    assert(heard_n == 1u && heard_at[0] == 120u);
    /* Just after: the next eighth is a step. */
    reset(108u);
    go(1u);
    assert(tiles_arp_press(&a, 1u, 60u, 100u));
    go(12u);
    assert(heard_n == 1u && heard_at[0] == 120u);
    /* Pulses missed: one note, not a burst. */
    tiles_arp_step_t s = tiles_arp_advance(&a, 145u, false);
    assert(s.on == 1u);
    assert(tiles_arp_advance(&a, 145u, false).on == 0u);
}

static void test_jump(void) {
    /* The song starts under held notes: the one sounding ends, a step at 0. */
    reset(7u);
    (void)tiles_arp_press(&a, 1u, 60u, 100u);
    tiles_arp_step_t s = tiles_arp_advance(&a, 0u, true);
    assert(s.off == 1u && s.on == 1u);
    assert(tiles_arp_advance(&a, 0u, false).on == 0u);
    /* Into the middle of a step: it ends, and waits for the next. */
    s = tiles_arp_advance(&a, 1000u, true);
    assert(s.off == 1u && s.on == 0u);
    assert(tiles_arp_advance(&a, 1008u, false).on == 1u);
}

static void test_let_go(void) {
    reset(0u);
    assert(tiles_arp_press(&a, 1u, 60u, 0u)); /* a velocity of 0 still plays */
    assert(tiles_arp_release(&a, 1u) && a.held == 0u && a.sounding == 0u);
    assert(!tiles_arp_release(&a, 1u) && a.held == 0u); /* twice */
    go(48u);
    assert(heard_n == 0u);
    assert(tiles_arp_press(&a, 2u, 60u, 100u)); /* the first again */
    assert(!tiles_arp_press(&a, 0u, 60u, 1u) && !tiles_arp_press(&a, 25u, 60u, 1u) && !tiles_arp_release(&a, 25u));
}

int main(void) {
    test_order();
    test_grid();
    test_jump();
    test_let_go();
    printf("test_arp_core: ok\n");
    return 0;
}
