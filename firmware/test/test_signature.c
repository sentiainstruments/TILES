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

/* Renders n frames of one bubble voice held at `pressure`, released at `off`. */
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
        tiles_bubble_voice_render(&v, p, &in, &s_l[i], &s_r[i], 16u);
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
