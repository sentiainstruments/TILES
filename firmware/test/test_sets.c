/* The factory sets (factory_presets.c): a column's four sounds play
 * together, one a track. Each is loaded on the four tracks and played as a
 * song would: a bass note, a four-note chord, a lead note and a three-note
 * chord held at once. Its wavetables (layers' too) fit the slots, every
 * note sounds, none is shed, and no role is buried: each sound alone is
 * within reach of the others' loudness. Then every set is loaded over every
 * other as shift + a pad does (sound_menu.c): track by track, a track whose
 * wavetable has no room yet trying again as the others switch. */
#include "audio_engine.h"
#include "midi_channels.h"
#include "factory_slots.h"
#include "presets.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PAGES 4u
#define SETS 4u
#define RATE 48000u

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

static const uint8_t k_ch[4] = {TILES_MIDI_CH_SEQ_LANE_0, TILES_MIDI_CH_SEQ_LANE_1, TILES_MIDI_CH_SEQ_LANE_2,
                                TILES_MIDI_CH_SEQ_LANE_3};
static const uint8_t k_notes[4][4] = {{36}, {60, 63, 67, 70}, {70}, {51, 55, 58}};
/* Each role's loudness (K-weighted, its loudest 0.2 s at velocity 100), so a
 * set sits together as it comes: within 2 dB. */
static const double k_level[4] = {-19.0, -20.0, -21.0, -21.5};
static const uint8_t k_count[4] = {1u, 4u, 1u, 3u};

static uint8_t slot_at(uint32_t page, uint32_t row, uint32_t col) {
    return g_factory_sets[page * 4u + col][row];
}

static void press(uint32_t row, bool on) {
    for (uint32_t k = 0; k < k_count[row]; k++) {
        tiles_audio_engine_midi((uint8_t)((on ? 0x90u : 0x80u) | k_ch[row]), k_notes[row][k], on ? 100u : 64u);
    }
}

/* The loudest 0.2 s of the next `seconds`, in dB. */
static double k_weight(double x, uint32_t ch) {
    static double z[2][4];
    double *s = z[ch];
    double w = x + 1.69065929318241 * s[0] - 0.73248077421585 * s[1];
    double y = 1.53512485958697 * w - 2.69169618940638 * s[0] + 1.19839281085285 * s[1];
    s[1] = s[0];
    s[0] = w;
    double v = y + 1.99004745483398 * s[2] - 0.99007225036621 * s[3];
    double o = v - 2.0 * s[2] + s[3];
    s[3] = s[2];
    s[2] = v;
    return o;
}

static double loudest(double seconds) {
    static int32_t out[2u * 480u];
    double best = 0.0, acc = 0.0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < (uint32_t)(seconds * 100.0); i++) {
        tiles_audio_engine_render(out, 480u);
        for (uint32_t k = 0; k < 960u; k++) {
            double x = k_weight(out[k] / 2147483648.0, k & 1u);
            acc += x * x;
        }
        if (++n == 20u) {
            best = acc > best ? acc : best;
            acc = 0.0;
            n = 0;
        }
    }
    return 10.0 * log10(best / (20.0 * 960.0) + 1e-12);
}

/* The sound menu's way, with core 1's switch done here: passes until every
 * track plays the set (-1: some never did). */
static int load_like_menu(uint32_t p, uint32_t c) {
    static int32_t out[2u * 48u];
    bool left[4] = {true, true, true, true};
    for (int pass = 1; pass <= 50; pass++) {
        bool any = false;
        for (uint8_t t = 0; t < 4u; t++) {
            if (!left[t]) {
                continue;
            }
            tiles_sound_load_t r = tiles_audio_engine_sound_load_set(t, slot_at(p, t, c));
            if (r == TILES_SOUND_READY) {
                tiles_audio_engine_sound_use(t);
            }
            left[t] = r == TILES_SOUND_REFUSED || r == TILES_SOUND_FULL;
        }
        uint8_t due = tiles_audio_engine_service(2000u);
        for (uint8_t t = 0; t < 4u; t++) {
            if ((due >> t) & 1u) {
                tiles_audio_engine_sound_use(t);
            }
            any |= left[t] || tiles_audio_engine_patch(t) != slot_at(p, t, c);
        }
        tiles_audio_engine_render(out, 48u);
        if (!any) {
            return pass;
        }
    }
    return -1;
}

int main(void) {
    static tiles_sound_t s;
    tiles_presets_init(NULL);
    for (uint32_t p = 0; p < PAGES; p++) {
        for (uint32_t c = 0; c < SETS; c++) {
            double db[4];
            char set[64] = "";
            tiles_audio_engine_init(48u, 307u, NULL);
            for (uint32_t r = 0; r < 4u; r++) {
                CHECK(tiles_preset_get(slot_at(p, r, c), &s), "page %u set %u: no sound in row %u", p + 1u, c + 1u, r + 1u);
                strncat(set, s.name, 12u);
                strncat(set, r < 3u ? " " : "", 2u);
                /* The set's other sounds go first, so none borrows a layer's slot from the last set. */
                tiles_audio_engine_set_patch((uint8_t)r, slot_at(p, r, c));
            }
            uint32_t banks = 0;
            bool layers = true;
            for (uint32_t r = 0; r < 4u; r++) {
                tiles_preset_get(slot_at(p, r, c), &s);
                bool wt = s.patch.engine == SYNTH_ENGINE_WAVETABLE || s.patch.engine == SYNTH_ENGINE_GRAIN;
                banks |= wt ? 1u << s.patch.bank : 0u;
                banks |= s.patch.engine == SYNTH_ENGINE_WAVETABLE && s.patch.sub > 0.0f ? 1u << TILES_WT_BANK_CLASSIC : 0u;
                banks |= wt && synth_patch_has_b(&s.patch) ? 1u << s.patch.b_bank : 0u;
                banks |= s.patch.under != NULL ? 1u << s.under.bank : 0u;
                banks |= s.patch.under != NULL && synth_patch_has_b(&s.under) ? 1u << s.under.b_bank : 0u;
                layers = layers && tiles_audio_engine_patch((uint8_t)r) == slot_at(p, r, c);
            }
            CHECK(__builtin_popcount(banks) <= 4, "%s: %d wavetables, 4 fit", set, __builtin_popcount(banks));
            /* The power-up set leaves a slot: a sound picked on one track finds room. */
            CHECK(p + c != 0u || __builtin_popcount(banks) <= 3, "%s: the first set holds %d wavetables, 3 leave room",
                  set, __builtin_popcount(banks));
            CHECK(layers, "%s: a track didn't take its sound", set);
            for (uint32_t r = 0; r < 4u; r++) {
                press(r, true);
                db[r] = loudest(1.4);
                press(r, false);
                (void)loudest(4.0);
                CHECK(fabs(db[r] - k_level[r]) < 2.0, "%s: row %u at %.1f dB, want %.1f", set, r + 1u, db[r], k_level[r]);
            }
            uint32_t shed = tiles_audio_engine_shed_count();
            /* Bass first, then air first: the last in may not take the first's notes. */
            static const uint8_t k_order[2][4] = {{0, 1, 2, 3}, {3, 0, 1, 2}};
            for (uint32_t o = 0; o < 2u; o++) {
                for (uint32_t k = 0; k < 4u; k++) {
                    press(k_order[o][k], true);
                }
                (void)loudest(0.2);
                for (uint32_t r = 0; r < 4u; r++) {
                    CHECK(tiles_audio_engine_track_voices((uint8_t)r) >= k_count[r], "%s: track %u plays %u of %u notes",
                          set, r + 1u, tiles_audio_engine_track_voices((uint8_t)r), k_count[r]);
                }
                for (uint32_t r = 0; r < 4u; r++) {
                    press(r, false);
                }
                (void)loudest(4.0);
            }
            CHECK(tiles_audio_engine_shed_count() == shed, "%s: notes shed", set);
            printf("  page %u set %u: %-36s %6.1f %6.1f %6.1f %6.1f dB, %d wavetables\n", p + 1u, c + 1u, set, db[0],
                   db[1], db[2], db[3], __builtin_popcount(banks));
        }
    }
    int most = 0;
    for (uint32_t from = 0; from < PAGES * SETS; from++) {
        tiles_audio_engine_init(48u, 307u, NULL);
        CHECK(load_like_menu(from / SETS, from % SETS) > 0, "set %u didn't load", from + 1u);
        for (uint32_t to = 0; to < PAGES * SETS; to++) {
            if (to == from) {
                continue;
            }
            int n = load_like_menu(to / SETS, to % SETS), back = load_like_menu(from / SETS, from % SETS);
            CHECK(n > 0, "page %u set %u over page %u set %u: a track never took its sound", to / SETS + 1u,
                  to % SETS + 1u, from / SETS + 1u, from % SETS + 1u);
            CHECK(back > 0, "page %u set %u back over page %u set %u: a track never took its sound",
                  from / SETS + 1u, from % SETS + 1u, to / SETS + 1u, to % SETS + 1u);
            most = n > most ? n : most;
            most = back > most ? back : most;
        }
    }
    printf("  any set over any other: at most %d passes\n", most);
    if (s_failures != 0) {
        printf("test_sets: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_sets: ok\n");
    return 0;
}
