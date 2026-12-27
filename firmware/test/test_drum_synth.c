/* The drum machine (audio/drum_synth.c) on the computer: every drum of every
 * kit sounds, stays under full scale, rings out and follows velocity; the
 * kicks fall in pitch; a hit restarts its drum; a closed hat ends the open
 * one; tune and decay shape a drum. */

#include "drum_synth.h"
#include "audio_engine.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int s_failures;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);     \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
            s_failures++;                                   \
        }                                                   \
    } while (0)

#define RATE TILES_AUDIO_RATE_HZ
#define BLOCK 16u
#define MAX_S 10u
static float s_l[RATE * MAX_S], s_r[RATE * MAX_S];

/* Renders until a drum of s_kit rings out (or MAX_S) at a tune and decay; its
 * length in frames. */
static uint8_t s_kit;
static uint32_t ring_shaped(uint8_t model, uint8_t velocity, float pitch, float decay) {
    memset(s_l, 0, sizeof(s_l));
    memset(s_r, 0, sizeof(s_r));
    tiles_drum_synth_init();
    tiles_drum_synth_shape(model, pitch, decay);
    tiles_drum_synth_hit(s_kit, model, velocity);
    uint32_t at = 0;
    while (at + BLOCK <= RATE * MAX_S && tiles_drum_synth_voices() > 0u) {
        tiles_drum_synth_render(0xFFu, &s_l[at], &s_r[at], BLOCK);
        at += BLOCK;
    }
    return at;
}

static uint32_t ring(uint8_t model, uint8_t velocity) {
    return ring_shaped(model, velocity, 1.0f, 1.0f);
}

static float peak(uint32_t from, uint32_t to) {
    float p = 0.0f;
    for (uint32_t i = from; i < to; i++) {
        p = fmaxf(p, fmaxf(fabsf(s_l[i]), fabsf(s_r[i])));
    }
    return p;
}

static uint32_t crossings(uint32_t from, uint32_t to) {
    uint32_t n = 0;
    for (uint32_t i = from + 1u; i < to; i++) {
        n += (s_l[i - 1u] < 0.0f && s_l[i] >= 0.0f) ? 1u : 0u;
    }
    return n;
}

static bool all_finite(uint32_t len) {
    bool ok = true;
    for (uint32_t i = 0; i < len; i++) {
        ok &= isfinite(s_l[i]) && isfinite(s_r[i]);
    }
    return ok;
}

static void test_every_drum(void) {
    for (s_kit = 0; s_kit < TILES_DRUM_SYNTH_KITS; s_kit++) {
        printf("  kit %u:", s_kit);
        for (uint8_t m = 0; m < TILES_DRUM_MODELS; m++) {
            uint32_t len = ring(m, 127);
            float loud = peak(0, len);
            CHECK(all_finite(len), "kit %u drum %u: not a number", s_kit, m);
            CHECK(loud > 0.1f, "kit %u drum %u: too quiet (%.3f)", s_kit, m, (double)loud);
            CHECK(loud < 1.05f, "kit %u drum %u: past full scale (%.3f)", s_kit, m, (double)loud);
            CHECK(len < RATE * MAX_S, "kit %u drum %u: never rings out", s_kit, m);
            CHECK(fabsf(s_l[len - 1u]) < 0.002f, "kit %u drum %u: cut off at %.4f", s_kit, m, (double)s_l[len - 1u]);
            ring(m, 40);
            float soft = peak(0, RATE * MAX_S);
            CHECK(soft < 0.6f * loud, "kit %u drum %u: velocity 40 not softer (%.3f vs %.3f)", s_kit, m, (double)soft,
                  (double)loud);
            printf(" %.2f/%.1fs", (double)loud, (double)len / RATE);
        }
        printf("\n");
    }
}

static void test_kicks_fall(void) {
    for (s_kit = 0; s_kit < TILES_DRUM_SYNTH_KITS; s_kit++) {
        ring(0u, 127);
        uint32_t early = crossings(0, RATE / 25u), late = crossings(RATE / 10u, RATE / 10u + RATE / 25u); /* 40 ms each */
        CHECK(early >= late && late >= 1u, "kit %u: the kick doesn't fall (%u then %u cycles)", s_kit, early, late);
    }
}

static float run(uint32_t frames) {
    float p = 0.0f;
    for (uint32_t i = 0; i < frames; i += BLOCK) {
        float l[BLOCK] = {0}, r[BLOCK] = {0};
        tiles_drum_synth_render(0xFFu, l, r, BLOCK);
        for (uint32_t k = 0; k < BLOCK; k++) {
            p = fmaxf(p, fabsf(l[k]));
        }
    }
    return p;
}

static void test_retrigger(void) {
    tiles_drum_synth_init();
    tiles_drum_synth_hit(TILES_DRUM_KIT_MACHINE, 1u, 127);
    run(RATE / 2u);
    tiles_drum_synth_hit(TILES_DRUM_KIT_MACHINE, 1u, 127);
    CHECK(tiles_drum_synth_voices() == 1u, "a second hit isn't one voice");
    float p = run(BLOCK);
    CHECK(p > 0.05f, "a second hit doesn't restart it (%.3f)", (double)p);
    tiles_drum_synth_hit(TILES_DRUM_SYNTH_KITS, 0u, 127);
    tiles_drum_synth_hit(TILES_DRUM_KIT_MACHINE, TILES_DRUM_MODELS, 127);
    tiles_drum_synth_hit(TILES_DRUM_KIT_MACHINE, 0u, 0);
    CHECK(tiles_drum_synth_voices() == 1u, "a bad kit, drum or velocity 0 sounded");
}

/* The low drums struck again while they ring, at any point: no step. */
static void test_no_click(void) {
    for (s_kit = 0; s_kit < TILES_DRUM_SYNTH_KITS; s_kit++) {
        for (uint32_t wait = 0; wait < 12u; wait++) {
            tiles_drum_synth_init();
            tiles_drum_synth_hit(s_kit, 0u, 127);
            float l[BLOCK] = {0}, r[BLOCK] = {0}, last = 0.0f;
            for (uint32_t i = 0; i < 300u + 7u * wait; i++) {
                memset(l, 0, sizeof(l));
                tiles_drum_synth_render(0xFFu, l, r, BLOCK);
                last = l[BLOCK - 1u];
            }
            tiles_drum_synth_hit(s_kit, 0u, 1); /* so soft that its own attack is nothing */
            memset(l, 0, sizeof(l));
            tiles_drum_synth_render(0xFFu, l, r, BLOCK);
            CHECK(fabsf(l[0] - last) < 0.02f, "kit %u: a step of %.3f", s_kit, (double)fabsf(l[0] - last));
        }
    }
}

static void test_choke(void) {
    for (uint8_t kit = TILES_DRUM_KIT_DEEP; kit < TILES_DRUM_SYNTH_KITS; kit++) {
        tiles_drum_synth_init();
        tiles_drum_synth_hit(kit, 4u, 127);
        run(RATE / 50u);
        CHECK(tiles_drum_synth_voices() == 1u, "kit %u: no open hat", kit);
        tiles_drum_synth_hit(kit, 2u, 1);
        run(RATE / 50u);
        float p = run(RATE / 50u);
        CHECK(p < 0.02f, "kit %u: the open hat rings on past the closed one (%.3f)", kit, (double)p);
        /* In any order: a closed hat alone, then an open one, rings as ever. */
        tiles_drum_synth_hit(kit, 4u, 127);
        CHECK(run(RATE / 50u) > 0.1f, "kit %u: the open hat stays choked", kit);
    }
}

/* A kit picked while another's kick rings: that one rings out. */
static void test_kits_overlap(void) {
    tiles_drum_synth_init();
    tiles_drum_synth_hit(TILES_DRUM_KIT_DEEP, 0u, 127);
    run(RATE / 10u);
    tiles_drum_synth_hit(TILES_DRUM_KIT_HARD, 2u, 127);
    CHECK(tiles_drum_synth_voices() == 2u && run(RATE / 20u) > 0.3f, "another kit's hit cut the kick");
}

/* Tune: an octave up doubles the tom's cycles; decay: a quarter rings
 * shorter, four times longer; every drum stays in range at the extremes. */
static void test_shape(void) {
    s_kit = TILES_DRUM_KIT_MACHINE;
    ring_shaped(4u, 127, 1.0f, 1.0f);
    uint32_t base = crossings(RATE / 10u, RATE / 5u);
    ring_shaped(4u, 127, 2.0f, 1.0f);
    uint32_t up = crossings(RATE / 10u, RATE / 5u);
    CHECK(up > base * 18u / 10u && up < base * 22u / 10u, "an octave up: %u cycles against %u", up, base);
    for (s_kit = 0; s_kit < TILES_DRUM_SYNTH_KITS; s_kit++) {
        for (uint8_t m = 0; m < TILES_DRUM_MODELS; m++) {
            uint32_t normal = ring(m, 127), shorter = ring_shaped(m, 127, 1.0f, 0.25f), longer = ring_shaped(m, 127, 1.0f, 4.0f);
            CHECK(shorter < normal && longer > normal, "kit %u drum %u: decay rings %u / %u / %u", s_kit, m, shorter, normal,
                  longer);
            static const float k_pitch[2] = {0.5f, 2.0f};
            for (uint32_t k = 0; k < 2u; k++) {
                uint32_t len = ring_shaped(m, 127, k_pitch[k], 4.0f);
                float p = peak(0, len);
                CHECK(all_finite(len) && p > 0.05f && p < 1.6f, "kit %u drum %u at pitch %.1f: peak %.3f", s_kit, m,
                      (double)k_pitch[k], (double)p);
            }
        }
    }
    tiles_drum_synth_init();
    tiles_drum_synth_shape(0u, 9.0f, 0.0f); /* clamped to 2 and 0.25, still sounds */
    tiles_drum_synth_hit(TILES_DRUM_KIT_MACHINE, 0u, 127);
    CHECK(tiles_drum_synth_voices() == 1u, "a clamped shape didn't sound");
}

int main(void) {
    test_every_drum();
    test_kicks_fall();
    test_retrigger();
    test_no_click();
    test_choke();
    test_kits_overlap();
    test_shape();
    if (s_failures) {
        printf("drum synth: %d failures\n", s_failures);
        return 1;
    }
    printf("drum synth: all tests pass\n");
    return 0;
}
