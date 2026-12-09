/* The factory sounds' MPE rule (docs/architecture/factory-presets.md,
 * "Expression"): a held note pressed (0 -> 0.85) is louder and brighter,
 * slid (CC74 0 -> 1) changes its tone with its level near the same, and
 * bends. Level over the whole note; brightness (the spectral centroid)
 * over 300 ms from its loudest moment, as the calibration measured it.
 * Percussive hits whose tone a held pressure can't reach are named below.
 * And the strike: a hard one (127 against 32) starts brighter or sooner. */
#include "audio_engine.h"
#include "presets.h"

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

#define FS 48000u
#define BLOCK 240u
#define CH 0x0Eu
#define FRAMES (FS * 6u / 5u)
#define WIN (FS * 3u / 10u)

/* Short hits: pressure brings their level, not their tone. */
static const char *const k_tone_exempt[] = {"stab", "arp", "roll", "slam", "cathedral", "anvil", "glitch",
                                            "dub", "ember", "doom", "zip"};

/* The strike sets only the level of pure tones, of sounds whose filter
 * is already open, and of hits whose envelope sets their tone; the bowed
 * strings' strike plucks (test_bowed.c). */
static const char *const k_strike_exempt[] = {"sub",   "rumble", "glass", "pure",  "pound",    "organ", "screech",
                                              "keys",  "snarl",  "drop",  "void",  "spark",    "musicbox", "thump",
                                              "chug",  "roll",   "slam",  "ping",  "dread",    "glitch", "gong",
                                              "bass",  "cello",  "violin"};

static bool named(const char *name, const char *const *list, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (strcmp(name, list[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool exempt(const char *name) {
    return named(name, k_tone_exempt, sizeof(k_tone_exempt) / sizeof(k_tone_exempt[0]));
}

static float s_x[FRAMES];

static void play(uint8_t slot, uint8_t note, float pressure, float slide, int bend_semis) {
    static int32_t b[2u * BLOCK];
    tiles_audio_engine_init(48u, 230u, NULL);
    tiles_audio_engine_set_tempo(120.0f);
    tiles_audio_engine_set_patch(1u, slot);
    tiles_audio_engine_midi(0xB0u | CH, 74u, (uint8_t)(slide * 127.0f + 0.5f));
    tiles_audio_engine_midi(0xD0u | CH, (uint8_t)(pressure * 127.0f + 0.5f), 0u);
    if (bend_semis != 0) {
        uint16_t v = (uint16_t)(8192 + 8192 * bend_semis / 48);
        tiles_audio_engine_midi(0xE0u | CH, v & 0x7Fu, (uint8_t)(v >> 7));
    }
    tiles_audio_engine_midi(0x90u | CH, note, 100u);
    for (uint32_t n = 0; n + BLOCK <= FRAMES; n += BLOCK) {
        tiles_audio_engine_render(b, BLOCK);
        for (uint32_t i = 0; i < BLOCK; i++) {
            s_x[n + i] = 0.5f * (float)((b[2u * i] >> 16) + (b[2u * i + 1u] >> 16)) / 32768.0f;
        }
    }
}

/* The loudest 50 ms (in steps of 25), the window starting there. */
static uint32_t loudest(void) {
    const uint32_t w = FS / 20u;
    double best = -1.0;
    uint32_t at = 0;
    for (uint32_t a = 0; a + w <= FRAMES; a += w / 2u) {
        double e = 0.0;
        for (uint32_t i = a; i < a + w; i++) {
            e += (double)s_x[i] * s_x[i];
        }
        if (e > best) {
            best = e;
            at = a;
        }
    }
    return at + WIN > FRAMES ? FRAMES - WIN : at;
}

#define NFFT 16384u
static double s_re[NFFT], s_im[NFFT];

static void fft(void) {
    for (uint32_t i = 1, j = 0; i < NFFT; i++) {
        uint32_t bit = NFFT >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            double t = s_re[i];
            s_re[i] = s_re[j];
            s_re[j] = t;
            t = s_im[i];
            s_im[i] = s_im[j];
            s_im[j] = t;
        }
    }
    for (uint32_t len = 2; len <= NFFT; len <<= 1) {
        double a = -2.0 * 3.14159265358979323846 / (double)len;
        for (uint32_t i = 0; i < NFFT; i += len) {
            for (uint32_t k = 0; k < len / 2u; k++) {
                double wr = cos(a * k), wi = sin(a * k);
                double xr = s_re[i + k + len / 2u] * wr - s_im[i + k + len / 2u] * wi;
                double xi = s_re[i + k + len / 2u] * wi + s_im[i + k + len / 2u] * wr;
                s_re[i + k + len / 2u] = s_re[i + k] - xr;
                s_im[i + k + len / 2u] = s_im[i + k] - xi;
                s_re[i + k] += xr;
                s_im[i + k] += xi;
            }
        }
    }
}

static void measure(uint32_t at, double *rms, double *bright) {
    double e = 0.0;
    memset(s_im, 0, sizeof(s_im));
    for (uint32_t i = 0; i < FRAMES; i++) { /* the whole note: a beating one (gong) averages out */
        e += (double)s_x[i] * s_x[i];
    }
    for (uint32_t i = 0; i < NFFT; i++) {
        double x = i < WIN ? (double)s_x[at + i] : 0.0;
        s_re[i] = i < WIN ? x * (0.5 - 0.5 * cos(2.0 * 3.14159265358979323846 * i / (WIN - 1u))) : 0.0;
    }
    fft();
    double num = 0.0, den = 0.0;
    for (uint32_t k = 0; k <= NFFT / 2u; k++) {
        double m = sqrt(s_re[k] * s_re[k] + s_im[k] * s_im[k]);
        num += m * (double)k * FS / NFFT;
        den += m;
    }
    *rms = sqrt(e / FRAMES);
    *bright = num / (den + 1e-30);
}

/* A strike alone (no pressure): the first 150 ms's brightness, and the
 * time the start takes to half its loudest (a 5 ms follower) in the
 * first second. Full 24 bits: a slow start's first moments are quiet. */
static void strike(uint8_t slot, uint8_t note, uint8_t velocity, double *bright, double *half_ms) {
    static int32_t b[2u * BLOCK];
    tiles_audio_engine_init(48u, 230u, NULL);
    tiles_audio_engine_set_tempo(120.0f);
    tiles_audio_engine_set_patch(1u, slot);
    tiles_audio_engine_midi(0xD0u | CH, 0u, 0u);
    tiles_audio_engine_midi(0x90u | CH, note, velocity);
    for (uint32_t n = 0; n + BLOCK <= FS; n += BLOCK) {
        tiles_audio_engine_render(b, BLOCK);
        for (uint32_t i = 0; i < BLOCK; i++) {
            s_x[n + i] = 0.5f * (float)((b[2u * i] >> 8) + (b[2u * i + 1u] >> 8)) / 8388608.0f;
        }
    }
    const uint32_t w = FS * 15u / 100u;
    memset(s_im, 0, sizeof(s_im));
    for (uint32_t i = 0; i < NFFT; i++) {
        s_re[i] = i < w ? (double)s_x[i] * (0.5 - 0.5 * cos(2.0 * 3.14159265358979323846 * i / (w - 1u))) : 0.0;
    }
    fft();
    double num = 0.0, den = 0.0;
    for (uint32_t k = 0; k <= NFFT / 2u; k++) {
        double m = sqrt(s_re[k] * s_re[k] + s_im[k] * s_im[k]);
        num += m * (double)k * FS / NFFT;
        den += m;
    }
    *bright = num / (den + 1e-30);
    static double env[FS];
    double e = 0.0, peak = 0.0;
    for (uint32_t i = 0; i < FS; i++) {
        double a = fabs((double)s_x[i]);
        e += (a > e ? 0.2 : 0.0005) * (a - e);
        env[i] = e;
        peak = e > peak ? e : peak;
    }
    *half_ms = 0.0;
    for (uint32_t i = 0; i < FS; i++) {
        if (env[i] >= 0.5 * peak) {
            *half_ms = i * 1000.0 / FS;
            break;
        }
    }
}

/* Zero crossings a second over the window: the pitch of a plain tone. */
static double crossings(uint32_t at) {
    uint32_t z = 0;
    for (uint32_t i = at + 1u; i < at + WIN; i++) {
        z += (s_x[i - 1u] < 0.0f) != (s_x[i] < 0.0f) ? 1u : 0u;
    }
    return (double)z * (double)FS / (double)WIN;
}

int main(void) {
    static const uint8_t k_note[4] = {40, 60, 57, 72}; /* each row's register */
    tiles_presets_init(NULL);
    char name[TILES_PRESET_NAME_MAX + 1u];
    unsigned held = 0, brighter = 0, slid = 0, struck = 0;
    for (uint32_t slot = 0; slot < TILES_PRESET_FACTORY_SLOTS; slot++) {
        tiles_preset_name((uint8_t)slot, name);
        if (name[0] == '\0') {
            continue;
        }
        uint8_t note = k_note[(slot % 24u) / 6u];
        play((uint8_t)slot, note, 0.0f, 0.0f, 0);
        uint32_t at = loudest();
        double r0, b0, r1, b1, r2, b2;
        measure(at, &r0, &b0);
        if (r0 < 1e-4) {
            continue; /* silent while held: a one-shot */
        }
        held++;
        play((uint8_t)slot, note, 0.85f, 0.0f, 0);
        measure(at, &r1, &b1);
        play((uint8_t)slot, note, 0.0f, 1.0f, 0);
        measure(at, &r2, &b2);
        double press_db = 20.0 * log10(r1 / r0), slide_db = 20.0 * log10(r2 / r0);
        CHECK(press_db > 2.5 && press_db < 8.0, "%s: pressure %+.1f dB, want +3 to +6.5", name, press_db);
        brighter += b1 / b0 > 1.2 ? 1u : 0u;
        slid += b2 / b0 > 1.2 ? 1u : 0u;
        if (!exempt(name)) {
            CHECK(b1 / b0 > 1.2, "%s: pressure brightness x%.2f, want brighter", name, b1 / b0);
            CHECK(b2 / b0 > 1.2 && fabs(slide_db) < 3.0, "%s: slide x%.2f at %+.1f dB, want a tone change at its level",
                  name, b2 / b0, slide_db);
        }
        double sb0, sa0, sb1, sa1;
        strike((uint8_t)slot, note, 32u, &sb0, &sa0);
        strike((uint8_t)slot, note, 127u, &sb1, &sa1);
        bool answers = sb1 / sb0 > 1.08 || (sa0 > 10.0 && sa1 < 0.8 * sa0);
        struck += answers ? 1u : 0u;
        if (!named(name, k_strike_exempt, sizeof(k_strike_exempt) / sizeof(k_strike_exempt[0]))) {
            CHECK(answers, "%s: a hard strike x%.2f bright, %.0f -> %.0f ms to half, want brighter or sooner", name,
                  sb1 / sb0, sa0, sa1);
        }
    }
    /* Bend: a plain tone's pitch follows two semitones up. */
    tiles_preset_name(3u, name); /* sub: a sine */
    play(3u, 40u, 0.0f, 0.0f, 0);
    double f0 = crossings(FS / 2u);
    play(3u, 40u, 0.0f, 0.0f, 2);
    double f1 = crossings(FS / 2u);
    double cents = 1200.0 * log2(f1 / f0);
    CHECK(fabs(cents - 200.0) < 15.0, "%s bent %.0f cents, want 200", name, cents);
    printf("  mpe: %u held sounds louder with pressure, %u brighter, %u change tone with slide, %u start brighter or "
           "sooner struck hard; a bend of 2 semitones %.0f cents\n",
           held, brighter, slid, struck, cents);
    if (s_failures != 0) {
        printf("test_mpe: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_mpe: ok\n");
    return 0;
}
