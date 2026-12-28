/* The drum sampler on the computer: the slot header (audio/sample_slot.c),
 * loading and deleting slots over a simulated flash that can lose power
 * at any step (audio/sample_store.c), and the voices streaming from it
 * (audio/sampler.c). */

#include "factory_kit.h"
#include "kv_store.h"
#include "sample_slot.h"
#include "sample_store.h"
#include "sampler.h"
#include "grain_tape.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_failures;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);    \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
            s_failures++;                                   \
        }                                                   \
    } while (0)

/* ---- simulated flash: erase sets 0xFF, program only clears bits ---- */

#define REGION (TILES_SAMPLE_SLOT_COUNT * TILES_SAMPLE_SLOT_BYTES)
#define KIT_BYTES (1024u * 1024u) /* the built-in kit, past the slots */
#define LOW_FRAMES 20000u /* a low drum, after the kit */
static uint8_t g_flash[REGION + KIT_BYTES + 2u * LOW_FRAMES];
static int g_ops_until_cut = -1; /* -1: never */
static bool g_dead;
static int g_ops;

static bool consume(void) {
    if (g_dead) {
        return false;
    }
    if (g_ops_until_cut == 0) {
        g_dead = true;
        return false;
    }
    if (g_ops_until_cut > 0) {
        g_ops_until_cut--;
    }
    g_ops++;
    return true;
}

static bool sim_read(uint32_t o, uint8_t *b, uint32_t n) {
    memcpy(b, &g_flash[o], n);
    return true;
}

static bool sim_erase(uint32_t o) {
    if (o % TILES_SAMPLE_SECTOR_BYTES != 0u) {
        printf("FAIL erase not on a sector: %u\n", (unsigned)o);
        s_failures++;
        return false;
    }
    if (!consume()) {
        memset(&g_flash[o], 0xFF, 1000); /* a cut erase: part done */
        return false;
    }
    memset(&g_flash[o], 0xFF, TILES_SAMPLE_SECTOR_BYTES);
    return true;
}

static bool sim_program(uint32_t o, const uint8_t *b) {
    if (!consume()) {
        for (uint32_t i = 0; i < TILES_SAMPLE_PAGE_BYTES / 2u; i++) {
            g_flash[o + i] &= b[i]; /* half a page */
        }
        return false;
    }
    for (uint32_t i = 0; i < TILES_SAMPLE_PAGE_BYTES; i++) {
        g_flash[o + i] &= b[i];
    }
    return true;
}

static const tiles_sample_flash_ops_t OPS = {sim_read, sim_erase, sim_program};

/* The fetch: copies at once; `paused` stands for a flash write. */
static bool g_paused;
static bool fetch_busy(void) {
    return false;
}
static bool fetch_start(uint32_t off, uint32_t *dst, uint32_t words) {
    if (g_paused) {
        return false;
    }
    memcpy(dst, &g_flash[off], words * 4u);
    return true;
}
static const tiles_sampler_fetch_t FETCH = {fetch_busy, fetch_start};

static void power_on(void) {
    g_ops_until_cut = -1;
    g_dead = false;
    g_paused = false;
    tiles_sampler_init(&FETCH);
    tiles_sample_store_init(&OPS, 0u, g_flash);
}

/* A test sample: frame f, channel c. */
static int16_t value(uint32_t f, uint32_t c, uint32_t seed) {
    return (int16_t)((int32_t)((f * 7919u + c * 104729u + seed * 31u) % 60000u) - 30000);
}

static tiles_sample_result_t load(uint8_t slot, uint8_t channels, uint32_t frames, uint32_t seed, const char *name,
                                  uint32_t crc_xor) {
    static uint8_t audio[TILES_SAMPLE_MAX_FRAMES_MONO * 2u];
    uint32_t bytes = channels == TILES_SAMPLE_LONG ? tiles_tape_packed_bytes(frames) : frames * channels * 2u;
    for (uint32_t i = 0; channels == TILES_SAMPLE_LONG && i < bytes; i++) {
        audio[i] = (uint8_t)value(i, 0u, seed);
    }
    for (uint32_t f = 0; f < frames; f++) {
        for (uint32_t c = 0; c < channels; c++) {
            int16_t v = value(f, c, seed);
            uint32_t at = (f * channels + c) * 2u;
            audio[at] = (uint8_t)v;
            audio[at + 1u] = (uint8_t)((uint16_t)v >> 8);
        }
    }
    tiles_sample_info_t info;
    memset(&info, 0, sizeof(info));
    info.channels = channels;
    info.frames = frames;
    info.audio_crc = tiles_kv_crc32(0u, audio, bytes) ^ crc_xor;
    strncpy(info.name, name, TILES_SAMPLE_NAME_MAX);
    tiles_sample_result_t r = tiles_sample_store_begin(slot, &info);
    for (uint32_t done = 0; r == TILES_SAMPLE_OK && done < bytes;) {
        uint32_t n = bytes - done < 777u ? bytes - done : 777u; /* odd chunks, like USB reads */
        r = tiles_sample_store_write(&audio[done], n);
        done += n;
    }
    return r == TILES_SAMPLE_OK ? tiles_sample_store_finish() : r;
}

static void test_header(void) {
    tiles_sample_info_t info = {.channels = 2u, .frames = TILES_SAMPLE_MAX_FRAMES_STEREO, .audio_crc = 0x1234u};
    strcpy(info.name, "kick-808");
    uint8_t page[TILES_SAMPLE_HEADER_BYTES];
    tiles_sample_info_t got;
    CHECK(tiles_sample_header_encode(&info, page) && tiles_sample_header_decode(page, &got), "round trip");
    CHECK(got.channels == 2u && got.frames == info.frames && got.audio_crc == 0x1234u && !strcmp(got.name, "kick-808"),
          "decoded differently");
    page[13] ^= 1u;
    CHECK(!tiles_sample_header_decode(page, &got), "a damaged header was read");
    memset(page, 0xFF, sizeof(page));
    CHECK(!tiles_sample_header_decode(page, &got), "an erased page read as a sample");
    info.frames = TILES_SAMPLE_MAX_FRAMES_STEREO + 1u;
    CHECK(!tiles_sample_info_valid(&info), "stereo past 1 s accepted");
    info.channels = 1u;
    CHECK(tiles_sample_info_valid(&info), "mono up to 2 s refused");
    info.frames = TILES_SAMPLE_MAX_FRAMES_MONO + 1u;
    CHECK(!tiles_sample_info_valid(&info), "mono past 2 s accepted");
    info.frames = 10u;
    strcpy(info.name, "has space");
    CHECK(!tiles_sample_info_valid(&info), "a name with a space accepted");
    info.channels = 3u;
    strcpy(info.name, "x");
    CHECK(!tiles_sample_info_valid(&info), "3 channels accepted");
}

static float s_l[TILES_SAMPLE_MAX_FRAMES_MONO + 64u], s_r[TILES_SAMPLE_MAX_FRAMES_MONO + 64u];

/* Plays everything in 16-frame blocks; frames rendered. */
static uint32_t play_out(uint32_t max_frames) {
    memset(s_l, 0, sizeof(s_l));
    memset(s_r, 0, sizeof(s_r));
    uint32_t f = 0;
    while (tiles_sampler_voices() > 0u && f < max_frames) {
        tiles_sampler_render(0xFFu, &s_l[f], &s_r[f], 16u);
        f += 16u;
    }
    static float rest_l[1024], rest_r[1024];
    for (uint32_t i = 0; i < 1024u; i += 16u) { /* what the end cut off, dying away: not in the next one */
        tiles_sampler_render(0xFFu, &rest_l[i], &rest_r[i], 16u);
    }
    return f;
}

static void test_store_and_stream(void) {
    memset(g_flash, 0xFF, sizeof(g_flash));
    power_on();
    tiles_sample_info_t info;
    CHECK(!tiles_sample_store_info(0u, &info), "blank flash has a sample");

    /* A full stereo slot streams back exactly, frame for frame. */
    CHECK(load(2u, 2u, TILES_SAMPLE_MAX_FRAMES_STEREO, 1u, "crash", 0u) == TILES_SAMPLE_OK, "stereo load");
    CHECK(load(5u, 1u, 3000u, 2u, "rim", 0u) == TILES_SAMPLE_OK, "mono load");
    power_on(); /* found again after a restart */
    CHECK(tiles_sample_store_info(2u, &info) && info.channels == 2u && !strcmp(info.name, "crash"), "slot 3 lost");
    CHECK(tiles_sample_store_info(5u, &info) && info.frames == 3000u, "slot 6 lost");
    tiles_sampler_hit(2u, 127u);
    uint32_t frames = play_out(TILES_SAMPLE_MAX_FRAMES_STEREO + 64u);
    CHECK(frames >= TILES_SAMPLE_MAX_FRAMES_STEREO && frames < TILES_SAMPLE_MAX_FRAMES_STEREO + 16u,
          "stereo played %u frames", frames);
    uint32_t wrong = 0;
    for (uint32_t f = 0; f < TILES_SAMPLE_MAX_FRAMES_STEREO; f++) {
        wrong += fabsf(s_l[f] * 32768.0f - value(f, 0u, 1u)) > 0.5f || fabsf(s_r[f] * 32768.0f - value(f, 1u, 1u)) > 0.5f;
    }
    CHECK(wrong == 0u, "%u stereo frames differ from what was loaded", wrong);
    CHECK(tiles_sampler_underruns() == 0u, "a lone voice ran dry %u times", tiles_sampler_underruns());

    /* Mono: centred, equal power, both sides. */
    tiles_sampler_hit(5u, 127u);
    play_out(4000u);
    CHECK(fabsf(s_l[100] * 32768.0f - value(100u, 0u, 2u) * 0.70710678f) < 0.5f && s_l[100] == s_r[100],
          "mono not centred");

    /* Velocity: a softer hit is quieter. */
    tiles_sampler_hit(5u, 64u);
    play_out(4000u);
    CHECK(fabsf(s_l[100] * 32768.0f - value(100u, 0u, 2u) * 0.70710678f * (64.0f / 127.0f) * (64.0f / 127.0f)) < 0.5f,
          "velocity curve");

    /* Five voices: a pad restarts its own; a sixth takes the oldest. All
     * five streaming at once never run dry. */
    for (uint8_t s = 0; s < TILES_SAMPLE_SLOT_COUNT; s++) {
        if (!tiles_sample_store_info(s, &info)) {
            CHECK(load(s, 2u, 20000u, s, "hit", 0u) == TILES_SAMPLE_OK, "load slot %u", s + 1u);
        }
    }
    tiles_sampler_hit(0u, 100u);
    tiles_sampler_hit(0u, 100u);
    CHECK(tiles_sampler_voices() == 1u, "a pad's second hit took a second voice");
    /* A low drum hit again while it rings: no more of a click than its own
     * waveform has (a 45 Hz sine moves 0.006 a sample at most). */
    play_out(48000u);
    {
        static int16_t low[LOW_FRAMES];
        for (uint32_t i = 0; i < LOW_FRAMES; i++) {
            low[i] = (int16_t)(30000.0f * sinf(6.2831853f * 45.0f * (float)i / 48000.0f));
        }
        memcpy(&g_flash[REGION + KIT_BYTES], low, sizeof(low));
        tiles_sampler_slot_set(7u, 1u, LOW_FRAMES, REGION + KIT_BYTES, (const uint8_t *)low, true);
        tiles_sampler_hit(7u, 127u);
        float last = 0.0f, most = 0.0f;
        for (uint32_t b = 0; b < 200u; b++) {
            float l[16] = {0}, r[16] = {0};
            if (b == 17u || b == 80u || b == 84u) { /* at a crest, elsewhere, twice in 1.3 ms */
                tiles_sampler_hit(7u, 127u);
            }
            tiles_sampler_render(0xFFu, l, r, 16u);
            for (uint32_t i = 0; i < 16u; i++) {
                most = fmaxf(most, fabsf(l[i] - last));
                last = l[i];
            }
        }
        CHECK(most < 0.015f, "a low drum hit again steps by %f", (double)most);
        CHECK(tiles_sampler_voices() == 1u, "its old voice still counts");
        tiles_sampler_slot_clear(7u);
        play_out(48000u);
    }
    tiles_sampler_hit(0u, 100u);
    for (uint8_t s = 1; s < 6u; s++) {
        tiles_sampler_hit(s, 100u);
    }
    CHECK(tiles_sampler_voices() == TILES_SAMPLER_VOICES, "voices %u", tiles_sampler_voices());
    uint32_t before = tiles_sampler_underruns();
    play_out(48000u);
    CHECK(tiles_sampler_underruns() == before, "five voices ran dry %u times", tiles_sampler_underruns() - before);

    /* A paused stream (flash being written) waits, then goes on. */
    tiles_sampler_hit(2u, 127u);
    g_paused = true;
    memset(s_l, 0, sizeof(s_l));
    memset(s_r, 0, sizeof(s_r));
    for (uint32_t f = 0; f < 1600u; f += 16u) {
        tiles_sampler_render(0xFFu, &s_l[f], &s_r[f], 16u);
    }
    CHECK(tiles_sampler_underruns() > before, "a paused stream didn't count as running dry");
    g_paused = false;
    CHECK(tiles_sampler_voices() == 1u, "a paused voice was dropped");

    /* Deleting a slot stops its voice; the slot reads empty after restart. */
    play_out(TILES_SAMPLE_MAX_FRAMES_STEREO);
    tiles_sampler_hit(5u, 127u);
    CHECK(tiles_sample_store_delete(5u) == TILES_SAMPLE_OK, "delete");
    float l[16] = {0}, r[16] = {0};
    tiles_sampler_render(0xFFu, l, r, 16u);
    tiles_sampler_hit(5u, 127u);
    CHECK(l[0] == 0.0f && tiles_sampler_voices() == 0u, "a deleted slot still sounded");
    power_on();
    CHECK(!tiles_sample_store_info(5u, &info), "a deleted slot came back");
}

/* Tune: an octave up plays every other frame, down plays between them;
 * decay: a fade that ends the voice sooner. Five stereo voices an octave
 * up still never run dry. */
static void test_shape(void) {
    memset(g_flash, 0xFF, sizeof(g_flash));
    power_on();
    CHECK(load(0u, 1u, 4000u, 3u, "tom", 0u) == TILES_SAMPLE_OK, "mono load");
    const float g = 0.70710678f / 32768.0f;
    tiles_sampler_shape(0u, 2.0f, 1.0f);
    tiles_sampler_hit(0u, 127u);
    uint32_t frames = play_out(10000u);
    CHECK(frames >= 2000u && frames < 2032u, "an octave up played %u frames", frames);
    uint32_t wrong = 0;
    for (uint32_t f = 0; f < 1990u; f++) {
        wrong += fabsf(s_l[f] - (float)value(2u * f, 0u, 3u) * g) * 32768.0f > 0.5f;
    }
    CHECK(wrong == 0u, "an octave up: %u frames aren't every other one", wrong);

    tiles_sampler_shape(0u, 0.5f, 1.0f);
    tiles_sampler_hit(0u, 127u);
    frames = play_out(10000u);
    CHECK(frames >= 8000u && frames < 8032u, "an octave down played %u frames", frames);
    wrong = 0;
    for (uint32_t f = 0; f < 3990u; f++) {
        float mid = 0.5f * ((float)value(f, 0u, 3u) + (float)value(f + 1u, 0u, 3u)) * g;
        wrong += fabsf(s_l[2u * f] - (float)value(f, 0u, 3u) * g) * 32768.0f > 0.5f;
        wrong += fabsf(s_l[2u * f + 1u] - mid) * 32768.0f > 0.5f;
    }
    CHECK(wrong == 0u, "an octave down: %u frames off the line between two", wrong);

    tiles_sampler_shape(0u, 1.0f, 0.25f);
    tiles_sampler_hit(0u, 127u);
    frames = play_out(10000u);
    CHECK(frames < 1200u, "the shortest decay still played %u frames", frames);
    float early = 0.0f, late = 0.0f;
    for (uint32_t f = 0; f < 100u; f++) {
        early = fmaxf(early, fabsf(s_l[f]));
        late = fmaxf(late, fabsf(s_l[400u + f]));
    }
    CHECK(late < 0.1f * early, "the fade didn't fall (%.4f then %.4f)", (double)early, (double)late);
    tiles_sampler_shape(0u, 1.0f, 3.0f); /* past the top: as recorded */
    tiles_sampler_hit(0u, 127u);
    CHECK(play_out(10000u) >= 4000u, "a decay past as-recorded cut it short");

    for (uint8_t s = 1; s < 6u; s++) {
        CHECK(load(s, 2u, 20000u, s, "hit", 0u) == TILES_SAMPLE_OK, "load slot %u", s + 1u);
        tiles_sampler_shape(s, 2.0f, 1.0f);
        tiles_sampler_hit(s, 100u);
    }
    uint32_t before = tiles_sampler_underruns();
    frames = play_out(48000u);
    CHECK(frames >= 10000u && frames < 10032u, "five voices an octave up played %u frames", frames);
    CHECK(tiles_sampler_underruns() == before, "five voices an octave up ran dry %u times",
          tiles_sampler_underruns() - before);
}

/* The built-in kit plays from a slot nothing is loaded in; a loaded sample
 * takes its place and deleting that brings it back. It is never listed, nor
 * the granular sounds'. */
static void test_factory_kit(void) {
    memset(g_flash, 0xFF, sizeof(g_flash));
    FILE *f = fopen("src/audio/factory_kit.bin", "rb");
    size_t bytes = f != NULL ? fread(&g_flash[REGION], 1u, KIT_BYTES, f) : 0u;
    if (f != NULL) {
        fclose(f);
    }
    CHECK(bytes > 0u && bytes < KIT_BYTES, "factory_kit.bin: %u bytes", (unsigned)bytes);
    uint32_t at = 0u;
    for (uint32_t s = 0; s < TILES_SAMPLE_SLOT_COUNT; s++) {
        CHECK(k_factory_kit[s].at == at && at % 4u == 0u, "drum %u starts at %u", s + 1u, k_factory_kit[s].at);
        at += k_factory_kit[s].frames * k_factory_kit[s].channels * 2u;
    }
    CHECK(at == bytes, "the table covers %u of %u bytes", at, (unsigned)bytes);
    tiles_sample_store_set_factory(&g_flash[REGION], REGION);
    power_on();
    tiles_sample_info_t info;
    for (uint8_t s = 0; s < TILES_SAMPLE_SLOT_COUNT; s++) {
        CHECK(!tiles_sample_store_info(s, &info), "the kit's drum %u is listed as loaded", s + 1u);
        tiles_sampler_hit(s, 127u);
        uint32_t frames = play_out(TILES_SAMPLE_MAX_FRAMES_MONO);
        const int16_t *d = (const int16_t *)(const void *)&g_flash[REGION + k_factory_kit[s].at];
        uint32_t ch = k_factory_kit[s].channels, wrong = 0; /* mono or stereo, at full level */
        for (uint32_t i = 0; i < k_factory_kit[s].frames; i++) {
            wrong += fabsf(s_l[i] * 32768.0f - (float)d[i * ch]) > 0.5f;
        }
        CHECK(wrong == 0u && frames >= k_factory_kit[s].frames && frames < k_factory_kit[s].frames + 16u,
              "drum %u: %u frames played, %u wrong", s + 1u, frames, wrong);
    }
    CHECK(tiles_tape_find(0u) == NULL, "the granular sounds took the kit");
    CHECK(load(1u, 1u, 3000u, 9u, "mine", 0u) == TILES_SAMPLE_OK, "load over the kit");
    CHECK(tiles_tape_find(0u) != NULL && tiles_tape_find(0u) == tiles_tape_find(1u), "the granular sounds missed the loaded sample");
    tiles_sampler_hit(1u, 127u);
    CHECK(play_out(48000u) < 3016u, "the kit's snare played over the loaded one");
    CHECK(tiles_sample_store_delete(1u) == TILES_SAMPLE_OK, "delete");
    tiles_sampler_hit(1u, 127u);
    CHECK(play_out(48000u) >= k_factory_kit[1].frames, "the kit's snare didn't come back");

    /* A long recording: the granular sounds' only, the drum stays. */
    static uint8_t packed[TILES_SAMPLE_SLOT_BYTES];
    tiles_sample_info_t want = {TILES_SAMPLE_LONG, 200000u, 0u, "long"};
    uint32_t n = tiles_sample_audio_bytes(&want);
    for (uint32_t i = 0; i < n; i++) {
        packed[i] = (uint8_t)(i * 7u + (i >> 9));
    }
    want.audio_crc = tiles_kv_crc32(0u, packed, n);
    CHECK(tiles_sample_store_begin(1u, &want) == TILES_SAMPLE_OK && tiles_sample_store_remaining() == n &&
              tiles_sample_store_write(packed, n) == TILES_SAMPLE_OK && tiles_sample_store_finish() == TILES_SAMPLE_OK,
          "a long recording loads");
    power_on();
    CHECK(tiles_sample_store_info(1u, &info) && info.channels == TILES_SAMPLE_LONG && info.frames == 200000u,
          "it is there after a restart");
    const tiles_tape_t *t = tiles_tape_find(1u);
    CHECK(t != NULL && t->channels == 0u && t->frames == 200000u && memcmp(t->data, packed, n) == 0,
          "the granular sounds have it");
    tiles_sampler_hit(1u, 127u);
    CHECK(play_out(48000u) >= k_factory_kit[1].frames, "a long recording took the kit's snare");
    want.frames = TILES_SAMPLE_MAX_FRAMES_LONG + 1u;
    CHECK(tiles_sample_store_begin(2u, &want) == TILES_SAMPLE_ERR_INFO, "one too long was accepted");
    CHECK(tiles_sample_store_delete(1u) == TILES_SAMPLE_OK && tiles_tape_find(1u) == NULL, "and it deletes");
    tiles_sample_store_set_factory(NULL, 0u);
}

static void test_bad_loads(void) {
    memset(g_flash, 0xFF, sizeof(g_flash));
    power_on();
    CHECK(load(0u, 1u, 1000u, 3u, "kick", 0u) == TILES_SAMPLE_OK, "first load");
    CHECK(load(0u, 1u, 1000u, 4u, "kick2", 0xBADu) == TILES_SAMPLE_ERR_CRC, "a bad CRC was accepted");
    tiles_sample_info_t info;
    CHECK(!tiles_sample_store_info(0u, &info), "a failed load left a sample");
    power_on();
    CHECK(!tiles_sample_store_info(0u, &info), "a failed load left a sample after restart");

    info = (tiles_sample_info_t){.channels = 1u, .frames = 100u};
    strcpy(info.name, "x");
    uint8_t buf[300] = {0};
    CHECK(tiles_sample_store_begin(1u, &info) == TILES_SAMPLE_OK, "begin");
    CHECK(tiles_sample_store_begin(2u, &info) == TILES_SAMPLE_ERR_BUSY, "a second load while one runs");
    CHECK(tiles_sample_store_write(buf, 201u) == TILES_SAMPLE_ERR_SIZE, "more bytes than announced");
    CHECK(tiles_sample_store_remaining() == 0u, "an oversized load still under way");
    CHECK(tiles_sample_store_begin(1u, &info) == TILES_SAMPLE_OK, "begin again");
    CHECK(tiles_sample_store_write(buf, 199u) == TILES_SAMPLE_OK && tiles_sample_store_remaining() == 1u, "remaining");
    CHECK(tiles_sample_store_finish() == TILES_SAMPLE_ERR_SIZE, "a short load finished");
    CHECK(tiles_sample_store_begin(9u, &info) == TILES_SAMPLE_ERR_SLOT, "slot 10");
}

/* A power cut at every flash step of a load: the slot is empty or holds
 * the whole new sample, never anything else, and its neighbours never
 * change. */
static void test_power_cuts(uint8_t channels) {
    memset(g_flash, 0xFF, sizeof(g_flash));
    power_on();
    CHECK(load(3u, 2u, 2000u, 5u, "before", 0u) == TILES_SAMPLE_OK, "neighbour");
    CHECK(load(4u, 1u, 900u, 6u, "old", 0u) == TILES_SAMPLE_OK, "old sample");
    g_ops = 0;
    CHECK(load(4u, channels, 5000u, 7u, "new", 0u) == TILES_SAMPLE_OK, "new sample");
    int steps = g_ops;
    for (int cut = 0; cut <= steps; cut++) {
        power_on();
        g_ops_until_cut = cut;
        (void)load(4u, channels, 5000u, 8u, "next", 0u);
        power_on();
        tiles_sample_info_t info;
        bool have = tiles_sample_store_info(4u, &info);
        /* Only once the audio checked out does the header go on (a cut
         * halfway through that page still leaves the whole header). */
        CHECK(!have || (cut >= steps - 1 && info.frames == 5000u && !strcmp(info.name, "next")),
              "cut at step %d of %d left %s", cut, steps, have ? info.name : "?");
        CHECK(!have || (info.channels == channels && tiles_tape_find(4u)->frames == 5000u), "the grains have it not");
        CHECK(have || tiles_tape_find(4u) == tiles_tape_find(3u), "cut at %d: the grains play half a sample", cut);
        CHECK(tiles_sample_store_info(3u, &info) && !strcmp(info.name, "before"), "cut at %d hurt slot 4", cut);
    }
}

int main(void) {
    test_header();
    test_store_and_stream();
    test_shape();
    test_factory_kit();
    test_bad_loads();
    test_power_cuts(1u);
    test_power_cuts(TILES_SAMPLE_LONG);
    if (s_failures) {
        printf("test_sampler: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_sampler: ok\n");
    return 0;
}
