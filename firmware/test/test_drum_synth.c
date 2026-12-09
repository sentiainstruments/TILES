/* The drum machine (audio/drum_synth.c) on the computer: every model
 * sounds, stays under full scale, rings out and follows velocity; the kick
 * falls in pitch; a hit restarts its model; tune and decay shape it. */

#include "drum_synth.h"
#include "audio_engine.h"

#include <math.h>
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

/* Renders until the model rings out (or MAX_S) at a tune and decay; its
 * length in frames. */
static uint32_t ring_shaped(uint8_t model, uint8_t velocity, float pitch, float decay) {
    memset(s_l, 0, sizeof(s_l));
    memset(s_r, 0, sizeof(s_r));
    tiles_drum_synth_init();
    tiles_drum_synth_shape(model, pitch, decay);
    tiles_drum_synth_hit(model, velocity);
    uint32_t at = 0;
    while (at + BLOCK <= RATE * MAX_S && tiles_drum_synth_voices() > 0u) {
        tiles_drum_synth_render(&s_l[at], &s_r[at], BLOCK);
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

static void test_every_model(void) {
    static const char *const NAMES[TILES_DRUM_MODELS] = {"kick", "snare", "hat", "clap", "tom", "rim", "cymbal", "zap"};
    for (uint8_t m = 0; m < TILES_DRUM_MODELS; m++) {
        uint32_t len = ring(m, 127);
        float loud = peak(0, len);
        bool finite = true;
        for (uint32_t i = 0; i < len; i++) {
            finite &= isfinite(s_l[i]) && isfinite(s_r[i]);
        }
        CHECK(finite, "%s: not a number", NAMES[m]);
        CHECK(loud > 0.1f, "%s: too quiet (%.3f)", NAMES[m], (double)loud);
        CHECK(loud < 1.0f, "%s: past full scale (%.3f)", NAMES[m], (double)loud);
        CHECK(len < RATE * MAX_S, "%s: never rings out", NAMES[m]);
        ring(m, 40);
        float soft = peak(0, RATE * MAX_S);
        CHECK(soft < 0.6f * loud, "%s: velocity 40 not softer (%.3f vs %.3f)", NAMES[m], (double)soft, (double)loud);
        printf("  %-6s peak %.2f, rings %.2f s\n", NAMES[m], (double)loud, (double)len / RATE);
    }
}

static void test_kick_falls(void) {
    ring(TILES_DRUM_KICK, 127);
    uint32_t early = crossings(0, RATE / 25u), late = crossings(RATE / 5u, RATE / 5u + RATE / 25u); /* 40 ms each */
    CHECK(early > late, "the kick doesn't fall (%u then %u cycles)", early, late);
}

static void test_retrigger(void) {
    tiles_drum_synth_init();
    tiles_drum_synth_hit(TILES_DRUM_SNARE, 127);
    float l[BLOCK] = {0}, r[BLOCK] = {0};
    for (uint32_t i = 0; i < RATE / BLOCK / 2u; i++) {
        memset(l, 0, sizeof(l));
        tiles_drum_synth_render(l, r, BLOCK);
    }
    tiles_drum_synth_hit(TILES_DRUM_SNARE, 127);
    CHECK(tiles_drum_synth_voices() == 1u, "a second hit isn't one voice");
    memset(l, 0, sizeof(l));
    tiles_drum_synth_render(l, r, BLOCK);
    float p = 0.0f;
    for (uint32_t i = 0; i < BLOCK; i++) {
        p = fmaxf(p, fabsf(l[i]));
    }
    CHECK(p > 0.05f, "a second hit doesn't restart it (%.3f)", (double)p);
    tiles_drum_synth_hit(TILES_DRUM_MODELS, 127);
    tiles_drum_synth_hit(TILES_DRUM_KICK, 0);
    CHECK(tiles_drum_synth_voices() == 1u, "a bad model or velocity 0 sounded");
}

/* Tune: an octave up doubles the tom's cycles; decay: a quarter rings
 * shorter, four times longer; every model stays in range at the extremes. */
static void test_shape(void) {
    ring_shaped(TILES_DRUM_TOM, 127, 1.0f, 1.0f);
    uint32_t base = crossings(RATE / 10u, RATE / 5u);
    ring_shaped(TILES_DRUM_TOM, 127, 2.0f, 1.0f);
    uint32_t up = crossings(RATE / 10u, RATE / 5u);
    CHECK(up > base * 18u / 10u && up < base * 22u / 10u, "an octave up: %u cycles against %u", up, base);
    for (uint8_t m = 0; m < TILES_DRUM_MODELS; m++) {
        uint32_t normal = ring(m, 127);
        uint32_t shorter = ring_shaped(m, 127, 1.0f, 0.25f);
        uint32_t longer = ring_shaped(m, 127, 1.0f, 4.0f);
        CHECK(shorter < normal && longer > normal, "model %u: decay rings %u / %u / %u", m, shorter, normal, longer);
        static const float k_pitch[2] = {0.5f, 2.0f};
        for (uint32_t k = 0; k < 2u; k++) {
            uint32_t len = ring_shaped(m, 127, k_pitch[k], 4.0f);
            float p = peak(0, len);
            bool finite = true;
            for (uint32_t i = 0; i < len; i++) {
                finite &= isfinite(s_l[i]) && isfinite(s_r[i]);
            }
            CHECK(finite && p > 0.05f && p < 1.0f, "model %u at pitch %.1f: peak %.3f", m, (double)k_pitch[k], (double)p);
        }
    }
    tiles_drum_synth_init();
    tiles_drum_synth_shape(TILES_DRUM_KICK, 9.0f, 0.0f); /* clamped to 2 and 0.25, still sounds */
    tiles_drum_synth_hit(TILES_DRUM_KICK, 127);
    CHECK(tiles_drum_synth_voices() == 1u, "a clamped shape didn't sound");
}

int main(void) {
    test_every_model();
    test_kick_falls();
    test_retrigger();
    test_shape();
    if (s_failures) {
        printf("drum synth: %d failures\n", s_failures);
        return 1;
    }
    printf("drum synth: all tests pass\n");
    return 0;
}
