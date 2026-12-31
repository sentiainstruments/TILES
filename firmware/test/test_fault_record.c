/* diagnostics/fault_record.c: what a crash leaves in flash comes back, a
 * version 2 record's too, and its words for INFO fit a line. */
#include "fault_record.h"
#include "loop_stats.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t s_flash[2][4096];
static bool rd(uint8_t slot, uint32_t at, uint8_t *buf, uint32_t len) { memcpy(buf, &s_flash[slot][at], len); return true; }
static bool er(uint8_t slot) { memset(s_flash[slot], 0xFF, sizeof(s_flash[slot])); return true; }
static bool pr(uint8_t slot, uint32_t at, const uint8_t *buf, uint32_t len) {
    for (uint32_t i = 0; i < len; i++) s_flash[slot][at + i] &= buf[i];
    return true;
}
static const tiles_kv_ops_t k_ops = {rd, er, pr};

#define TEXT 117u /* INFO's 128 less "fault.saved_" */
static const char *line(const tiles_fault_doing_t *d, uint8_t i) {
    static char text[400];
    char cut[TEXT];
    assert(tiles_fault_doing_text(d, i, text, sizeof(text)) && strlen(text) < TEXT);
    assert(tiles_fault_doing_text(d, i, cut, sizeof(cut)) && strcmp(cut, text) == 0);
    return text;
}

int main(void) {
    tiles_kv_t kv;
    tiles_fault_saved_t in, out;
    memset(s_flash, 0xFF, sizeof(s_flash));
    tiles_kv_init(&kv, &k_ops);
    assert(!tiles_fault_saved_read(&kv, &out) && out.count == 0u); /* blank flash */

    /* 1. a version 2 record (it ends where `doing` starts): read, and nothing said of what it was doing */
    memset(&in, 0xA5, sizeof(in));
    in.count = 3u;
    in.fault.pc = 0x2000F376u;
    strcpy(in.firmware, "alpha.7");
    assert(offsetof(tiles_fault_saved_t, doing) == 164u);
    assert(tiles_kv_write(&kv, (const uint8_t *)&in, 164u, 2u) == TILES_KV_OK);
    assert(tiles_fault_saved_read(&kv, &out));
    assert(memcmp(&out, &in, 164u) == 0 && out.doing.known == 0u);
    char text[TEXT];
    assert(!tiles_fault_doing_text(&out.doing, 0u, text, sizeof(text)));

    /* 2. today's */
    uint64_t up_us = 5132ull * 1000000u + 250000u;
    in.doing = (tiles_fault_doing_t){.known = 1u, .up_us = {(uint32_t)up_us, (uint32_t)(up_us >> 32)}, .wrote_ms = 5120001u,
                                     .idle_s = 3u, .temp_c10 = 312, .vreg_mv = 1250u, .sounds = {12u, 45u, 97u, 144u},
                                     .load_pct = 55u, .voices = 4u, .drums = 1u, .mode = 7u, .power = 0u,
                                     .part = TILES_LOOP_HALL, .dips = 0u, .flags = TILES_DOING_STANDALONE};
    assert(tiles_kv_write(&kv, (const uint8_t *)&in, sizeof(in), TILES_FAULT_SAVED_VERSION) == TILES_KV_OK);
    assert(tiles_fault_saved_read(&kv, &out) && memcmp(&out, &in, sizeof(in)) == 0);
    assert(strcmp(line(&out.doing, 0u), "doing=up 5132 s, untouched 3 s, in hall, saved 12 s before") == 0);
    assert(strcmp(line(&out.doing, 1u), "power=usb_only, 1250 mV, dips none, 31.2 C") == 0);
    assert(strcmp(line(&out.doing, 2u), "sound=standalone mode 7, load 55 %, voices 4, drums 1, sounds 12,45,97,144") == 0);
    assert(!tiles_fault_doing_text(&out.doing, 3u, text, sizeof(text)));

    /* 3. the longest of each still fits; every part has its name; past 71 minutes and 49 days */
    tiles_fault_doing_t d = in.doing;
    for (uint8_t p = 0; p < TILES_LOOP_PARTS; p++) {
        d.part = p;
        (void)line(&d, 0u);
    }
    assert(strstr(line(&d, 0u), "in haptics") != NULL);
    d.part = TILES_LOOP_EXPRESSION;
    d.up_us[0] = d.up_us[1] = 0xFFFFFFFFu;
    d.idle_s = 0xFFFFu;
    d.wrote_ms = 1u;
    (void)line(&d, 0u);
    d.part = TILES_DOING_PART_BOOT;
    d.wrote_ms = 0u;
    assert(strstr(line(&d, 0u), "in start-up, nothing saved") != NULL);
    d.flags = 0xFFu;
    assert(strstr(line(&d, 0u), ", saving") != NULL);
    d.dips = 0xFu;
    d.power = 2u;
    d.temp_c10 = -5;
    d.vreg_mv = 0xFFFFu;
    assert(strcmp(line(&d, 1u), "power=usb_and_external, 65535 mV, dips 0,1,2,3, -0.5 C") == 0);
    d.power = 9u;
    assert(strstr(line(&d, 1u), "power=unknown") != NULL);
    d.load_pct = d.voices = d.drums = d.mode = 255u;
    memset(d.sounds, 255, sizeof(d.sounds));
    assert(strstr(line(&d, 2u), "computer sound") != NULL);

    /* 4. a version nobody here writes, or a wrong length: none, all zero */
    assert(tiles_kv_write(&kv, (const uint8_t *)&in, sizeof(in), 9u) == TILES_KV_OK);
    assert(!tiles_fault_saved_read(&kv, &out) && out.count == 0u && out.doing.known == 0u);
    assert(tiles_kv_write(&kv, (const uint8_t *)&in, 160u, 2u) == TILES_KV_OK);
    assert(!tiles_fault_saved_read(&kv, &out) && out.fault.pc == 0u);
    /* forgotten: count 0 */
    in.count = 0u;
    assert(tiles_kv_write(&kv, (const uint8_t *)&in, sizeof(in), TILES_FAULT_SAVED_VERSION) == TILES_KV_OK);
    assert(!tiles_fault_saved_read(&kv, &out));
    puts("fault_record: ok");
    return 0;
}
