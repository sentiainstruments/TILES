/* The recorded piano on its own: the set is whole, every key is in tune and
 * even with its neighbours, a harder strike is louder and brighter, the loops
 * repeat to the bit without a step, the dampers and leaning work. */
#include "piano_voice.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const uint8_t tiles_piano_set[];

static unsigned s_failed;
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            s_failed++;                                                                                                \
            printf("FAIL: " __VA_ARGS__);                                                                              \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

#define RATE 48000u
#define SECONDS 8u
static float s_l[RATE * SECONDS], s_r[RATE * SECONDS];

static const synth_patch_t k_patch = {
    .engine = SYNTH_ENGINE_PIANO, .wave = 0.63f, .pressure_oct = 0.6f, .slide_oct = 1.4f,
    .amp = {0.3f, 100.0f, 1.0f, 300.0f, 0.0f}, .level = 1.0f, .velocity_level = 0.8f, .pressure_level = 0.35f,
    .pressure_hold = 0.85f,
};

static uint32_t play(tiles_piano_voice_t *v, synth_input_t in, float secs, float up_at, float lean_at) {
    uint32_t n = (uint32_t)(secs * (float)RATE) / 32u * 32u;
    memset(s_l, 0, n * sizeof(float));
    memset(s_r, 0, n * sizeof(float));
    tiles_piano_voice_start(v, &k_patch, &in, false);
    for (uint32_t i = 0; i < n; i += 32u) {
        float t = (float)i / (float)RATE;
        if (up_at >= 0.0f && t >= up_at) {
            tiles_piano_voice_release(v, SYNTH_LIFT_NONE);
            up_at = -1.0f;
        }
        in.pressure = lean_at >= 0.0f && t >= lean_at ? 1.0f : 0.0f;
        if (tiles_piano_voice_active(v)) {
            tiles_piano_voice_render(v, &k_patch, &in, s_l + i, s_r + i, 32u);
        }
    }
    return n;
}

static float level(float from, float to) {
    double e = 0.0;
    uint32_t a = (uint32_t)(from * (float)RATE), b = (uint32_t)(to * (float)RATE);
    for (uint32_t i = a; i < b; i++) {
        e += (double)s_l[i] * (double)s_l[i] + (double)s_r[i] * (double)s_r[i];
    }
    return 10.0f * log10f((float)(e / (double)(b - a)) + 1e-14f);
}

/* The level over ~2.5 kHz, three gentle high-passes deep: the note's own
 * pitch stays out of it. */
static float highs(float from, float to) {
    double e = 0.0;
    float low[2][3] = {{0.0f}};
    uint32_t a = (uint32_t)(from * (float)RATE), b = (uint32_t)(to * (float)RATE);
    for (uint32_t i = a; i < b; i++) {
        for (uint32_t c = 0; c < 2u; c++) {
            float x = c ? s_r[i] : s_l[i];
            for (uint32_t k = 0; k < 3u; k++) {
                low[c][k] += 0.28f * (x - low[c][k]);
                x -= low[c][k];
            }
            e += (double)x * (double)x;
        }
    }
    return 10.0f * log10f((float)(e / (double)(b - a)) + 1e-14f);
}

/* How strong hz is in the louder side, from 0.15 s for 0.6 s. */
static double at_hz(double hz) {
    double best = 0.0;
    for (uint32_t c = 0; c < 2u; c++) {
        const float *x = c ? s_r : s_l;
        double re = 0.0, im = 0.0;
        const uint32_t n = 28800u;
        for (uint32_t i = 0; i < n; i++) {
            double w = 0.5 - 0.5 * cos(6.283185307 * i / n), a = 6.283185307 * hz * i / RATE;
            re += w * (double)x[7200u + i] * cos(a);
            im += w * (double)x[7200u + i] * sin(a);
        }
        best = fmax(best, re * re + im * im);
    }
    return best;
}

static void test_set(void) {
    uint32_t count, bytes;
    memcpy(&count, tiles_piano_set + 4, 4);
    memcpy(&bytes, tiles_piano_set + 8, 4);
    const tiles_piano_note_t *z = (const tiles_piano_note_t *)(const void *)(tiles_piano_set + 16);
    CHECK(memcmp(tiles_piano_set, "PNO1", 4) == 0 && count == 34u, "the set's head: %u recordings", (unsigned)count);
    for (uint32_t i = 0; i < count; i++) {
        CHECK(z[i].at + z[i].blocks * 26u <= bytes, "recording %u ends past the set", (unsigned)i);
        CHECK(z[i].loop < z[i].blocks && z[i].loop > 100u, "recording %u loops from %u of %u", (unsigned)i, z[i].loop, z[i].blocks);
        CHECK(z[i].loud == 1u - (i & 1u) && (i < 2u || z[i].key > z[i - 2u].key), "recording %u is out of order", (unsigned)i);
        CHECK(z[i].step > 0.2f && z[i].step <= 0.5f && fabsf(z[i].root - (float)z[i].key) < 0.4f, "recording %u's rate", (unsigned)i);
        CHECK(z[i].tau_quick > 0.0f && z[i].tau_slow > 0.0f && z[i].tau_dark > 0.0f && z[i].dark_hz >= 400.0f, "recording %u's fade", (unsigned)i);
    }
}

static void test_keys(void) {
    float before = 0.0f, worst = 0.0f, sharpest = 0.0f;
    for (uint32_t key = 24; key <= 103; key++) {
        tiles_piano_voice_t v;
        play(&v, (synth_input_t){.note = (float)key, .velocity = 0.85f}, 0.8f, -1.0f, -1.0f);
        float now = level(0.0f, 0.4f);
        if (key > 24u) {
            worst = fmaxf(worst, fabsf(now - before));
        }
        before = now;
        if (key >= 45u && key <= 96u) { /* the ones whose lowest partial is strong */
            double hz = 440.0 * pow(2.0, ((double)key - 69.0) / 12.0), top = 0.0, cents = 0.0;
            for (double c = -40.0; c <= 40.0; c += 2.0) {
                double p = at_hz(hz * pow(2.0, c / 1200.0));
                if (p > top) {
                    top = p;
                    cents = c;
                }
            }
            sharpest = fmaxf(sharpest, fabsf((float)cents));
            CHECK(fabs(cents) <= (key < 84u ? 8.0 : 14.0), "key %u is %.0f cents off", (unsigned)key, cents);
        }
    }
    CHECK(worst < 2.5f, "neighbouring keys differ by %.1f dB", (double)worst);
    printf("  keys: at most %.1f dB apart, %.0f cents off\n", (double)worst, (double)sharpest);
}

static void test_touch(void) {
    for (uint32_t key = 36; key <= 84; key += 12u) {
        float before = -200.0f, bright = 0.0f, dull = 0.0f;
        for (uint32_t vel = 20; vel <= 127; vel += 4u) {
            tiles_piano_voice_t v;
            play(&v, (synth_input_t){.note = (float)key, .velocity = (float)vel / 127.0f}, 0.4f, -1.0f, -1.0f);
            float now = level(0.0f, 0.4f), high = highs(0.0f, 0.3f) - now;
            CHECK(now > before - 0.2f, "key %u: velocity %u is quieter than a softer one", (unsigned)key, (unsigned)vel);
            CHECK(before < -100.0f || now - before < 3.5f, "key %u: %.1f dB louder at velocity %u", (unsigned)key, (double)(now - before), (unsigned)vel);
            before = now;
            dull = vel == 20u ? high : dull;
            bright = high;
        }
        CHECK(bright > dull + 2.0f, "key %u: a hard strike's highs %.1f dB, a soft one's %.1f", (unsigned)key, (double)bright, (double)dull);
    }
}

/* The loop repeats exactly, and no turn of it steps. */
static void test_loops(void) {
    uint32_t count;
    memcpy(&count, tiles_piano_set + 4, 4);
    const tiles_piano_note_t *z = (const tiles_piano_note_t *)(const void *)(tiles_piano_set + 16);
    for (uint32_t i = 0; i < count; i++) {
        tiles_piano_voice_t v;
        synth_input_t in = {.note = (float)z[i].key, .velocity = z[i].loud ? 1.0f : 0.5f};
        tiles_piano_voice_start(&v, &k_patch, &in, false);
        CHECK(v.note == &z[i], "key %u velocity %.1f plays another recording", (unsigned)z[i].key, (double)in.velocity);
        uint32_t len = z[i].blocks - z[i].loop, seen = 0u;
        float (*first)[2] = calloc(len * TILES_PIANO_BLOCK, sizeof(*first));
        bool same = true;
        uint32_t last = v.block;
        for (uint32_t s = 0; s < RATE * SECONDS && seen < 3u * len; s += SYNTH_CTRL) {
            float l[SYNTH_CTRL], r[SYNTH_CTRL];
            memset(l, 0, sizeof(l));
            memset(r, 0, sizeof(r));
            v.amp.stage = SYNTH_ENV_DECAY; /* a loop that has faded still turns here */
            v.quick = 1.0f;
            tiles_piano_voice_render(&v, &k_patch, &in, l, r, SYNTH_CTRL);
            if (v.block != last && v.looping) {
                uint32_t b = v.block - 1u - z[i].loop;
                for (uint32_t k = 0; k < TILES_PIANO_BLOCK; k++) {
                    for (uint32_t c = 0; c < 2u; c++) {
                        float x = v.x[c][TILES_PIANO_PAST + k];
                        if (seen < len) {
                            first[b * TILES_PIANO_BLOCK + k][c] = x;
                        } else {
                            same = same && first[b * TILES_PIANO_BLOCK + k][c] == x;
                        }
                    }
                }
                seen++;
            }
            last = v.block;
        }
        CHECK(same && seen >= 2u * len, "key %u's loop changes as it repeats", (unsigned)z[i].key);
        /* The step from the end to the start against the loop's own steps. */
        float most = 0.0f, seam = 0.0f;
        for (uint32_t c = 0; c < 2u; c++) {
            for (uint32_t k = 1; k < len * TILES_PIANO_BLOCK; k++) {
                most = fmaxf(most, fabsf(first[k][c] - first[k - 1u][c]));
            }
            seam = fmaxf(seam, fabsf(first[0][c] - first[len * TILES_PIANO_BLOCK - 1u][c]));
        }
        CHECK(seam <= most * 1.05f, "key %u's loop steps by %.0f where it moves by %.0f", (unsigned)z[i].key, (double)seam, (double)most);
        free(first);
    }
}

static void test_let_go(void) {
    tiles_piano_voice_t v;
    play(&v, (synth_input_t){.note = 60.0f, .velocity = 0.8f}, 2.0f, 0.5f, -1.0f);
    CHECK(level(1.0f, 1.2f) < level(0.3f, 0.5f) - 45.0f && !tiles_piano_voice_active(&v), "middle C rings on let go");
    play(&v, (synth_input_t){.note = 96.0f, .velocity = 0.8f}, 1.0f, 0.1f, -1.0f);
    CHECK(level(0.4f, 0.5f) > level(0.0f, 0.1f) - 45.0f, "the top C stops as if it had a damper");
    play(&v, (synth_input_t){.note = 60.0f, .velocity = 0.8f}, 8.0f, -1.0f, -1.0f);
    float alone = level(6.0f, 7.0f), strike = level(0.0f, 0.5f);
    CHECK(alone < strike - 15.0f && alone > strike - 70.0f, "held 6 s, middle C is at %.0f dB of %.0f", (double)alone, (double)strike);
    play(&v, (synth_input_t){.note = 60.0f, .velocity = 0.8f}, 8.0f, -1.0f, 1.0f);
    CHECK(level(6.0f, 7.0f) > alone + 5.0f, "leaned on, middle C fades just the same");
}

/* Bends to the ends, and unheard: whole numbers, in step. */
static void test_edges(void) {
    static const float k_notes[] = {-48.0f, 0.0f, 24.0f, 60.0f, 127.0f, 175.0f};
    for (uint32_t i = 0; i < sizeof(k_notes) / sizeof(k_notes[0]); i++) {
        tiles_piano_voice_t v;
        uint32_t n = play(&v, (synth_input_t){.note = k_notes[i], .velocity = 1.0f, .slide = 1.0f, .macro = 1.0f}, 3.0f, 2.0f, 0.5f);
        float top = 0.0f;
        for (uint32_t k = 0; k < n; k++) {
            top = fmaxf(top, isfinite(s_l[k]) && isfinite(s_r[k]) ? fmaxf(fabsf(s_l[k]), fabsf(s_r[k])) : 1e9f);
        }
        CHECK(top < 2.0f, "note %.0f peaks at %.1f", (double)k_notes[i], (double)top);
    }
    tiles_piano_voice_t a, b;
    synth_input_t in = {.note = 50.0f, .velocity = 0.9f};
    tiles_piano_voice_start(&a, &k_patch, &in, false);
    tiles_piano_voice_start(&b, &k_patch, &in, false);
    float l[32], r[32];
    for (uint32_t i = 0; i < 4u * RATE / 32u; i++) {
        tiles_piano_voice_render(&a, &k_patch, &in, l, r, 32u);
        tiles_piano_voice_render(&b, &k_patch, &in, NULL, NULL, 32u);
    }
    CHECK(a.block == b.block && a.pos == b.pos && memcmp(a.x, b.x, sizeof(a.x)) == 0 && a.quick == b.quick && a.open == b.open,
          "an unheard note falls out of step");
}

int main(void) {
    test_set();
    test_keys();
    test_touch();
    test_loops();
    test_let_go();
    test_edges();
    if (s_failed == 0u) {
        printf("piano: all passed\n");
    }
    return s_failed != 0u;
}
