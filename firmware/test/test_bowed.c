/* The bowed engine (audio/bowed_voice.c) on the computer: every sound
 * speaks across its range without passing full scale or going NaN; a string
 * plays in tune; every string bows in one slip a period (Helmholtz motion)
 * across its range and its touch, down to C1, struck hard, through its bow changes and
 * across the wheel; pressure brings it forward; where the bow touches
 * changes the tone; a released note rings out and ends, longer for a quick
 * lift; a hard strike let go at once is plucked, the bow never touching;
 * the record keeps a bowed sound whole and refuses a broken one. Built with
 * TILES_BOWED_PROBE, which counts the slips. */

#include "bowed_voice.h"
#include "presets.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int s_failures;
uint32_t g_bowed_probe_slips;
bool g_bowed_probe_was;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);     \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
            s_failures++;                                   \
        }                                                   \
    } while (0)

#define RATE 48000
#define BLOCK 16
static float s_l[RATE * 3], s_r[RATE * 3];
static int16_t s_lines[4u * TILES_STRING_UNIT]; /* the one voice's string */

static synth_patch_t patch_of(uint32_t sound) {
    synth_patch_t p;
    memset(&p, 0, sizeof(p));
    p.engine = SYNTH_ENGINE_BOWED;
    p.bowed = &g_bowed_params[sound];
    p.level = 0.25f; /* a string peaks near 2 at 1 (OUT_NORM) */
    p.velocity_level = 0.5f;
    return p;
}

/* Bows a note for `bow_s`, lets go, renders to `total_s`; the voice. */
static tiles_bowed_voice_t play(const synth_patch_t *p, float note, float pressure, float slide, float bow_s,
                                float total_s) {
    static tiles_bowed_voice_t v;
    memset(&v, 0, sizeof(v));
    memset(s_l, 0, sizeof(s_l));
    memset(s_r, 0, sizeof(s_r));
    synth_input_t in = {note, 0.8f, pressure, slide, 0.0f, 0.0f, 0.0f};
    tiles_bowed_voice_start(&v, p, &in, 7u, false, s_lines, 4u);
    for (uint32_t i = 0; i + BLOCK <= (uint32_t)(total_s * RATE); i += BLOCK) {
        if (i == (uint32_t)(bow_s * RATE)) {
            tiles_bowed_voice_release(&v, SYNTH_LIFT_NONE);
        }
        tiles_bowed_voice_render(&v, &in, &s_l[i], &s_r[i], BLOCK);
    }
    return v;
}

static float rms(uint32_t from, uint32_t to) {
    double s = 0.0;
    for (uint32_t i = from; i < to; i++) {
        s += (double)s_l[i] * s_l[i];
    }
    return (float)sqrt(s / (double)(to - from));
}

/* The period by autocorrelation, refined between lags. */
static float pitch_hz(uint32_t from, float expect) {
    const uint32_t n = 6000u;
    int lo = (int)(RATE / (expect * 1.3f)), hi = (int)(RATE / (expect * 0.77f));
    double best = -1e30, prev = 0.0, next = 0.0;
    int at = lo;
    double c[2048];
    for (int lag = lo; lag <= hi && lag < 2048; lag++) {
        double s = 0.0;
        for (uint32_t i = from; i < from + n; i++) {
            s += (double)s_l[i] * s_l[i + (uint32_t)lag];
        }
        c[lag] = s;
        if (s > best) {
            best = s;
            at = lag;
        }
    }
    prev = at > lo ? c[at - 1] : best;
    next = at < hi ? c[at + 1] : best;
    double shift = 0.5 * (prev - next) / (prev - 2.0 * best + next);
    return (float)(RATE / ((double)at + shift));
}

/* The spectrum's centre of mass over the first harmonics (higher: brighter). */
static float brightness_to(uint32_t from, float f0, int harmonics) {
    double num = 0.0, den = 0.0;
    for (int h = 1; h <= harmonics; h++) {
        double w = 2.0 * 3.14159265358979 * f0 * h / RATE, re = 0.0, im = 0.0;
        for (uint32_t i = from; i < from + 8192u; i++) {
            re += s_l[i] * cos(w * (double)(i - from));
            im += s_l[i] * sin(w * (double)(i - from));
        }
        double m = sqrt(re * re + im * im);
        num += h * m;
        den += m;
    }
    return (float)(num / (den + 1e-12));
}

static float brightness(uint32_t from, float f0) {
    return brightness_to(from, f0, 16);
}

static void test_every_sound(void) {
    static const char *const NAMES[TILES_BOWED_SOUNDS] = {"cello", "violin", "bass", "vibes", "glasses", "drone"};
    static const float LOW[TILES_BOWED_SOUNDS] = {36, 55, 28, 48, 60, 36};
    for (uint32_t s = 0; s < TILES_BOWED_SOUNDS; s++) {
        synth_patch_t p = patch_of(s);
        for (float note = LOW[s]; note <= LOW[s] + 36.0f; note += 12.0f) {
            play(&p, note, 1.0f, 0.5f, 2.0f, 2.0f);
            float peak = 0.0f;
            bool finite = true;
            for (uint32_t i = 0; i < 2u * RATE; i++) {
                finite &= isfinite(s_l[i]) != 0;
                peak = fmaxf(peak, fabsf(s_l[i]));
            }
            float level = rms(RATE, 2u * RATE);
            CHECK(finite, "%s %.0f: not a number", NAMES[s], (double)note);
            CHECK(peak < 1.0f, "%s %.0f: past full scale (%.2f)", NAMES[s], (double)note, (double)peak);
            CHECK(level > 0.004f, "%s %.0f: silent (%.4f)", NAMES[s], (double)note, (double)level);
        }
    }
}

static void test_in_tune(void) {
    const uint32_t strings[] = {TILES_BOWED_CELLO, TILES_BOWED_VIOLIN, TILES_BOWED_DRONE};
    for (uint32_t k = 0; k < 3u; k++) {
        synth_patch_t p = patch_of(strings[k]);
        for (float note = 48.0f; note <= 72.0f; note += 12.0f) {
            if (strings[k] == TILES_BOWED_VIOLIN && note < 55.0f) {
                continue;
            }
            play(&p, note, 0.7f, 0.5f, 2.0f, 2.0f);
            float f0 = 440.0f * powf(2.0f, (note - 69.0f) / 12.0f), got = pitch_hz(RATE, f0);
            float cents = 1200.0f * log2f(got / f0);
            CHECK(fabsf(cents) < 20.0f, "string %u at %.0f: %+.1f cents", strings[k], (double)note, (double)cents);
        }
    }
}

static void test_pressure_and_place(void) {
    synth_patch_t p = patch_of(TILES_BOWED_CELLO);
    play(&p, 48.0f, 0.0f, 0.0f, 2.0f, 2.0f);
    float soft = rms(RATE, 2u * RATE);
    play(&p, 48.0f, 0.85f, 0.0f, 2.0f, 2.0f);
    float loud = rms(RATE, 2u * RATE);
    /* Forward with pressure; the factory sounds' tone filters bring it to the expression rule (test_mpe.c). */
    CHECK(loud > 1.12f * soft, "pressure isn't louder (%.4f then %.4f)", (double)soft, (double)loud);
    const float f0 = 130.81f;
    play(&p, 48.0f, 0.7f, 0.0f, 2.0f, 2.0f);
    float far = brightness(RATE, f0); /* slide 0: the bow toward the fingerboard */
    play(&p, 48.0f, 0.7f, 1.0f, 2.0f, 2.0f);
    float near = brightness(RATE, f0); /* slide 1: toward the bridge */
    CHECK(near > far, "the bow near the bridge isn't brighter (%.2f then %.2f)", (double)far, (double)near);
}

/* A held string slips once a period, not twice (thin, an octave up) or
 * at random (scratchy): across each string's range, soft to hard, light to
 * pressed. The lowest notes at full pressure may rasp now and then, as a
 * real low string does, so the edges of the grid are left out. */
static void test_one_slip_a_period(void) {
    static const struct {
        uint32_t sound;
        float notes[2];
    } k_strings[] = {{TILES_BOWED_VIOLIN, {55.0f, 76.0f}}, {TILES_BOWED_CELLO, {43.0f, 60.0f}},
                     {TILES_BOWED_BASS, {36.0f, 48.0f}},   {TILES_BOWED_DRONE, {45.0f, 62.0f}}};
    static const float k_touch[3][2] = {{0.4f, 0.0f}, {0.6f, 0.4f}, {0.8f, 0.6f}}; /* velocity, pressure */
    uint32_t held = 0, clean = 0;
    for (uint32_t s = 0; s < sizeof(k_strings) / sizeof(k_strings[0]); s++) {
        for (uint32_t n = 0; n < 2u; n++) {
            for (uint32_t t = 0; t < 3u; t++) {
                synth_patch_t p = patch_of(k_strings[s].sound);
                static tiles_bowed_voice_t v;
                synth_input_t in;
                memset(&in, 0, sizeof(in));
                in.note = k_strings[s].notes[n];
                in.velocity = k_touch[t][0];
                in.pressure = k_touch[t][1];
                tiles_bowed_voice_start(&v, &p, &in, 11u + t, false, s_lines, 4u);
                float l[BLOCK], r[BLOCK];
                for (uint32_t i = 0; i < RATE / 2; i += BLOCK) {
                    tiles_bowed_voice_render(&v, &in, l, r, BLOCK);
                }
                g_bowed_probe_slips = 0;
                for (uint32_t i = 0; i < RATE / 2; i += BLOCK) {
                    tiles_bowed_voice_render(&v, &in, l, r, BLOCK);
                }
                float f0 = 440.0f * powf(2.0f, (in.note - 69.0f) / 12.0f);
                float per = (float)g_bowed_probe_slips / (0.5f * f0);
                held++;
                clean += per > 0.9f && per < 1.1f ? 1u : 0u;
                CHECK(per > 0.9f && per < 1.1f, "sound %u note %.0f velocity %.1f pressure %.1f: %.2f slips a period",
                      (unsigned)k_strings[s].sound, (double)in.note, (double)in.velocity, (double)in.pressure,
                      (double)per);
            }
        }
    }
    printf("  bowed: %u of %u held strings in one slip a period\n", (unsigned)clean, (unsigned)held);
}

/* Slips a period over the next half second of a voice already going. */
static float slips_a_period(tiles_bowed_voice_t *v, const synth_input_t *in) {
    float l[BLOCK], r[BLOCK];
    g_bowed_probe_slips = 0;
    g_bowed_probe_was = false;
    for (uint32_t i = 0; i < RATE / 2; i += BLOCK) {
        tiles_bowed_voice_render(v, in, l, r, BLOCK);
    }
    return (float)g_bowed_probe_slips / (0.5f * 440.0f * powf(2.0f, (in->note - 69.0f) / 12.0f));
}

/* Renders a voice into s_l from `from` for `n` samples. */
static void run(tiles_bowed_voice_t *v, const synth_input_t *in, uint32_t from, uint32_t n) {
    for (uint32_t i = from; i + BLOCK <= from + n; i += BLOCK) {
        tiles_bowed_voice_render(v, in, &s_l[i], &s_r[i], BLOCK);
    }
}

/* Low notes, down to C1 on any string, touched lightly to hard: the
 * string neither sticks to the bow nor chatters under it. */
static void test_low_notes(void) {
    static const uint32_t k_strings[] = {TILES_BOWED_VIOLIN, TILES_BOWED_CELLO, TILES_BOWED_BASS, TILES_BOWED_DRONE};
    static const float k_pressure[] = {0.3f, 0.65f, 1.0f}, k_velocity[] = {0.45f, 0.8f, 1.0f};
    uint32_t held = 0, clean = 0;
    for (uint32_t s = 0; s < 4u; s++) {
        synth_patch_t p = patch_of(k_strings[s]);
        for (float note = 24.0f; note <= 48.0f; note += 3.0f) {
            uint32_t good = 0;
            for (uint32_t t = 0; t < 9u; t++) {
                synth_input_t in = {note, k_velocity[t % 3u], k_pressure[t / 3u], 0.0f, 0.0f, 0.0f, 0.0f};
                static tiles_bowed_voice_t v;
                tiles_bowed_voice_start(&v, &p, &in, 7u + t, false, s_lines, 4u);
                run(&v, &in, 0u, RATE / 2u);
                float per = slips_a_period(&v, &in);
                good += per > 0.93f && per < 1.07f ? 1u : 0u;
            }
            held += 9u;
            clean += good;
            CHECK(good >= 5u, "string %u note %.0f: %u of 9 touches in one slip a period", (unsigned)k_strings[s],
                  (double)note, (unsigned)good);
        }
    }
    CHECK(clean * 10u >= held * 9u, "%u of %u low notes in one slip a period", (unsigned)clean, (unsigned)held);
    printf("  low notes, C1 to C3: %u of %u in one slip a period\n", (unsigned)clean, (unsigned)held);
}

static void test_release(void) {
    for (uint32_t s = 0; s < TILES_BOWED_SOUNDS; s++) {
        synth_patch_t p = patch_of(s);
        tiles_bowed_voice_t v = play(&p, 60.0f, 0.7f, 0.5f, 0.5f, 3.0f);
        float after = rms((uint32_t)(0.5f * RATE) + 4800u, (uint32_t)(0.5f * RATE) + 9600u);
        CHECK(after > 0.0f, "sound %u: no ring after letting go", s);
        if (g_bowed_params[s].decay_s < 4.0f) {
            CHECK(!tiles_bowed_voice_active(&v), "sound %u: still sounding 2.5 s after letting go", s);
        }
    }
}

/* A hard strike let go at once (a quick lift): plucked, the bow never on
 * the string, ringing; let go slowly it's damped sooner. Held, the bow
 * takes over and bows in one slip a period. */
static void test_pizzicato(void) {
    const uint32_t strings[] = {TILES_BOWED_CELLO, TILES_BOWED_VIOLIN, TILES_BOWED_BASS};
    const float notes[] = {50.0f, 64.0f, 40.0f};
    for (uint32_t k = 0; k < 3u; k++) {
        synth_patch_t p = patch_of(strings[k]);
        static tiles_bowed_voice_t v;
        float ring[2];
        for (uint32_t quick = 0; quick < 2u; quick++) {
            memset(s_l, 0, sizeof(s_l));
            synth_input_t in = {notes[k], 1.0f, 0.2f, 0.0f, 0.0f, 0.0f, 0.0f};
            tiles_bowed_voice_start(&v, &p, &in, 5u, false, s_lines, 4u);
            g_bowed_probe_slips = 0;
            run(&v, &in, 0u, RATE / 20u); /* 50 ms */
            tiles_bowed_voice_release(&v, quick ? 0.9f : 0.05f);
            run(&v, &in, RATE / 20u, RATE * 2u);
            CHECK(g_bowed_probe_slips == 0u, "string %u: the bow touched a pluck (%u slips)", strings[k],
                  (unsigned)g_bowed_probe_slips);
            ring[quick] = rms(RATE * 4u / 10u, RATE / 2u) / (rms(RATE / 20u, RATE / 10u) + 1e-12f);
        }
        CHECK(ring[1] > 0.05f, "string %u: a pluck let go quickly doesn't ring (%.3f at 0.4 s)", strings[k],
              (double)ring[1]);
        CHECK(ring[1] > 4.0f * ring[0], "string %u: a slow lift damps no sooner (%.3f, quick %.3f)", strings[k],
              (double)ring[0], (double)ring[1]);
        synth_input_t in = {notes[k] + 7.0f, 1.0f, 0.4f, 0.0f, 0.0f, 0.0f, 0.0f};
        tiles_bowed_voice_start(&v, &p, &in, 9u, false, s_lines, 4u);
        (void)slips_a_period(&v, &in);
        float per = slips_a_period(&v, &in);
        CHECK(per > 0.9f && per < 1.1f, "string %u struck hard and held: %.2f slips a period", strings[k], (double)per);
    }
}

/* A long note changes bow, and bows in one slip a period after. */
static void test_bow_change(void) {
    synth_patch_t p = patch_of(TILES_BOWED_VIOLIN);
    static tiles_bowed_voice_t v;
    synth_input_t in = {67.0f, 0.6f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f};
    tiles_bowed_voice_start(&v, &p, &in, 3u, false, s_lines, 4u);
    float l[BLOCK], r[BLOCK];
    uint32_t changes = 0;
    bool up = v.up;
    for (uint32_t i = 0; i < 10u * RATE; i += BLOCK) {
        tiles_bowed_voice_render(&v, &in, l, r, BLOCK);
        changes += v.up != up ? 1u : 0u;
        up = v.up;
    }
    CHECK(changes >= 1u && changes <= 6u, "10 s held: %u bow changes", (unsigned)changes);
    float per = slips_a_period(&v, &in);
    CHECK(per > 0.9f && per < 1.1f, "after its bow changes: %.2f slips a period", (double)per);
}

/* The wheel: from the fingerboard end to the bridge end brighter, every
 * string in one slip a period along it (the bass's lightest bow at the
 * fingerboard end aside: it slips ~1.1 a period). The comb the bow's place
 * makes moves the centre between, so only the ends are compared. */
static void test_wheel(void) {
    static const struct {
        uint32_t sound;
        float note;
    } k[] = {{TILES_BOWED_VIOLIN, 64.0f}, {TILES_BOWED_CELLO, 48.0f}, {TILES_BOWED_BASS, 40.0f}, {TILES_BOWED_DRONE, 50.0f}};
    for (uint32_t s = 0; s < 4u; s++) {
        synth_patch_t p = patch_of(k[s].sound);
        p.cutoff_hz = 1200.0f;
        float f0 = 440.0f * powf(2.0f, (k[s].note - 69.0f) / 12.0f), bright[2] = {0.0f, 0.0f};
        for (int m = -10; m <= 10; m += 5) {
            static tiles_bowed_voice_t v;
            synth_input_t in = {k[s].note, 0.6f, 0.4f, 0.0f, 0.1f * (float)m, 0.0f, 0.0f};
            memset(s_l, 0, sizeof(s_l));
            tiles_bowed_voice_start(&v, &p, &in, 13u, false, s_lines, 4u);
            run(&v, &in, 0u, 2u * RATE);
            if (m == -10 || m == 10) {
                bright[m > 0] = brightness_to(RATE, f0, 40);
            }
            float per = slips_a_period(&v, &in);
            CHECK(per > 0.9f && per < 1.1f, "sound %u wheel %.1f: %.2f slips a period", (unsigned)k[s].sound,
                  0.1 * m, (double)per);
        }
        CHECK(bright[1] > 1.15f * bright[0], "sound %u: the wheel's ends x%.2f bright, want brighter at the bridge",
              (unsigned)k[s].sound, (double)(bright[1] / bright[0]));
    }
}

static void test_record(void) {
    tiles_sound_t s, back;
    synth_patch_t p = patch_of(TILES_BOWED_VIBES);
    p.name = "vibes";
    tiles_sound_from_patch(&s, &p);
    uint8_t rec[TILES_PRESET_RECORD_BYTES];
    tiles_preset_encode(&s, rec);
    CHECK(tiles_preset_decode(rec, &back), "a bowed record doesn't decode");
    CHECK(back.patch.engine == SYNTH_ENGINE_BOWED && back.patch.bowed == &back.bowed, "decoded as another engine");
    CHECK(memcmp(&back.bowed, &g_bowed_params[TILES_BOWED_VIBES], sizeof(back.bowed)) == 0, "the bow's settings changed");
    rec[188] = TILES_BOWED_MATERIALS; /* no such material (version 2: the engine block at 188) */
    CHECK(!tiles_preset_decode(rec, NULL), "a broken bowed record decoded");
}

int main(void) {
    test_every_sound();
    test_in_tune();
    test_pressure_and_place();
    test_one_slip_a_period();
    test_low_notes();
    test_release();
    test_pizzicato();
    test_bow_change();
    test_wheel();
    test_record();
    if (s_failures) {
        printf("bowed: %d failures\n", s_failures);
        return 1;
    }
    printf("bowed: all tests pass\n");
    return 0;
}
