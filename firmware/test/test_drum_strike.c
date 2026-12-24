/*
 * services/drum_strike.c -- a drum pad's hits: hits recorded from a real pad
 * (unit 2), read at different moments, one hit each and alike; again without
 * lifting; a slow lean, a bounce and an ignored finger nothing. test/run.sh.
 */

#include <assert.h>
#include <math.h>
#include <stdio.h>

#include "drum_strike.h"

#define FULL 1000.0f

static uint32_t s_now = 5000u;
static uint32_t s_hits;
static float s_peak;

static void at(uint8_t d, bool touched, float depth) {
    float peak;
    if (tiles_drum_strike_feed(d, touched, depth, s_now, s_now, FULL, &peak)) {
        s_hits++;
        s_peak = peak;
    }
}
static void hold(uint8_t d, bool touched, float depth, uint32_t ms) {
    for (uint32_t i = 0; i < ms; i++, s_now++) {
        at(d, touched, depth);
    }
}

typedef struct {
    float ms, depth;
} point_t;
/* A recorded stroke, read every `every` ms from `phase` on. */
static void stroke(uint8_t d, const point_t *p, uint32_t n, uint32_t every, uint32_t phase) {
    uint32_t end = (uint32_t)p[n - 1u].ms;
    for (uint32_t t = 0; t <= end; t++, s_now++) {
        if (t < phase || (t - phase) % every != 0u) {
            continue;
        }
        uint32_t k = 1u;
        while (k + 1u < n && p[k].ms < (float)t) {
            k++;
        }
        float x = ((float)t - p[k - 1u].ms) / (p[k].ms - p[k - 1u].ms);
        at(d, true, p[k - 1u].depth + x * (p[k].depth - p[k - 1u].depth));
    }
}

int main(void) {
    /* firmware/test/captures/unit2-pad1-strikes: the sixth stroke and the seventh. */
    static const point_t medium[] = {{0, 16}, {6, 16}, {9, 96}, {12, 112}, {15, 240}, {18, 352}, {21, 496}, {24, 720}, {29, 912}, {45, 896}};
    static const point_t hard[] = {{0, 0}, {6, 32}, {9, 320}, {13, 960}, {17, 912}, {40, 960}};

    /* 1. One hit each, and alike however the readings fall. */
    float lo[2] = {1e9f, 1e9f}, hi[2] = {0.0f, 0.0f};
    for (uint32_t every = 1u; every <= 3u; every++) {
        for (uint32_t phase = 0; phase < every; phase++) {
            for (uint32_t h = 0; h < 2u; h++) {
                uint32_t before = s_hits;
                h ? stroke(0u, hard, 6u, every, phase) : stroke(0u, medium, 10u, every, phase);
                assert(s_hits == before + 1u);
                lo[h] = fminf(lo[h], s_peak), hi[h] = fmaxf(hi[h], s_peak);
                hold(0u, false, 0.0f, 80u);
                assert(s_hits == before + 1u && !tiles_drum_strike_is_down(0u));
            }
        }
    }
    printf("  medium stroke read as %.0f-%.0f, hard as %.0f-%.0f\n", (double)lo[0], (double)hi[0], (double)lo[1], (double)hi[1]);
    assert(lo[1] > 900.0f && hi[0] < 760.0f && lo[0] > 380.0f);

    /* 2. A full hit goes at once, a softer one after the window. */
    uint32_t n = s_hits;
    at(1u, true, 1200.0f), s_now++;
    assert(s_hits == n + 1u);
    at(2u, true, 300.0f), s_now++;
    assert(s_hits == n + 1u);
    hold(2u, true, 420.0f, 10u);
    assert(s_hits == n + 2u && s_peak == 420.0f);

    /* 3. Again without lifting: up half way, then down. Easing back a little isn't. */
    hold(2u, true, 900.0f, 60u);
    hold(2u, true, 600.0f, 60u), hold(2u, true, 900.0f, 60u);
    assert(s_hits == n + 2u);
    hold(2u, true, 300.0f, 20u), hold(2u, true, 700.0f, 40u);
    assert(s_hits == n + 3u && s_peak == 700.0f);
    hold(2u, false, 0.0f, 60u);

    /* 4. A finger bouncing off for a moment, the key still down, isn't another. */
    hold(3u, true, 900.0f, 12u), hold(3u, false, 880.0f, 6u), hold(3u, true, 900.0f, 40u);
    assert(s_hits == n + 4u);
    hold(3u, false, 0.0f, 60u);

    /* 5. A resting finger leaning in slowly from part way down doesn't hit. */
    hold(4u, true, 900.0f, 40u), hold(4u, true, 200.0f, 40u);
    n = s_hits;
    for (float d = 200.0f; d < 800.0f; d += 1.0f) {
        hold(4u, true, d, 1u);
    }
    assert(s_hits == n);
    hold(4u, false, 0.0f, 60u);

    /* 6. A tap whose finger left before the window ended still sounds; a key moving untouched doesn't. */
    hold(5u, true, 20.0f, 5u), hold(5u, true, 260.0f, 2u), hold(5u, false, 240.0f, 8u);
    assert(s_hits == n + 1u);
    hold(5u, false, 0.0f, 100u), hold(5u, false, 400.0f, 40u), hold(5u, false, 0.0f, 40u);
    assert(s_hits == n + 1u);

    /* 7. Ignored: nothing until that finger lifts, then as ever. */
    tiles_drum_strike_ignore(6u);
    assert(tiles_drum_strike_is_down(6u));
    hold(6u, true, 900.0f, 50u), hold(6u, true, 0.0f, 50u), hold(6u, true, 900.0f, 50u);
    assert(s_hits == n + 1u);
    hold(6u, false, 0.0f, 40u), hold(6u, true, 900.0f, 20u);
    assert(s_hits == n + 2u);

    /* 8. The log. */
    tiles_drum_strike_log_t l;
    tiles_drum_strike_sent(6u, 77u);
    assert(tiles_drum_strike_log(0u, &l) && l.drum == 6u && l.count >= 6u && l.depth[0] == 900u && l.deepest == 900u);
    assert(!tiles_drum_strike_log(TILES_DRUM_STRIKE_LOG, &l));

    printf("drum strike: all checks passed\n");
    return 0;
}
