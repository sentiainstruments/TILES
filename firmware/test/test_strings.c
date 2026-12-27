/* The bowed strings' memory (audio_engine.c, BANK_STRINGS): notes on every
 * track, held, let go, struck again and bent, while the tracks' sounds
 * change to and from bowed ones, their layers too. After each block: a
 * sounding string's lines are whole units of the slot's pool, no two
 * voices share one, and the slot is never taken from a sounding string or
 * a ringing body, even with four wavetables waiting for it. Every note
 * gets its string, and in the end all is still.
 * The engine is included: its voices are its own. */
#include "../src/audio/audio_engine.c"

#include <stdio.h>
#include <stdlib.h>

static int s_failures;
#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            if (s_failures < 12) {                          \
                printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                printf(__VA_ARGS__);                        \
                printf("\n");                               \
            }                                               \
            s_failures++;                                   \
        }                                                   \
    } while (0)

static uint32_t s_rng = 1u;
static uint32_t pick(uint32_t n) {
    s_rng = s_rng * 1664525u + 1013904223u;
    return (s_rng >> 12) % n;
}

static unsigned s_most, s_strings_seen, s_silent;

static void check_memory(uint32_t block) {
    uint32_t used = 0, n = 0;
    const int16_t *pool = s_strings;
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        const voice_t *v = &s_voice[i];
        if (v->state == VOICE_OFF || !tiles_bowed_is_string(v->patch)) {
            continue;
        }
        if (v->u.bw.str.near == NULL) {
            s_silent += v->state == VOICE_ON ? 1u : 0u;
            continue;
        }
        n++;
        CHECK(pool != NULL, "block %u: the strings' slot went while one sounds", (unsigned)block);
        if (pool == NULL) {
            return;
        }
        long at = (long)(v->u.bw.str.near - pool) - (long)(TILES_AUDIO_TRACKS * TILES_BODY_NET_SAMPLES);
        CHECK(at >= 0 && at % (long)TILES_STRING_UNIT == 0 && at / (long)TILES_STRING_UNIT + v->u.bw.units <= (long)STRING_UNITS,
              "block %u: a string's lines at %ld", (unsigned)block, at);
        uint32_t mine = ((1u << v->u.bw.units) - 1u) << (uint32_t)(at / (long)TILES_STRING_UNIT);
        CHECK((used & mine) == 0u, "block %u: two strings share lines (%05x and %05x)", (unsigned)block, (unsigned)used,
              (unsigned)mine);
        used |= mine;
    }
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        if (s_body_rings[t] && s_body[t].bridge && s_body[t].net.lines != NULL) {
            CHECK(pool != NULL && s_body[t].net.lines == pool + t * TILES_BODY_NET_SAMPLES,
                  "block %u: track %u's body rings in lines that aren't its own", (unsigned)block, (unsigned)t);
        }
    }
    s_strings_seen += n;
    s_most = n > s_most ? n : s_most;
}

static uint8_t slot_of(const char *name) {
    char got[TILES_PRESET_NAME_MAX + 1u];
    for (uint32_t s = 0; s < TILES_PRESET_FACTORY_SLOTS; s++) {
        tiles_preset_name((uint8_t)s, got);
        if (strcmp(got, name) == 0) {
            return (uint8_t)s;
        }
    }
    printf("no sound %s\n", name);
    exit(1);
}

static const uint8_t k_channel[TILES_AUDIO_TRACKS] = {TILES_MIDI_CH_SEQ_LANE_0, TILES_MIDI_CH_SEQ_LANE_1, TILES_MIDI_CH_SEQ_LANE_2,
                                                      TILES_MIDI_CH_SEQ_LANE_3};

static double render(uint32_t block) {
    static int32_t out[2u * BLOCK_FRAMES];
    double e = 0.0;
    tiles_audio_engine_render(out, BLOCK_FRAMES);
    for (uint32_t i = 0; i < 2u * BLOCK_FRAMES; i++) {
        e += fabs((double)(out[i] >> 8));
    }
    check_memory(block);
    return e;
}

/* A step of the main loop: slots, and the sounds they were built for. */
static void serve(void) {
    uint8_t ready = tiles_audio_engine_service(200u);
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        if ((ready >> t & 1u) != 0u) {
            tiles_audio_engine_sound_use(t);
        }
    }
}

/* False: no room yet, while the other tracks' new sounds are built. */
static bool load(uint8_t track, uint8_t slot) {
    tiles_sound_load_t r = tiles_audio_engine_sound_load(track, slot);
    if (r == TILES_SOUND_READY) {
        tiles_audio_engine_sound_use(track);
    }
    return r != TILES_SOUND_FULL;
}

/* Strings on every track, then at once four sounds of four other
 * wavetables: they need the strings' slot while strings and bodies ring. */
static unsigned take_the_slot(uint32_t *block) {
    uint8_t four[TILES_AUDIO_TRACKS] = {0};
    uint32_t got = 0, banks = 0;
    for (uint32_t s = 0; s < TILES_PRESET_FACTORY_SLOTS && got < TILES_AUDIO_TRACKS; s++) {
        const synth_patch_t *p = &g_factory_presets[s];
        uint32_t b = bank_bit(p);
        if (p->engine == SYNTH_ENGINE_WAVETABLE && __builtin_popcount(b) == 1 && (b & (banks | 1u << BANK_STRINGS)) == 0u) {
            four[got++] = (uint8_t)s;
            banks |= b;
        }
    }
    CHECK(got == TILES_AUDIO_TRACKS, "only %u sounds of one wavetable each", (unsigned)got);
    unsigned rang = 0;
    static const char *const k_low[] = {"cello", "drone", "bass", "violin"};
    for (uint32_t round = 0; round < 24u; round++) {
        for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
            tiles_audio_engine_set_patch((uint8_t)t, slot_of(k_low[t]));
            tiles_audio_engine_midi(0x90u | k_channel[t], (uint8_t)(36u + 5u * t + round % 5u), (uint8_t)(70u + 2u * round));
        }
        for (uint32_t i = 0; i < 1000u + 170u * round; i++) {
            (void)render((*block)++);
        }
        bool off = round % 3u != 0u;
        for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
            if (off) {
                tiles_audio_engine_midi(0x80u | k_channel[t], (uint8_t)(36u + 5u * t + round % 5u), 64u);
            }
        }
        for (uint32_t i = 0; i < 90u * (round % 4u); i++) {
            (void)render((*block)++);
        }
        uint32_t left = (1u << TILES_AUDIO_TRACKS) - 1u;
        for (uint32_t i = 0; i < 3000u; i++) {
            for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
                left &= (left >> t & 1u) != 0u && load((uint8_t)t, four[t]) ? ~(1u << t) : ~0u;
            }
            serve();
            (void)render((*block)++);
            for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
                rang += s_body_rings[t] ? 1u : 0u;
            }
        }
        CHECK(!resident((int32_t)BANK_STRINGS), "round %u: four other wavetables never got the strings' slot", (unsigned)round);
    }
    return rang;
}

/* A tilt's reach: a low string bends that far down, never stopped by its
 * memory; a bend means what its channel's range says. */
static void check_reach(void) {
    tiles_audio_engine_init(48u, 307u, NULL);
    tiles_audio_engine_set_bend_range(0u, 12u);
    tiles_audio_engine_midi(0xE0u, 0u, 80u); /* a quarter of the way up */
    CHECK(fabsf(s_bend[0] - 3.0f) < 1e-3f, "channel 1 bends %.3f semitones, not 3", (double)s_bend[0]);
    tiles_audio_engine_midi(0xE0u | k_channel[0], 85u, 64u); /* a quarter tone (expression.c) */
    CHECK(fabsf(s_bend[k_channel[0]] - 0.5f) < 0.01f, "a quarter tone is %.3f semitones", (double)s_bend[k_channel[0]]);
    const synth_patch_t *p = &g_factory_presets[slot_of("cello")];
    for (uint32_t down = 4u; down <= 12u; down += 4u) {
        for (uint32_t note = 28u; note < 90u; note++) {
            float period = (float)TILES_AUDIO_RATE_HZ / (440.0f * powf(2.0f, ((float)(note - down) - 69.0f) / 12.0f));
            uint32_t units = tiles_bowed_voice_units(p, (float)note, down);
            CHECK((float)(units * TILES_STRING_UNIT_PERIOD) >= period, "note %u, %u down: %u units", (unsigned)note,
                  (unsigned)down, (unsigned)units);
        }
    }
    tiles_audio_engine_midi(0xE0u | k_channel[0], 0u, 64u);
}

int main(void) {
    static const char *const k_bowed[] = {"violin", "cello", "bass", "drone", "fiddle", "bowpluck"};
    static const char *const k_other[] = {"glassbow", "honey", "drop", "chime", "pure", "whisper"};
    tiles_presets_init(NULL);
    check_reach();
    tiles_audio_engine_init(48u, 307u, NULL);
    uint8_t held[TILES_AUDIO_TRACKS][6] = {{0}};
    uint32_t block = 0, notes = 0, loads = 0;
    for (; block < 60u * TILES_AUDIO_RATE_HZ / BLOCK_FRAMES; block++) {
        if (pick(60u) == 0u) { /* ~50 a second: notes, bends, pressure */
            uint32_t t = pick(TILES_AUDIO_TRACKS), k = pick(6u);
            if (held[t][k] != 0u) {
                tiles_audio_engine_midi(0x80u | k_channel[t], held[t][k], (uint8_t)pick(128u));
                held[t][k] = 0u;
            } else {
                held[t][k] = (uint8_t)(24u + 12u * k + pick(12u));
                tiles_audio_engine_midi(0x90u | k_channel[t], held[t][k], (uint8_t)(1u + pick(127u)));
                notes++;
            }
            tiles_audio_engine_midi(0xE0u | k_channel[t], 0u, (uint8_t)(56u + pick(16u)));
            tiles_audio_engine_midi(0xD0u | k_channel[t], (uint8_t)pick(128u), 0u);
        }
        if (block % 3000u == 0u) {
            tiles_audio_engine_set_bend_reach(block % 6000u == 0u ? 3u : 12u);
        }
        if (pick(1200u) == 0u) { /* ~2.5 a second: a track's sound, bowed or not */
            uint8_t slot = pick(3u) != 0u ? slot_of(k_bowed[pick(6u)]) : slot_of(k_other[pick(6u)]);
            uint8_t t = (uint8_t)pick(TILES_AUDIO_TRACKS);
            tiles_sound_load_t r = tiles_audio_engine_sound_load(t, slot);
            loads += r == TILES_SOUND_READY || r == TILES_SOUND_BUILDING ? 1u : 0u;
            if (r == TILES_SOUND_READY) {
                tiles_audio_engine_sound_use(t);
            }
        }
        if (pick(3u) == 0u) {
            serve();
        }
        (void)render(block);
    }
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        for (uint32_t k = 0; k < 6u; k++) {
            if (held[t][k] != 0u) {
                tiles_audio_engine_midi(0x80u | k_channel[t], held[t][k], 64u);
            }
        }
    }
    double last = 0.0;
    for (uint32_t end = block + 25u * TILES_AUDIO_RATE_HZ / BLOCK_FRAMES; block < end; block++) {
        last = render(block);
        serve();
    }
    CHECK(last == 0.0, "still sounding 25 s after the last note (%.0f)", last);
    CHECK(s_silent * 1000u < s_strings_seen, "%u voice blocks without a string, %u with", s_silent, s_strings_seen);
    CHECK(s_most >= 8u && loads > 50u, "too little was tried: %u strings at once, %u sounds", s_most, (unsigned)loads);
    /* No bowed sound on any track: the slot is another wavetable's again. */
    static const char *const k_tables[] = {"honey", "drop", "pure", "whisper"};
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        tiles_audio_engine_set_patch((uint8_t)t, slot_of(k_tables[t]));
    }
    CHECK((wanted(-1) >> BANK_STRINGS & 1u) == 0u, "the strings' memory is wanted by no bowed sound");
    tiles_audio_engine_midi(0xB0u | k_channel[0], 120u, 0u);
    unsigned rang = take_the_slot(&block);
    printf("strings: bodies rang on for %u blocks after their sounds went\n", rang);
    printf("strings: %u notes and %u sounds in 60 s, up to %u strings at once (%u blocks without, of %u): %s\n", (unsigned)notes, (unsigned)loads, s_most, s_silent, s_strings_seen,
           s_failures == 0 ? "each its own memory" : "FAILED");
    return s_failures != 0;
}
