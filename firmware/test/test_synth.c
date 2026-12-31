/* The wavetable engine's DSP measured on the computer: band-limiting,
 * filter responses, envelope times, and every factory sound played
 * through the engine (audio/synth_voice.c, wavetable.c, audio_engine.c). */

#include "audio_engine.h"
#include "grain_voice.h"
#include "presets.h"
#include "synth_voice.h"
#include "wavetable.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int s_failures;

#define CHECK(cond, ...)                                     \
    do {                                                     \
        if (!(cond)) {                                       \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);      \
            printf(__VA_ARGS__);                             \
            printf("\n");                                    \
            s_failures++;                                    \
        }                                                    \
    } while (0)

#define FS 48000.0
static tiles_wt_bank_t s_banks[TILES_WT_BANK_COUNT];
static tiles_wt_spectrum_t s_spectrum;
static float s_scratch[TILES_WT_SCRATCH_FLOATS];
static synth_context_t s_ctx;

static void design(void *ctx, uint32_t frame, tiles_wt_spectrum_t *spectrum) {
    tiles_wt_design(*(const uint32_t *)ctx, frame, spectrum, s_scratch);
}

static void build_banks(void) {
    for (uint32_t b = 0; b < TILES_WT_BANK_COUNT; b++) {
        tiles_wt_build(&s_banks[b], design, &b, &s_spectrum, s_scratch);
        s_ctx.banks[b] = &s_banks[b];
    }
    s_ctx.beats_per_second = 2.0f;
}

/* Magnitude of bin k of x[0..n) (a plain DFT). */
static double bin(const float *x, uint32_t n, uint32_t k) {
    double re = 0.0, im = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        double a = 2.0 * M_PI * (double)k * (double)i / (double)n;
        re += x[i] * cos(a);
        im -= x[i] * sin(a);
    }
    return sqrt(re * re + im * im);
}

static double db(double ratio) {
    return 20.0 * log10(ratio > 1e-12 ? ratio : 1e-12);
}

/* ---- wavetables ---------------------------------------------------------- */

static void test_levels(void) {
    /* Each level holds only its harmonics: nothing above them. */
    const tiles_wt_bank_t *classic = &s_banks[TILES_WT_BANK_CLASSIC];
    for (uint32_t level = 0; level < TILES_WT_LEVELS; level += 2u) {
        uint32_t len = 1u << tiles_wt_level_bits(level), harmonics = TILES_WT_TOP_HARMONICS >> level;
        static float x[1024];
        for (uint32_t i = 0; i < len; i++) {
            x[i] = (float)tiles_wt_sample(classic, 3u, tiles_wt_level_offset(level) + i);
        }
        double fundamental = bin(x, len, 1u), above = 0.0;
        for (uint32_t k = harmonics + 1u; k < len / 2u; k++) {
            double m = bin(x, len, k);
            above = m > above ? m : above;
        }
        CHECK(db(above / fundamental) < -80.0, "level %u has content above harmonic %u (%.1f dB)", level, harmonics,
              db(above / fundamental));
        CHECK(tiles_wt_sample(classic, 3u, tiles_wt_level_offset(level) + len) ==
                  tiles_wt_sample(classic, 3u, tiles_wt_level_offset(level)),
              "level %u guard point",
              level);
    }
    /* Every frame comes out equally loud. */
    for (uint32_t b = 0; b < TILES_WT_BANK_COUNT; b++) {
        double lo = 1e9, hi = 0.0;
        for (uint32_t f = 0; f < TILES_WT_FRAMES; f++) {
            double sum = 0.0;
            for (uint32_t i = 0; i < 1024u; i++) {
                double v = tiles_wt_sample(&s_banks[b], f, i) * (double)s_banks[b].gain;
                sum += v * v;
            }
            double r = sqrt(sum / 1024.0);
            lo = r < lo ? r : lo;
            hi = r > hi ? r : hi;
        }
        CHECK(db(hi / lo) < 0.5, "bank %u frames differ in loudness by %.2f dB", b, db(hi / lo));
    }
    CHECK(tiles_wt_level(20.0f / 48000.0f) == 0u, "a low note isn't on the top level");
    CHECK(tiles_wt_level(0.4f) == TILES_WT_LEVELS - 1u, "a very high note isn't on the sine");
}

/* A saw from the voice at `hz` (bin-aligned over 0.1 s): the strongest
 * component below 18 kHz that isn't a harmonic, against the fundamental. */
static double alias_db(float note, double hz) {
    static const synth_patch_t saw = {
        .name = "t", .bank = TILES_WT_BANK_CLASSIC, .wave = 3.0f / 7.0f, .unison = 1, .phase_reset = true,
        .filter = SYNTH_FILTER_LP12, .cutoff_hz = 20000.0f, .amp = {0.3f, 10.0f, 1.0f, 10.0f, 0.0f},
        .mod = {1.0f, 10.0f, 1.0f, 10.0f, 0.0f}, .level = 1.0f,
    };
    static synth_voice_t v;
    static float l[4800 + 2400], r[4800 + 2400];
    memset(&v, 0, sizeof(v));
    memset(l, 0, sizeof(l));
    memset(r, 0, sizeof(r));
    synth_input_t in = {note, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    synth_voice_start(&v, &saw, NULL, &in, 1u, false);
    synth_voice_render(&v, &s_ctx, &in, l, r, 7200u);
    const float *x = l + 2400; /* past the attack and the filter settling */
    double f0 = bin(x, 4800u, (uint32_t)lround(hz / 10.0)), worst = 0.0;
    for (uint32_t k = 2; k < 1800u; k++) {
        double f = k * 10.0, h = f / hz;
        if (fabs(h - round(h)) * hz < 15.0) {
            continue; /* a harmonic */
        }
        double m = bin(x, 4800u, k);
        worst = m > worst ? m : worst;
    }
    return db(worst / f0);
}

static void test_aliasing(void) {
    double a7 = alias_db(105.0f, 3520.0);  /* A7 */
    double a5 = alias_db(81.0f, 880.0);    /* A5 */
    double a3 = alias_db(57.0f, 220.0);    /* A3 */
    printf("  saw aliasing below 18 kHz: A3 %.1f dB, A5 %.1f dB, A7 %.1f dB\n", a3, a5, a7);
    CHECK(a3 < -60.0 && a5 < -60.0 && a7 < -60.0, "saw aliases too loud (A3 %.1f, A5 %.1f, A7 %.1f dB)", a3, a5,
          a7);
}

/* ---- filters ---------------------------------------------------------------- */

/* Steady-state gain of a sine at `hz` through a filter. */
static double svf_gain(float cutoff, float res, double hz) {
    synth_svf_t f;
    memset(&f, 0, sizeof(f));
    synth_svf_set(&f, cutoff, res);
    double peak = 0.0;
    for (uint32_t i = 0; i < 48000u; i++) {
        float y = synth_svf_tick(&f, (float)sin(2.0 * M_PI * hz * i / FS), SYNTH_SVF_LP);
        if (i > 24000u && fabs(y) > peak) {
            peak = fabs(y);
        }
    }
    return db(peak);
}

static double ladder_gain(float cutoff, float res, double hz, double amp) {
    synth_ladder_t f;
    memset(&f, 0, sizeof(f));
    synth_ladder_set(&f, cutoff, res);
    double peak = 0.0;
    for (uint32_t i = 0; i < 48000u; i++) {
        float y = synth_ladder_tick(&f, (float)(amp * sin(2.0 * M_PI * hz * i / FS)));
        if (i > 24000u && fabs(y) > peak) {
            peak = fabs(y);
        }
    }
    return db(peak / amp);
}

static void test_filters(void) {
    const float butterworth = (2.0f - 1.41421356f) / 1.96f;
    double at_fc = svf_gain(1000.0f, butterworth, 1000.0);
    double oct2 = svf_gain(1000.0f, butterworth, 4000.0);
    double high = svf_gain(12000.0f, butterworth, 12000.0);
    CHECK(fabs(at_fc + 3.01) < 0.2, "SVF at cutoff %.2f dB, want -3", at_fc);
    CHECK(oct2 < -22.0 && oct2 > -26.0, "SVF two octaves up %.1f dB, want ~-24", oct2);
    CHECK(fabs(high + 3.01) < 0.3, "SVF at 12 kHz cutoff %.2f dB: the warp isn't exact", high);

    double pass = ladder_gain(1000.0f, 0.0f, 100.0, 0.1);
    double stop = ladder_gain(1000.0f, 0.0f, 4000.0, 0.1);
    CHECK(fabs(pass) < 0.5, "ladder passband %.2f dB", pass);
    CHECK(stop < -44.0, "ladder two octaves up %.1f dB, want ~-48", stop);

    /* Full resonance rings on its own and stays bounded. */
    synth_ladder_t f;
    memset(&f, 0, sizeof(f));
    synth_ladder_set(&f, 800.0f, 1.0f);
    float peak = 0.0f;
    bool finite = true;
    for (uint32_t i = 0; i < 96000u; i++) {
        float y = synth_ladder_tick(&f, i == 0u ? 0.5f : 0.0f);
        finite = finite && isfinite(y);
        if (i > 48000u && fabsf(y) > peak) {
            peak = fabsf(y);
        }
    }
    CHECK(finite && peak > 0.05f && peak < 2.0f, "self-oscillation peak %.3f", peak);
    /* Driven hard at full resonance: limited, not exploding. */
    double loud = ladder_gain(300.0f, 1.0f, 300.0, 4.0);
    CHECK(loud < 6.0, "ladder driven at resonance %.1f dB", loud);
}

/* ---- envelope ---------------------------------------------------------------- */

static void test_envelope(void) {
    synth_adsr_t p = {10.0f, 100.0f, 0.0f, 200.0f, 0.0f};
    synth_env_t e;
    memset(&e, 0, sizeof(e));
    synth_env_start(&e, &p, true);
    uint32_t steps = 0;
    while (e.stage == SYNTH_ENV_ATTACK && steps < 10000u) {
        synth_env_step(&e);
        steps++;
    }
    double attack_ms = steps * (double)SYNTH_CTRL * 1000.0 / FS;
    CHECK(fabs(attack_ms - 10.0) < 0.5, "attack took %.2f ms, want 10", attack_ms);
    steps = 0;
    while (e.value > 0.001f && steps < 100000u) {
        synth_env_step(&e);
        steps++;
    }
    double decay_ms = steps * (double)SYNTH_CTRL * 1000.0 / FS;
    CHECK(fabs(decay_ms - 100.0) < 5.0, "decay to -60 dB took %.1f ms, want 100", decay_ms);

    /* A hold keeps the top that long before the decay starts. */
    synth_adsr_t h = {10.0f, 100.0f, 0.0f, 200.0f, 25.0f};
    memset(&e, 0, sizeof(e));
    synth_env_start(&e, &h, true);
    steps = 0;
    while (e.stage != SYNTH_ENV_DECAY && steps < 10000u) {
        synth_env_step(&e);
        steps++;
    }
    double top_ms = steps * (double)SYNTH_CTRL * 1000.0 / FS;
    CHECK(fabs(top_ms - 35.0) < 0.6 && e.value == 1.0f, "attack and hold took %.2f ms, want 35", top_ms);
}

/* ---- the factory sounds through the engine -------------------------------- */

static int32_t s_out[2u * 48000u];

static double out_peak(uint32_t frames, bool *finite) {
    double peak = 0.0;
    for (uint32_t i = 0; i < 2u * frames; i++) {
        double v = fabs((double)s_out[i] / 2147483648.0);
        peak = v > peak ? v : peak;
    }
    *finite = peak <= 1.0;
    return peak;
}

static double out_rms(uint32_t frames) {
    double sum = 0.0;
    for (uint32_t i = 0; i < 2u * frames; i++) {
        double v = (double)s_out[i] / 2147483648.0;
        sum += v * v;
    }
    return sqrt(sum / (2.0 * frames));
}

/* High-band share: energy of the first difference against the signal's. */
static double brightness(uint32_t frames) {
    double e = 0.0, d = 0.0;
    for (uint32_t i = 1; i < frames; i++) {
        double a = (double)s_out[2u * i], b = (double)s_out[2u * (i - 1u)];
        e += a * a;
        d += (a - b) * (a - b);
    }
    return e > 0.0 ? d / e : 0.0;
}

static void test_patches(void) {
    static tiles_sound_t snd;
    for (uint8_t p = 0; p < TILES_PRESET_SLOTS; p++) {
        if (!tiles_preset_get(p, &snd)) {
            continue; /* an empty slot */
        }
        if (snd.patch.engine == SYNTH_ENGINE_GRAIN && snd.grain.source == TILES_GRAIN_SRC_TAPE) {
            continue; /* plays a drum slot: test_grain.c loads one */
        }
        tiles_audio_engine_init(48u, 150u, NULL);
        /* The other tracks on a classic sound: every bank slot this one's. */
        for (uint8_t t = 0; t < 4u; t++) {
            tiles_audio_engine_set_patch(t, t == 1u ? p : 1u);
        }
        /* A chord on three MPE channels (track 2), pressure and slide rising. */
        for (uint8_t i = 0; i < 3u; i++) {
            tiles_audio_engine_midi((uint8_t)(0x91u + i), (uint8_t)(48u + 4u * i), 100);
        }
        double peak = 0.0, level = 0.0;
        bool ok = true;
        for (uint32_t step = 0; step < 15u; step++) {
            for (uint8_t i = 0; i < 3u; i++) {
                tiles_audio_engine_midi((uint8_t)(0xD1u + i), (uint8_t)(step * 8u), 0);
                tiles_audio_engine_midi((uint8_t)(0xB1u + i), 74u, (uint8_t)(step * 8u));
            }
            tiles_audio_engine_render(s_out, 4800u);
            bool finite;
            double pk = out_peak(4800u, &finite);
            ok = ok && finite;
            peak = pk > peak ? pk : peak;
            double rr = out_rms(4800u);
            level = rr > level ? rr : level;
        }
        for (uint8_t i = 0; i < 3u; i++) {
            tiles_audio_engine_midi((uint8_t)(0x81u + i), (uint8_t)(48u + 4u * i), 0);
        }
        /* Tails fade to -100 dB before the effects sleep: a glass string leaned on, a little over 7 s. */
        for (uint32_t step = 0; step < 9u; step++) {
            tiles_audio_engine_render(s_out, 48000u);
        }
        const char *name = snd.name;
        CHECK(ok, "%s: output out of range", name);
        CHECK(level > 0.01, "%s: too quiet (%.4f RMS)", name, level);
        CHECK(peak < 0.99, "%s: hits the ceiling (peak %.3f)", name, peak);
        CHECK(tiles_audio_engine_active_voices() == 0u && out_rms(48000u) == 0.0, "%s: still sounding after release",
              name);
        printf("  %-7s peak %.2f, loudest 0.1 s %.3f RMS\n", name, peak, level);
    }
}

static uint8_t patch_named(const char *name) {
    for (uint8_t p = 0; p < TILES_PRESET_SLOTS; p++) {
        char n[TILES_PRESET_NAME_MAX + 1u];
        tiles_preset_name(p, n);
        if (strcmp(n, name) == 0) {
            return p;
        }
    }
    return 0u;
}

static void test_expression(void) {
    /* Pressure opens the sound. */
    tiles_audio_engine_init(48u, 150u, NULL);
    tiles_audio_engine_set_patch(1u, patch_named("pluck"));
    tiles_audio_engine_midi(0x91u, 60u, 100u);
    tiles_audio_engine_render(s_out, 48000u);
    tiles_audio_engine_render(s_out, 9600u);
    double soft = brightness(9600u);
    tiles_audio_engine_midi(0xD1u, 127u, 0u);
    tiles_audio_engine_render(s_out, 9600u);
    tiles_audio_engine_render(s_out, 9600u);
    double hard = brightness(9600u);
    CHECK(hard > soft * 1.5, "pressure didn't brighten haze (%.4f -> %.4f)", soft, hard);

    /* Mono legato: one voice, back to the held note, then off. */
    tiles_audio_engine_init(48u, 150u, NULL);
    tiles_audio_engine_set_patch(0u, patch_named("acid"));
    tiles_audio_engine_midi(0x9Fu, 36u, 100u); /* lane 1 */
    tiles_audio_engine_render(s_out, 4800u);
    tiles_audio_engine_midi(0x9Fu, 43u, 100u);
    tiles_audio_engine_render(s_out, 4800u);
    CHECK(tiles_audio_engine_track_voices(0u) == 1u, "acid played %u voices, want 1",
          tiles_audio_engine_track_voices(0u));
    tiles_audio_engine_midi(0x8Fu, 43u, 0u);
    tiles_audio_engine_render(s_out, 4800u);
    CHECK(tiles_audio_engine_track_voices(0u) == 1u, "acid stopped with a note still held");
    tiles_audio_engine_midi(0x8Fu, 36u, 0u);
    tiles_audio_engine_render(s_out, 48000u);
    CHECK(tiles_audio_engine_track_voices(0u) == 0u, "acid kept sounding");
}

/* ---- the voice's extras: sub, noise, the second LFO, wide unison ---- */

static float s_xl[48000], s_xr[48000];
static float s_press; /* voice_run's pressure */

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

static void voice_run(const synth_patch_t *p, float note, uint32_t n) {
    static synth_voice_t v;
    synth_input_t in = {note, 0.8f, s_press, 0.0f, 0.0f, 0.0f, 0.0f};
    memset(&v, 0, sizeof(v));
    synth_voice_start(&v, p, NULL, &in, 99u, false);
    memset(s_xl, 0, n * sizeof(float));
    memset(s_xr, 0, n * sizeof(float));
    for (uint32_t i = 0; i < n; i += 16u) {
        synth_voice_render(&v, &s_ctx, &in, &s_xl[i], &s_xr[i], 16u);
    }
}

static double goertzel(const float *x, uint32_t n, double f) {
    double k = 2.0 * cos(2.0 * M_PI * f / FS), s1 = 0, s2 = 0;
    for (uint32_t i = 0; i < n; i++) {
        double s0 = x[i] + k * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return sqrt(s1 * s1 + s2 * s2 - k * s1 * s2) / n;
}

static void test_extras(void) {
    /* A synced LFO of next to no beats (a damaged sound): its rate is held,
     * the pitch stays a number. */
    synth_patch_t t = plain();
    t.lfo.synced = t.lfo2.synced = true;
    t.lfo.rate = t.lfo2.rate = 1e-44f;
    t.vibrato_cents = t.lfo2_cents = 5.0f;
    voice_run(&t, 69.0f, 9600u);
    CHECK(goertzel(&s_xl[4800], 4800u, 440.0) > 0.01, "an LFO of no beats lost the pitch");

    /* A sine at A4 with a sine sub: 220 Hz appears, as loud as the wave. */
    synth_patch_t p = plain();
    voice_run(&p, 69.0f, 24000u);
    double a440 = goertzel(&s_xl[4800], 19200u, 440.0), a220 = goertzel(&s_xl[4800], 19200u, 220.0);
    p.sub = 1.0f;
    voice_run(&p, 69.0f, 24000u);
    double b220 = goertzel(&s_xl[4800], 19200u, 220.0);
    CHECK(a220 < 0.01 * a440 && b220 > 0.5 * a440 && b220 < 2.0 * a440, "sub: 220 Hz %.4f -> %.4f (wave %.4f)", a220,
          b220, a440);

    /* Noise: the high band fills in. */
    p = plain();
    voice_run(&p, 45.0f, 24000u);
    double quiet = goertzel(&s_xl[4800], 19200u, 9000.0);
    p.noise = 0.5f;
    voice_run(&p, 45.0f, 24000u);
    double loud = goertzel(&s_xl[4800], 19200u, 9000.0);
    CHECK(loud > 20.0 * quiet, "noise at 9 kHz %.6f -> %.6f", quiet, loud);

    /* The second LFO's tremolo: 10 ms levels swing. */
    p = plain();
    p.lfo2 = (synth_lfo_cfg_t){SYNTH_LFO_SINE, false, 4.0f, true, 0.0f};
    p.lfo2_level = 1.0f;
    voice_run(&p, 60.0f, 48000u);
    double lo = 1e9, hi = 0.0;
    for (uint32_t w = 10u; w < 100u; w++) {
        double e = 0.0;
        for (uint32_t i = 0; i < 480u; i++) {
            e += s_xl[w * 480u + i] * s_xl[w * 480u + i];
        }
        lo = e < lo ? e : lo;
        hi = e > hi ? e : hi;
    }
    CHECK(hi > 20.0 * lo, "tremolo: 10 ms energy %.5f .. %.5f", lo, hi);

    /* Seven saws, wide and mono: in range, at the pitch. */
    for (int wide = 0; wide < 2; wide++) {
        p = plain();
        p.wave = 3.0f / 7.0f;
        p.unison = 7;
        p.detune_cents = 25.0f;
        p.width = wide ? 1.0f : 0.0f;
        voice_run(&p, 57.0f, 24000u);
        float peak = 0.0f;
        bool finite = true;
        for (uint32_t i = 0; i < 24000u; i++) {
            finite = finite && isfinite(s_xl[i]) && isfinite(s_xr[i]);
            peak = fabsf(s_xl[i]) > peak ? fabsf(s_xl[i]) : peak;
        }
        /* The copies beat: the fundamental's band (+-25 cents) against the
         * band a semitone up. */
        double f0 = 0.0, off = 0.0;
        for (double f = 214.0; f <= 226.0; f += 1.0) {
            f0 += pow(goertzel(&s_xl[4800], 19200u, f), 2.0);
            off += pow(goertzel(&s_xl[4800], 19200u, f + 18.0), 2.0);
        }
        CHECK(finite && peak > 0.05f && peak < 2.0f, "7 saws (%s): peak %.3f", wide ? "wide" : "mono", (double)peak);
        CHECK(f0 > 3.0 * off, "7 saws (%s): fundamental band %.6f, a semitone up %.6f", wide ? "wide" : "mono", f0, off);
    }
    printf("  extras: sub at half the pitch, noise, tremolo, 7 saws wide and mono\n");
}

/* Oscillator B: its pitch, the mix and what moves it, its copies. */
static void test_osc_b(void) {
    /* Sines: A at A4, B an octave up. */
    synth_patch_t p = plain();
    voice_run(&p, 69.0f, 24000u);
    double a_alone = goertzel(&s_xl[4800], 19200u, 440.0);
    p.b_bank = TILES_WT_BANK_CLASSIC;
    p.b_semis = 12.0f;
    p.mix = 1.0f;
    voice_run(&p, 69.0f, 24000u);
    double a = goertzel(&s_xl[4800], 19200u, 440.0), b = goertzel(&s_xl[4800], 19200u, 880.0);
    CHECK(a < 0.01 * a_alone && b > 0.8 * a_alone && b < 1.25 * a_alone, "B alone: 440 %.4f, 880 %.4f (A alone %.4f)",
          a, b, a_alone);

    p.mix = 0.5f;
    voice_run(&p, 69.0f, 24000u);
    a = goertzel(&s_xl[4800], 19200u, 440.0);
    b = goertzel(&s_xl[4800], 19200u, 880.0);
    CHECK(fabs(db(a / b)) < 0.5 && a > 0.6 * a_alone && a < 0.9 * a_alone, "mix 0.5: 440 %.4f, 880 %.4f", a, b);

    /* Pressure brings B in from nothing; untouched, A plays alone. */
    p.mix = 0.0f;
    p.mix_pressure = 1.0f;
    s_press = 0.0f;
    voice_run(&p, 69.0f, 24000u);
    a = goertzel(&s_xl[4800], 19200u, 440.0);
    b = goertzel(&s_xl[4800], 19200u, 880.0);
    CHECK(b < 0.01 * a && fabs(db(a / a_alone)) < 0.1, "mix by pressure, none: 440 %.4f, 880 %.4f", a, b);
    s_press = 1.0f;
    voice_run(&p, 69.0f, 24000u);
    a = goertzel(&s_xl[4800], 19200u, 440.0);
    b = goertzel(&s_xl[4800], 19200u, 880.0);
    s_press = 0.0f;
    CHECK(a < 0.01 * b && b > 0.8 * a_alone, "mix by pressure, full: 440 %.4f, 880 %.4f", a, b);

    /* B follows A's wave: a saw's place moved by pressure reaches B (its
     * second harmonic, A's pitch, from nothing). */
    p = plain();
    p.b_bank = TILES_WT_BANK_CLASSIC;
    p.mix = 1.0f;
    p.wave_pressure = 2.0f / 7.0f; /* sine to saw */
    p.b_follow = 1.0f;
    voice_run(&p, 57.0f, 24000u);
    double still = goertzel(&s_xl[4800], 19200u, 440.0);
    s_press = 1.0f;
    voice_run(&p, 57.0f, 24000u);
    double moved = goertzel(&s_xl[4800], 19200u, 440.0);
    s_press = 0.0f;
    CHECK(moved > 20.0 * still, "B follows A's wave: 2nd harmonic %.5f -> %.5f", still, moved);

    /* Three wide copies of B over a 5-copy A, a fifth up, another bank:
     * stereo, in range, both pitches there. */
    p = plain();
    p.unison = 5;
    p.detune_cents = 15.0f;
    p.width = 1.0f;
    p.wave = 2.0f / 7.0f;
    p.b_bank = TILES_WT_BANK_GLASS;
    p.b_unison = 3;
    p.b_detune_cents = 10.0f;
    p.b_semis = 7.0f;
    p.mix = 0.5f;
    voice_run(&p, 57.0f, 24000u);
    float peak = 0.0f;
    bool finite = true, wide = false;
    for (uint32_t i = 0; i < 24000u; i++) {
        finite = finite && isfinite(s_xl[i]) && isfinite(s_xr[i]);
        peak = fabsf(s_xl[i]) > peak ? fabsf(s_xl[i]) : peak;
        wide = wide || fabsf(s_xl[i] - s_xr[i]) > 0.01f;
    }
    double root = goertzel(&s_xl[4800], 19200u, 220.0), fifth = goertzel(&s_xl[4800], 19200u, 220.0 * 1.4983);
    CHECK(finite && wide && peak > 0.05f && peak < 2.0f, "5 + 3 copies: peak %.3f, wide %d", (double)peak, wide);
    CHECK(root > 0.002 && fifth > 0.002, "5 + 3 copies: root %.4f, fifth %.4f", root, fifth);
    printf("  oscillator B: its pitch, the mix and pressure on it, following A, wide copies\n");
}

/* A's forms: a pulse's and a sync's harmonics against theory, and nothing
 * between them (aliases). A5, on a bin of the window. */
#define FORM_N 9600u
#define FORM_BIN 177u /* 885 Hz */
static float form_note(void) {
    return (float)(69.0 + 12.0 * log2((double)FORM_BIN * FS / FORM_N / 440.0));
}

/* The loudest thing off the harmonics, against h1 (the plain saw's
 * fundamental: a sync's own can vanish): the filter wide open, the level
 * low (its saturation makes harmonics of its own). */
static double form_floor(double h1) {
    double worst = 0.0;
    for (uint32_t k = 20u; k < 4600u; k += 3u) {
        uint32_t off = k % FORM_BIN;
        if (off > 6u && off < FORM_BIN - 6u) {
            double a = goertzel(&s_xl[9600], FORM_N, (double)k * FS / FORM_N);
            worst = a > worst ? a : worst;
        }
    }
    return db(worst / h1);
}

/* Harmonic h of A's form over a plain saw's. */
static double form_theory(const synth_patch_t *p, uint32_t h) {
    double re = 0.0, im = 0.0;
    if (p->sync > 0) {
        double r = pow(2.0, SYNTH_OF_STEPS(p->sync) / 12.0);
        for (uint32_t k = 1u; (double)k < r + 1.0; k++) {
            double g = r - k + 1.0 < 1.0 ? r - k + 1.0 : 1.0, at = (double)k / r < 1.0 ? (double)k / r : 1.0;
            re += g * cos(2.0 * M_PI * h * at);
            im -= g * sin(2.0 * M_PI * h * at);
        }
    } else {
        re = 1.0 - cos(2.0 * M_PI * h * SYNTH_OF_SHARE(p->pulse));
        im = -sin(2.0 * M_PI * h * SYNTH_OF_SHARE(p->pulse));
    }
    return sqrt(re * re + im * im);
}

static void test_forms(void) {
    const float note = form_note();
    synth_patch_t p = plain();
    p.wave = 3.0f / 7.0f;
    p.level = 0.05f;
    p.lfo = (synth_lfo_cfg_t){SYNTH_LFO_SINE, false, 1.0f, true, 0.0f};
    voice_run(&p, note, 19200u);
    double saw[12], saw_floor, worst_shape = 0.0, worst_floor = -200.0;
    for (uint32_t h = 1u; h < 12u; h++) {
        saw[h] = goertzel(&s_xl[9600], FORM_N, (double)(FORM_BIN * h) * FS / FORM_N);
    }
    saw_floor = form_floor(saw[1]);
    static const float k_pulse[] = {0.5f, 0.3f, 0.1f}, k_sync[] = {0.5f, 7.0f, 15.0f, 24.0f, 31.0f};
    for (uint32_t i = 0; i < 8u; i++) {
        synth_patch_t q = p;
        q.pulse = i < 3u ? SYNTH_SHARE(k_pulse[i]) : 0;
        q.sync = i < 3u ? 0 : SYNTH_STEPS(k_sync[i - 3u]);
        voice_run(&q, note, 19200u);
        for (uint32_t h = 1u; h < 12u; h++) {
            double got = goertzel(&s_xl[9600], FORM_N, (double)(FORM_BIN * h) * FS / FORM_N) / saw[h];
            double off = fabs(got - form_theory(&q, h));
            worst_shape = off > worst_shape ? off : worst_shape;
            CHECK(off < 0.02, "form %u: harmonic %u is %.3f of the saw's, want %.3f", i, h, got, form_theory(&q, h));
        }
        double f = form_floor(saw[1]);
        worst_floor = f > worst_floor ? f : worst_floor;
        CHECK(f < -60.0, "form %u: %.1f dB between its harmonics (the saw's %.1f)", i, f, saw_floor);
    }

    /* Continuous where another cycle of A starts to fit: an octave (a
     * ratio of 2) on, either side of 3 as far as the envelope reaches. */
    static float before[4800];
    synth_patch_t q = p;
    q.phase_reset = true;
    q.sync = SYNTH_STEPS(12.0f);
    q.sync_pressure = SYNTH_STEPS(7.25f);
    s_press = (12.0f * log2f(2.9999f) - 12.0f) / 7.25f;
    voice_run(&q, note, 4800u);
    memcpy(before, s_xl, sizeof(before));
    s_press = (12.0f * log2f(3.0001f) - 12.0f) / 7.25f;
    voice_run(&q, note, 4800u);
    s_press = 0.0f;
    double step = 0.0, peak = 0.0;
    for (uint32_t i = 0; i < 4800u; i++) {
        step = fmax(step, fabs((double)(s_xl[i] - before[i])));
        peak = fmax(peak, fabs((double)before[i]));
    }
    CHECK(step < 0.01 * peak, "sync across 3: %.5f of %.5f", step, peak);

    /* Unison pulses beside a wide B, swept by all that moves them; and sync
     * leaned on: in range. */
    for (uint32_t i = 0; i < 2u; i++) {
        q = p;
        q.level = 1.0f;
        q.width = 1.0f;
        q.unison = 3;
        q.detune_cents = 12.0f;
        q.b_bank = TILES_WT_BANK_CLASSIC;
        q.b_wave = 3.0f / 7.0f;
        q.b_unison = 2;
        q.b_detune_cents = 9.0f;
        q.mix = 0.5f;
        q.loose = SYNTH_SHARE(1.0f);
        q.drift_cents = 10.0f;
        q.pitch_env_semis = 2.0f;
        q.pitch_env_ms = 60.0f;
        q.pitch_env_a = true;
        q.pulse = i == 0u ? SYNTH_SHARE(0.5f) : 0;
        q.pulse_lfo = SYNTH_SHARE(0.6f);
        q.sync = i == 0u ? 0 : SYNTH_STEPS(4.0f);
        q.sync_pressure = SYNTH_STEPS(31.0f);
        s_press = 1.0f;
        voice_run(&q, 57.0f, 48000u);
        s_press = 0.0f;
        float top = 0.0f;
        bool finite = true, wide = false;
        for (uint32_t n = 0; n < 48000u; n++) {
            finite = finite && isfinite(s_xl[n]) && isfinite(s_xr[n]);
            top = fabsf(s_xl[n]) > top ? fabsf(s_xl[n]) : top;
            wide = wide || fabsf(s_xl[n] - s_xr[n]) > 0.01f;
        }
        CHECK(finite && wide && top > 0.05f && top < 2.5f, "%s with everything: peak %.3f, wide %d",
              i == 0u ? "pulse" : "sync", (double)top, wide);
    }

    /* Loose voices differ, tight ones hardly; the envelope moves A alone. */
    q = plain();
    q.b_bank = TILES_WT_BANK_CLASSIC;
    q.b_semis = 12.0f;
    q.mix = 0.5f;
    q.pitch_env_semis = 3.0f;
    q.pitch_env_ms = 10000.0f;
    q.pitch_env_a = true;
    voice_run(&q, 69.0f, 9600u);
    double b_still = goertzel(&s_xl[4800], 4800u, 880.0), a_gone = goertzel(&s_xl[4800], 4800u, 440.0);
    CHECK(b_still > 20.0 * a_gone, "a blip on A alone: 880 Hz %.4f, 440 Hz %.4f", b_still, a_gone);
    printf("  forms: pulse and sync within %.3f of theory, %.0f dB between harmonics (a saw %.0f)\n", worst_shape,
           worst_floor, saw_floor);
}

/* The envelope on the shapers and resonance, and the high-pass. */
static void test_shaping(void) {
    /* The high-pass: a low sine goes, a high one stays. */
    synth_patch_t p = plain();
    voice_run(&p, 33.0f, 24000u);
    double low_open = goertzel(&s_xl[4800], 19200u, 55.0);
    voice_run(&p, 81.0f, 24000u);
    double high_open = goertzel(&s_xl[4800], 19200u, 880.0);
    p.hp_hz = 400.0f;
    voice_run(&p, 33.0f, 24000u);
    double low_hp = goertzel(&s_xl[4800], 19200u, 55.0);
    voice_run(&p, 81.0f, 24000u);
    double high_hp = goertzel(&s_xl[4800], 19200u, 880.0);
    CHECK(low_hp < 0.05 * low_open, "high-pass at 400 Hz: 55 Hz %.4f -> %.4f", low_open, low_hp);
    CHECK(high_hp > 0.7 * high_open, "high-pass at 400 Hz: 880 Hz %.4f -> %.4f", high_open, high_hp);
    /* Following the filter's key tracking, it climbs past 880 Hz on A5. */
    p.key_track = 1.0f;
    p.hp_follow = 1.0f;
    voice_run(&p, 81.0f, 24000u);
    double high_follow = goertzel(&s_xl[4800], 19200u, 880.0);
    CHECK(high_follow < 0.5 * high_hp, "high-pass following: 880 Hz %.4f -> %.4f", high_hp, high_follow);

    /* The band-pass's body: a low note comes back under it. */
    p = plain();
    p.filter = SYNTH_FILTER_BP12;
    p.cutoff_hz = 1000.0f;
    p.resonance = 0.5f;
    voice_run(&p, 33.0f, 24000u);
    double bare = goertzel(&s_xl[4800], 19200u, 55.0);
    p.body = 1.0f;
    voice_run(&p, 33.0f, 24000u);
    double bodied = goertzel(&s_xl[4800], 19200u, 55.0);
    CHECK(bodied > 0.7 * low_open && bare < 0.2 * low_open, "band-pass body: 55 Hz %.4f bare, %.4f with body (%.4f open)",
          bare, bodied, low_open);

    /* The envelope on the drive: the start is driven (a sine's third
     * harmonic), the sustain clean. */
    p = plain();
    p.mod = (synth_adsr_t){1.0f, 60.0f, 0.0f, 100.0f, 0.0f};
    p.drive_env = 6.0f;
    voice_run(&p, 57.0f, 24000u);
    double early = goertzel(&s_xl[240], 960u, 660.0) / goertzel(&s_xl[240], 960u, 220.0);
    double late = goertzel(&s_xl[19200], 960u, 660.0) / goertzel(&s_xl[19200], 960u, 220.0);
    CHECK(early > 3.0 * late, "drive envelope: third harmonic %.4f early, %.4f late", early, late);

    /* Everything moving at once stays in range. */
    p = plain();
    p.wave = 3.0f / 7.0f;
    p.filter = SYNTH_FILTER_LADDER24;
    p.cutoff_hz = 300.0f;
    p.env_oct = 3.0f;
    p.mod = (synth_adsr_t){20.0f, 200.0f, 0.2f, 100.0f, 0.0f};
    p.drive_env = 4.0f;
    p.fold_env = 0.6f;
    p.res_env = 0.8f;
    p.hp_hz = 200.0f;
    p.hp_resonance = 0.6f;
    p.hp_follow = 0.5f;
    p.unison = 2;
    p.detune_cents = 8.0f;
    p.width = 0.5f;
    voice_run(&p, 45.0f, 24000u);
    bool finite = true;
    float peak = 0.0f;
    for (uint32_t i = 0; i < 24000u; i++) {
        finite = finite && isfinite(s_xl[i]) && isfinite(s_xr[i]);
        peak = fabsf(s_xl[i]) > peak ? fabsf(s_xl[i]) : peak;
    }
    CHECK(finite && peak > 0.05f && peak < 2.0f, "all shaping at once: peak %.3f", (double)peak);

    /* Macro 1: pressure drives a sine (its third harmonic) and rings a
     * saw's filter (the harmonic at the cutoff). */
    p = plain();
    p.pressure_drive = 6.0f;
    voice_run(&p, 57.0f, 24000u);
    double plain_h3 = goertzel(&s_xl[4800], 9600u, 660.0) / goertzel(&s_xl[4800], 9600u, 220.0);
    s_press = 0.85f;
    voice_run(&p, 57.0f, 24000u);
    double pressed_h3 = goertzel(&s_xl[4800], 9600u, 660.0) / goertzel(&s_xl[4800], 9600u, 220.0);
    s_press = 0.0f;
    CHECK(pressed_h3 > 3.0 * plain_h3 + 1e-3, "pressure to drive: third harmonic %.4f -> %.4f", plain_h3, pressed_h3);
    p = plain();
    p.wave = 3.0f / 7.0f;
    p.cutoff_hz = 990.0f;
    p.pressure_res = 0.9f;
    voice_run(&p, 45.0f, 24000u);
    double plain_ring = goertzel(&s_xl[4800], 9600u, 990.0) / goertzel(&s_xl[4800], 9600u, 110.0);
    s_press = 0.85f;
    voice_run(&p, 45.0f, 24000u);
    double pressed_ring = goertzel(&s_xl[4800], 9600u, 990.0) / goertzel(&s_xl[4800], 9600u, 110.0);
    s_press = 0.0f;
    CHECK(pressed_ring > 2.0 * plain_ring, "pressure to resonance: 990 Hz %.4f -> %.4f", plain_ring, pressed_ring);
    printf("  shaping: high-pass (fixed, following), band-pass body, envelope on the drive, all at once;"
           " pressure drives x%.1f, rings x%.1f\n", pressed_h3 / (plain_h3 + 1e-9), pressed_ring / plain_ring);
}

int main(void) {
    build_banks();
    test_extras();
    test_osc_b();
    test_forms();
    test_shaping();
    test_levels();
    test_aliasing();
    test_filters();
    test_envelope();
    test_patches();
    test_expression();
    if (s_failures != 0) {
        printf("test_synth: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_synth: ok\n");
    return 0;
}
