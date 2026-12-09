/* Imported wavetables (audio/wt_store.c over audio/slot_store.c) on the
 * computer: a load over a simulated flash plays as a user bank, its
 * frames analysed into the harmonics drawn; a bad CRC or name, a delete
 * and a power cut mid-load leave the slot empty (the classic bank plays);
 * a restart finds it again; the whole bank builds. */

#include "kv_store.h"
#include "wavetable.h"
#include "wt_store.h"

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

#define REGION (TILES_WT_STORE_SLOTS * TILES_WT_STORE_SLOT_BYTES)
static uint8_t g_flash[REGION];
static int g_ops_until_cut = -1; /* -1: never */

static bool alive(void) {
    if (g_ops_until_cut == 0) {
        return false;
    }
    if (g_ops_until_cut > 0) {
        g_ops_until_cut--;
    }
    return true;
}
static bool sim_read(uint32_t o, uint8_t *b, uint32_t n) {
    memcpy(b, &g_flash[o], n);
    return true;
}
static bool sim_erase(uint32_t o) {
    if (!alive()) {
        return false;
    }
    memset(&g_flash[o], 0xFF, TILES_SAMPLE_SECTOR_BYTES);
    return true;
}
static bool sim_program(uint32_t o, const uint8_t *b) {
    if (!alive()) {
        return false;
    }
    for (uint32_t i = 0; i < TILES_SAMPLE_PAGE_BYTES; i++) {
        g_flash[o + i] &= b[i];
    }
    return true;
}
static const tiles_sample_flash_ops_t OPS = {sim_read, sim_erase, sim_program};

/* Frame f: a sine at harmonic f + 1. */
static uint8_t s_table[TILES_WT_STORE_BYTES];
static void make_table(void) {
    for (uint32_t f = 0; f < TILES_WT_FRAMES; f++) {
        for (uint32_t i = 0; i < TILES_WT_STORE_FRAME_SAMPLES; i++) {
            float v = sinf(6.2831853f * (float)((f + 1u) * i) / (float)TILES_WT_STORE_FRAME_SAMPLES);
            int16_t s = (int16_t)(v * 30000.0f);
            uint32_t at = 2u * (f * TILES_WT_STORE_FRAME_SAMPLES + i);
            s_table[at] = (uint8_t)s;
            s_table[at + 1u] = (uint8_t)((uint16_t)s >> 8);
        }
    }
}

static tiles_sample_result_t load(uint8_t slot, uint32_t crc, const char *name) {
    tiles_sample_result_t r = tiles_wt_store_begin(slot, crc, name);
    for (uint32_t done = 0; r == TILES_SAMPLE_OK && done < TILES_WT_STORE_BYTES;) {
        uint32_t n = TILES_WT_STORE_BYTES - done < 333u ? TILES_WT_STORE_BYTES - done : 333u; /* odd chunks */
        r = tiles_wt_store_write(&s_table[done], n);
        done += n;
    }
    return r == TILES_SAMPLE_OK ? tiles_wt_store_finish() : r;
}

static float s_scratch[TILES_WT_SCRATCH_FLOATS];
static tiles_wt_spectrum_t s_spectrum;
static tiles_wt_bank_t s_bank;

static void design_user(void *ctx, uint32_t frame, tiles_wt_spectrum_t *spectrum) {
    tiles_wt_design(*(const uint32_t *)ctx, frame, spectrum, s_scratch);
}

int main(void) {
    const uint32_t bank = TILES_WT_USER_FIRST;
    make_table();
    uint32_t crc = tiles_kv_crc32(0u, s_table, sizeof(s_table));
    memset(g_flash, 0xFF, sizeof(g_flash));
    tiles_wt_store_init(&OPS);
    CHECK(tiles_wt_bank_id_valid(bank) && !tiles_wt_bank_id_valid(TILES_WT_BANK_COUNT) &&
              !tiles_wt_bank_id_valid(TILES_WT_BANK_IDS),
          "bank numbers");
    CHECK(tiles_wt_bank_playable(bank) == TILES_WT_BANK_CLASSIC && tiles_wt_bank_name(bank)[0] == '\0',
          "an empty user bank isn't the classic one");

    uint32_t gen = tiles_wt_bank_gen(bank);
    CHECK(load(0u, crc, "harmonic-steps") == TILES_SAMPLE_OK, "load");
    CHECK(tiles_wt_bank_playable(bank) == bank && tiles_wt_bank_gen(bank) != gen, "a load doesn't play");
    CHECK(strcmp(tiles_wt_bank_name(bank), "harmoni") == 0, "name '%s'", tiles_wt_bank_name(bank));
    for (uint32_t f = 0; f < TILES_WT_FRAMES; f++) {
        tiles_wt_design(bank, f, &s_spectrum, s_scratch);
        uint32_t loudest = 0;
        for (uint32_t h = 1; h < TILES_WT_TOP_HARMONICS; h++) {
            loudest = s_spectrum.amp[h] > s_spectrum.amp[loudest] ? h : loudest;
        }
        CHECK(loudest == f, "frame %u: harmonic %u loudest, drawn %u", f, loudest + 1u, f + 1u);
    }
    tiles_wt_build(&s_bank, design_user, (void *)&bank, &s_spectrum, s_scratch);
    int16_t peak = 0;
    for (uint32_t i = 0; i < TILES_WT_FRAME_SAMPLES * TILES_WT_FRAMES; i++) {
        peak = s_bank.data[i] > peak ? s_bank.data[i] : peak;
    }
    CHECK(isfinite(s_bank.gain) && s_bank.gain > 0.0f && peak > 16000, "the bank didn't build (peak %d)", peak);

    tiles_wt_store_init(&OPS); /* a restart finds it */
    tiles_sample_info_t info;
    CHECK(tiles_wt_store_info(0u, &info) && strcmp(info.name, "harmonic-steps") == 0, "lost on a restart");
    CHECK(!tiles_wt_store_info(1u, &info), "slot 2 filled from nowhere");

    CHECK(load(1u, crc ^ 1u, "bad") == TILES_SAMPLE_ERR_CRC && !tiles_wt_store_info(1u, &info), "a bad CRC kept");
    CHECK(tiles_wt_bank_playable(bank + 1u) == TILES_WT_BANK_CLASSIC, "a failed load plays");
    CHECK(tiles_wt_store_begin(1u, crc, "has space") == TILES_SAMPLE_ERR_INFO, "a name with a space");
    CHECK(tiles_wt_store_begin(8u, crc, "x") == TILES_SAMPLE_ERR_SLOT, "slot 9");

    gen = tiles_wt_bank_gen(bank);
    CHECK(tiles_wt_store_delete(0u) == TILES_SAMPLE_OK, "delete");
    CHECK(tiles_wt_bank_playable(bank) == TILES_WT_BANK_CLASSIC && tiles_wt_bank_gen(bank) != gen, "deleted plays");
    tiles_wt_store_init(&OPS);
    CHECK(!tiles_wt_store_info(0u, &info), "a deleted wavetable came back");

    /* A power cut at every step of a load: after it, the slot is empty or whole. */
    for (int cut = 0; cut < 80; cut++) {
        g_ops_until_cut = cut;
        (void)load(2u, crc, "cut");
        g_ops_until_cut = -1;
        tiles_wt_store_init(&OPS);
        if (tiles_wt_store_info(2u, &info)) {
            CHECK(memcmp(&g_flash[2u * TILES_WT_STORE_SLOT_BYTES + TILES_SAMPLE_HEADER_BYTES], s_table,
                         sizeof(s_table)) == 0,
                  "cut %d: a slot read as filled holds something else", cut);
        }
        (void)tiles_wt_store_delete(2u);
    }

    tiles_wt_store_init(NULL); /* no storage: every user bank empty */
    CHECK(tiles_wt_bank_playable(bank) == TILES_WT_BANK_CLASSIC, "no storage still plays a user bank");
    CHECK(tiles_wt_store_begin(0u, crc, "x") == TILES_SAMPLE_ERR_NO_STORAGE, "a load with no storage");
    if (s_failures) {
        printf("wt_store: %d failures\n", s_failures);
        return 1;
    }
    printf("wt_store: all tests pass\n");
    return 0;
}
