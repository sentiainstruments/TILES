/* The signature features on the computer: the bubble engine, the in-key
 * resonators, the routes, a note moving between two engines by pressure,
 * the tilt moving a layer. */

#include "audio_engine.h"
#include "bubble_voice.h"
#include "fx.h"
#include "fx_memory.h"
#include "presets.h"
#include "synth_voice.h"
#include "wavetable.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int s_failures;
#define CHECK(cond, ...)                                \
    do {                                                \
        if (!(cond)) {                                  \
            printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                        \
            printf("\n");                               \
            s_failures++;                               \
        }                                               \
    } while (0)

#define FS 48000.0
static float s_l[96000], s_r[96000];

static double goertzel(const float *x, uint32_t n, double f) {
    double k = 2.0 * cos(2.0 * M_PI * f / FS), s1 = 0, s2 = 0;
    for (uint32_t i = 0; i < n; i++) {
        double s0 = x[i] + k * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return sqrt(s1 * s1 + s2 * s2 - k * s1 * s2) / n;
}

static double energy(const float *x, uint32_t n) {
    double e = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        e += (double)x[i] * x[i];
    }
    return e / n;
}

static synth_patch_t bubble_patch(const tiles_bubble_params_t *b) {
    synth_patch_t p;
    memset(&p, 0, sizeof(p));
    p.name = "b";
    p.engine = SYNTH_ENGINE_BUBBLE;
    p.bubble = b;
    p.amp = (synth_adsr_t){1.0f, 100.0f, 1.0f, 200.0f, 0.0f};
    p.level = 1.0f;
    return p;
}

/* Renders n frames of one bubble voice held at `pressure`, released at `off`, with no tempo or key. */
static void bubbles(const synth_patch_t *p, float note, float pressure, uint32_t n, uint32_t off) {
    static tiles_bubble_voice_t v;
    synth_input_t in = {note, 0.8f, pressure, 0.0f, 0.0f, 0.0f, 0.0f};
    tiles_bubble_voice_start(&v, p, &in, 7u, false);
    memset(s_l, 0, n * sizeof(float));
    memset(s_r, 0, n * sizeof(float));
    for (uint32_t i = 0; i < n; i += 16u) {
        if (i == off) {
            tiles_bubble_voice_release(&v, SYNTH_LIFT_NONE);
        }
        tiles_bubble_voice_render(&v, p, NULL, (uint8_t)note, &in, &s_l[i], &s_r[i], 16u);
    }
}

static void test_bubbles(void) {
    /* A pop: on its note, rising (more energy above the note than below),
     * finite, silent after its release. */
    synth_patch_t p = bubble_patch(&g_bubble_factory[TILES_BUBBLE_POP]);
    bubbles(&p, 69.0f, 0.0f, 48000u, 24000u);
    bool finite = true;
    float peak = 0.0f;
    for (uint32_t i = 0; i < 48000u; i++) {
        finite = finite && isfinite(s_l[i]) && isfinite(s_r[i]);
        peak = fabsf(s_l[i]) > peak ? fabsf(s_l[i]) : peak;
    }
    double at = goertzel(s_l, 4800u, 440.0 * pow(2.0, 0.1)), below = goertzel(s_l, 4800u, 440.0 * pow(2.0, -0.5));
    CHECK(finite && peak > 0.05f && peak < 1.5f, "pop: peak %.3f", (double)peak);
    CHECK(at > 5.0 * below, "pop: on its note %.5f, a fifth under %.5f", at, below);
    CHECK(energy(&s_l[44000], 4000u) < 1e-9, "pop: rings after its release");

    /* Fizz: leaning brings more bubbles. */
    p = bubble_patch(&g_bubble_factory[TILES_BUBBLE_FIZZ]);
    bubbles(&p, 72.0f, 0.0f, 48000u, 96000u);
    double light = energy(&s_l[12000], 36000u);
    bubbles(&p, 72.0f, 1.0f, 48000u, 96000u);
    double leaned = energy(&s_l[12000], 36000u);
    CHECK(leaned > 3.0 * light, "fizz: leaning %.6f, light %.6f", leaned, light);
    printf("  bubbles: on the note and rising, gone when let go; pressure brings more\n");
}

#define C_MINOR 0x5ADu
#define STEP_120 (8.0f / 48000.0f) /* sixteenths a sample at 120 BPM */

/* The bubbles of note `key` of the held ones over 8 s at `pressure`: how
 * many come after the strike, and the worst of them: cents off a note the
 * chord (the key, with one note held) allows, ms after a step. */
typedef struct {
    uint32_t count, astray;
    float cents, late_ms;
} stream_t;

static stream_t stream_of(const tiles_bubble_params_t *b, const uint8_t *held, uint32_t n, uint8_t key, float pressure,
                          float tilt, uint32_t beats_off) {
    static tiles_bubble_voice_t v;
    synth_patch_t p = bubble_patch(b);
    tiles_bubble_world_t w = {.scale = C_MINOR, .step = STEP_120};
    for (uint32_t i = 0; i < n; i++) {
        w.low[held[i] >> 3] |= (uint8_t)(1u << (held[i] & 7u));
        w.held |= (uint16_t)(1u << (held[i] % 12u));
    }
    synth_input_t in = {(float)key, 0.7f, pressure, tilt, 0.0f, 0.0f, 0.0f};
    tiles_bubble_voice_start(&v, &p, &in, 77u + key, false);
    stream_t s = {0};
    const uint16_t mask = n > 1u ? w.held : w.scale;
    for (uint32_t block = 0; block < 48000u * 8u / 16u; block++) {
        float l[16] = {0}, r[16] = {0}, before[TILES_BUBBLES_MAX];
        for (uint32_t k = 0; k < TILES_BUBBLES_MAX; k++) {
            before[k] = v.b[k].amp;
        }
        w.at = 4.0f * (float)beats_off + (float)block * 16.0f * w.step;
        tiles_bubble_voice_render(&v, &p, &w, key, &in, l, r, 16u);
        for (uint32_t k = 0; k < TILES_BUBBLES_MAX; k++) {
            if (v.b[k].amp <= before[k] + 0.005f) {
                continue;
            }
            float semis = 69.0f + 12.0f * log2f(v.b[k].inc * 48000.0f / 440.0f), note = roundf(semis);
            float late = (w.at - floorf(w.at / b->grid) * b->grid) / w.step / 48.0f;
            s.count++;
            s.astray += ((mask >> ((uint32_t)note % 12u)) & 1u) == 0u ? 1u : 0u;
            s.cents = fmaxf(s.cents, 100.0f * fabsf(semis - note));
            s.late_ms = fmaxf(s.late_ms, late);
        }
    }
    return s;
}

static void test_grid(void) {
    static const uint8_t k_chord[4] = {53, 60, 63, 67};
    static const uint8_t k_kinds[3] = {TILES_BUBBLE_PEBBLE, TILES_BUBBLE_ICICLE, TILES_BUBBLE_PUDDLE};
    for (uint32_t i = 0; i < 3u; i++) {
        const tiles_bubble_params_t *b = &g_bubble_factory[k_kinds[i]];
        for (uint32_t k = 0; k < 4u; k++) {
            stream_t still = stream_of(b, k_chord, 4u, k_chord[k], 0.0f, 0.0f, 0u);
            /* Tilted, one that climbs goes higher in key; the others glide. */
            float tilt = b->reach > 0.0f ? 1.0f : 0.0f;
            stream_t chord = stream_of(b, k_chord, 4u, k_chord[k], 1.0f, 0.5f * tilt, 0u);
            stream_t alone = stream_of(b, &k_chord[k], 1u, k_chord[k], 1.0f, tilt, 200u);
            CHECK(still.count == 0u, "kind %u: %u bubbles unpressed", k_kinds[i], still.count);
            CHECK(chord.count > 20u && alone.count > 20u, "kind %u: %u and %u in 8 s", k_kinds[i], chord.count, alone.count);
            CHECK(chord.late_ms <= b->loose_ms + 1.0f && alone.late_ms <= b->loose_ms + 1.0f, "kind %u: %.1f, %.1f ms late",
                  k_kinds[i], (double)chord.late_ms, (double)alone.late_ms);
            CHECK(chord.cents < 3.0f && alone.cents < 3.0f, "kind %u: %.1f, %.1f cents off", k_kinds[i], (double)chord.cents,
                  (double)alone.cents);
            CHECK(b->reach <= 0.0f || chord.astray + alone.astray == 0u, "kind %u: %u and %u off the chord and the key",
                  k_kinds[i], chord.astray, alone.astray);
        }
    }
    /* The extremes a record may hold stay finite and bounded. */
    static const tiles_bubble_params_t k_wild[2] = {
        {.rate = 200.0f, .rate_pressure = 400.0f, .rise = 4.0f, .decay_ms = 5000.0f, .pitch_spread = 24.0f, .tone = 1.0f,
         .burst = 6.0f, .settle = 0.5f, .settle_ms = 500.0f, .shine = 1.0f, .ratio = 16.0f, .shine_life = 1.0f,
         .shine_rest = 1.0f, .reach = 4.0f, .climb = -1.0f, .stride = 7.0f, .from = 4.0f, .grid = 0.001f, .hits = 16.0f,
         .hits_pressure = 16.0f, .weave = 8.0f, .loose_ms = 100.0f},
        {.rise = -2.0f, .decay_ms = 5.0f, .burst = 1.0f, .settle = 1.0f, .shine = 1.0f, .from = -2.0f, .reach = 0.01f,
         .grid = 16.0f, .hits_pressure = -16.0f}};
    for (uint32_t i = 0; i < 2u; i++) {
        static tiles_bubble_voice_t v;
        synth_patch_t p = bubble_patch(&k_wild[i]);
        tiles_bubble_world_t w = {.scale = 0u, .step = STEP_120};
        synth_input_t in = {120.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f};
        tiles_bubble_voice_start(&v, &p, &in, 3u, false);
        float peak = 0.0f;
        for (uint32_t block = 0; block < 6000u; block++) {
            float l[16] = {0}, r[16] = {0};
            w.at += 16.0f * w.step;
            in.note = 60.0f + 60.0f * sinf((float)block * 0.01f);
            tiles_bubble_voice_render(&v, &p, &w, 120u, &in, l, r, 16u);
            for (uint32_t s = 0; s < 16u; s++) {
                peak = isfinite(l[s]) && isfinite(r[s]) ? fmaxf(peak, fabsf(l[s]) + fabsf(r[s])) : 1e9f;
            }
        }
        CHECK(peak > 0.0f && peak < 12.0f, "extremes %u: peak %.2f", i, (double)peak);
    }
    printf("  grid: quiet until leaned on, then in time and on the chord's notes, or the key's\n");
}

static void test_resonators(void) {
    /* C minor: noise through them rings C, not C sharp. */
    tiles_fx_init(tiles_fx_memory());
    tiles_fx_set_scale(0x5ADu);
    static float in[96000];
    uint32_t seed = 1u;
    for (uint32_t i = 0; i < 48000u; i++) {
        seed = seed * 1664525u + 1013904223u;
        in[i] = ((float)(seed >> 8) * (1.0f / 8388608.0f) - 1.0f) * 0.1f;
    }
    memset(s_l, 0, sizeof(s_l));
    memset(s_r, 0, sizeof(s_r));
    for (uint32_t i = 0; i < 48000u; i += 16u) {
        tiles_fx_resonator(&in[i], &s_l[i], &s_r[i], 16u);
    }
    float mid[48000];
    for (uint32_t i = 0; i < 48000u; i++) {
        mid[i] = s_l[i] + s_r[i];
    }
    double c = goertzel(&mid[24000], 24000u, 261.63), cs = goertzel(&mid[24000], 24000u, 277.18);
    CHECK(c > 4.0 * cs, "resonators: C %.5f, C sharp %.5f", c, cs);
    /* A new key: G minor rings G, not C sharp. */
    tiles_fx_set_scale((uint16_t)(((0x5ADu << 7) | (0x5ADu >> 5)) & 0xFFFu));
    memset(s_l, 0, sizeof(s_l));
    memset(s_r, 0, sizeof(s_r));
    for (uint32_t i = 0; i < 48000u; i += 16u) {
        tiles_fx_resonator(&in[i], &s_l[i], &s_r[i], 16u);
    }
    for (uint32_t i = 0; i < 48000u; i++) {
        mid[i] = s_l[i] + s_r[i];
    }
    double g = goertzel(&mid[24000], 24000u, 196.0 * 2.0), cs2 = goertzel(&mid[24000], 24000u, 277.18);
    CHECK(g > 4.0 * cs2, "resonators in G: G %.5f, C sharp %.5f", g, cs2);
    printf("  resonators: ring the scale's notes, follow a new key\n");
}

/* A sine wavetable patch. */
static synth_patch_t plain(void) {
    synth_patch_t p;
    memset(&p, 0, sizeof(p));
    p.name = "t";
    p.bank = TILES_WT_BANK_CLASSIC;
    p.unison = 1;
    p.filter = SYNTH_FILTER_LP12;
    p.cutoff_hz = 20000.0f;
    p.amp = (synth_adsr_t){1.0f, 100.0f, 1.0f, 100.0f, 0.0f};
    p.mod = p.amp;
    p.level = 1.0f;
    return p;
}

static tiles_wt_bank_t s_banks[TILES_WT_BANK_COUNT];

static void design(void *ctx, uint32_t frame, tiles_wt_spectrum_t *spectrum) {
    static float scratch[TILES_WT_SCRATCH_FLOATS];
    tiles_wt_design((uint32_t)(uintptr_t)ctx, frame, spectrum, scratch);
}

static void voice_run(const synth_patch_t *p, synth_input_t in, uint32_t n) {
    static synth_voice_t v;
    static synth_context_t ctx;
    for (uint32_t b = 0; b < TILES_WT_BANK_COUNT; b++) {
        ctx.banks[b] = &s_banks[b];
    }
    memset(&v, 0, sizeof(v));
    synth_voice_start(&v, p, NULL, &in, 99u, false);
    memset(s_l, 0, n * sizeof(float));
    memset(s_r, 0, n * sizeof(float));
    for (uint32_t i = 0; i < n; i += 16u) {
        synth_voice_render(&v, &ctx, &in, &s_l[i], &s_r[i], 16u);
    }
}

static void test_routes(void) {
    static tiles_wt_spectrum_t spectrum;
    static float scratch[TILES_WT_SCRATCH_FLOATS];
    for (uint32_t b = 0; b < TILES_WT_BANK_COUNT; b++) {
        tiles_wt_build(&s_banks[b], design, (void *)(uintptr_t)b, &spectrum, scratch);
    }
    /* Pressure to pitch: +12 at full pressure plays an octave up. */
    synth_patch_t p = plain();
    p.routes[0] = (synth_route_t){SYNTH_SRC_PRESSURE, SYNTH_DST_PITCH, 12000};
    voice_run(&p, (synth_input_t){69.0f, 0.8f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f}, 24000u);
    double a = goertzel(&s_l[4800], 19200u, 440.0), up = goertzel(&s_l[4800], 19200u, 880.0);
    CHECK(up > 20.0 * a, "pressure to pitch: 440 %.5f, 880 %.5f", a, up);
    /* The same from the last route, the others set and doing nothing. */
    for (uint32_t i = 0; i < SYNTH_ROUTES; i++) {
        p.routes[i] = (synth_route_t){SYNTH_SRC_VELOCITY, SYNTH_DST_CUTOFF, 0};
    }
    p.routes[SYNTH_ROUTES - 1u] = (synth_route_t){SYNTH_SRC_PRESSURE, SYNTH_DST_PITCH, 12000};
    voice_run(&p, (synth_input_t){69.0f, 0.8f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f}, 24000u);
    CHECK(goertzel(&s_l[4800], 19200u, 880.0) > 0.99 * up, "the last route isn't heard");
    /* An LFO to the feel: the motor's share swings, the sound is untouched. */
    {
        static float plain_l[24000];
        p = plain();
        synth_input_t in = {57.0f, 0.8f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        p.lfo = (synth_lfo_cfg_t){.rate = 4.0f};
        p.routes[0] = (synth_route_t){SYNTH_SRC_LFO1, SYNTH_DST_CUTOFF, 0}; /* running, reaching nothing */
        voice_run(&p, in, 24000u);
        memcpy(plain_l, s_l, sizeof(plain_l));
        p.routes[0] = (synth_route_t){SYNTH_SRC_LFO1, SYNTH_DST_FEEL, 800};
        voice_run(&p, in, 24000u);
        CHECK(memcmp(plain_l, s_l, sizeof(plain_l)) == 0, "a route to the feel changed the sound");
        synth_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        for (uint32_t b = 0; b < TILES_WT_BANK_COUNT; b++) {
            ctx.banks[b] = &s_banks[b];
        }
        ctx.beats_per_second = 2.0f;
        static synth_voice_t v;
        float lo = 9.0f, hi = -9.0f;
        synth_voice_start(&v, &p, NULL, &in, 7u, false);
        for (uint32_t i = 0; i < 24000u; i += 16u) {
            synth_voice_render(&v, &ctx, &in, &s_l[i], &s_r[i], 16u);
            lo = fminf(lo, v.feel_now);
            hi = fmaxf(hi, v.feel_now);
        }
        CHECK(lo < -0.7f && hi > 0.7f && hi < 0.81f, "LFO to the feel: %.2f to %.2f", (double)lo, (double)hi);
    }
    /* Motion to the morph: a saw's place reached by the track's motion. */
    p = plain();
    p.routes[0] = (synth_route_t){SYNTH_SRC_MOTION, SYNTH_DST_WAVE, 429};
    voice_run(&p, (synth_input_t){57.0f, 0.8f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, 24000u);
    double still = goertzel(&s_l[4800], 19200u, 440.0);
    voice_run(&p, (synth_input_t){57.0f, 0.8f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f}, 24000u);
    double moved = goertzel(&s_l[4800], 19200u, 440.0);
    CHECK(moved > 20.0 * still, "motion to wave: 2nd harmonic %.5f -> %.5f", still, moved);
    /* The morph (a layer's tilt) moves a wavetable through its table. */
    p = plain();
    voice_run(&p, (synth_input_t){57.0f, 0.8f, 0.0f, 0.0f, 0.6f, 0.0f, 0.0f}, 24000u);
    double morphed = goertzel(&s_l[4800], 19200u, 440.0);
    CHECK(morphed > 20.0 * still, "morph: 2nd harmonic %.5f -> %.5f", still, morphed);
    printf("  routes: pressure onto pitch, motion onto the wave, the morph through the table\n");
}

/* A hybrid in the engine: pressure moves the note from its sound (a sine
 * wavetable) to its layer (bubbles an octave up the scale). */
static void test_hybrid(void) {
    static tiles_sound_t s;
    static const tiles_bubble_params_t k_ring = {.rate = 0.0f, .size = 0.5f, .rise = 0.0f, .decay_ms = 4000.0f,
                                                 .scale_lock = 1.0f, .burst = 1.0f};
    synth_patch_t layer = bubble_patch(&k_ring);
    layer.layer_tilt = 0.0f;
    synth_patch_t main = plain();
    main.layer_balance = -1.0f;
    main.layer_pressure = 2.0f;
    tiles_sound_from_patch(&s, &main);
    s.under = layer;
    s.under_params.bubble = k_ring;
    s.patch.under = &s.under;
    tiles_sound_fix(&s);
    CHECK(s.under.bubble == &s.under_params.bubble, "the layer's bubbles point away");
    printf("  hybrid: a sound and its layer of another engine in one record\n");
}

int main(void) {
    test_bubbles();
    test_grid();
    test_resonators();
    test_routes();
    test_hybrid();
    if (s_failures != 0) {
        printf("test_signature: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_signature: ok\n");
    return 0;
}
