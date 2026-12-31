#include "loop_stats.h"

#include <stdbool.h>

#define WINDOW_US 1000000u
#define BOOT_SETTLE_US 1000000u

volatile uint8_t g_tiles_loop_part = 0xFFu;

static bool s_started;
static uint32_t s_boot_us, s_last_us, s_window_start_us;
static uint32_t s_sum_us, s_count, s_max_us;
static uint32_t s_part_from_us, s_part_sum_us[TILES_LOOP_PARTS], s_part_max_us[TILES_LOOP_PARTS];
static tiles_loop_stats_t s_done;

static uint16_t clamp16(uint32_t us) {
    return (uint16_t)(us < 0xFFFFu ? us : 0xFFFFu);
}

void tiles_loop_stats_part(tiles_loop_part_t part, uint32_t now_us) {
    if (part >= TILES_LOOP_PARTS) {
        return;
    }
    g_tiles_loop_part = (uint8_t)(part + 1u < TILES_LOOP_PARTS ? part + 1u : 0u);
    uint32_t took = now_us - s_part_from_us;
    s_part_from_us = now_us;
    s_part_sum_us[part] += took;
    if (took > s_part_max_us[part]) {
        s_part_max_us[part] = took;
    }
}

void tiles_loop_stats_mark(uint32_t now_us) {
    g_tiles_loop_part = 0u;
    if (!s_started) {
        s_started = true;
        s_boot_us = s_last_us = s_window_start_us = s_part_from_us = now_us;
        s_done.boot_ms = now_us / 1000u;
        return;
    }
    uint32_t pass = now_us - s_last_us;
    s_last_us = now_us;
    s_part_from_us = now_us;
    s_sum_us += pass;
    s_count++;
    if (pass > s_max_us) {
        s_max_us = pass;
    }
    if (now_us - s_boot_us > BOOT_SETTLE_US && pass > s_done.max_ever_us) {
        s_done.max_ever_us = pass;
    }
    if (now_us - s_window_start_us >= WINDOW_US) {
        s_done.avg_us = s_count ? s_sum_us / s_count : 0u;
        s_done.max_us = s_max_us;
        s_done.passes = s_count;
        for (uint32_t p = 0; p < TILES_LOOP_PARTS; p++) {
            s_done.part_avg_us[p] = clamp16(s_count ? s_part_sum_us[p] / s_count : 0u);
            s_done.part_max_us[p] = clamp16(s_part_max_us[p]);
            s_part_sum_us[p] = s_part_max_us[p] = 0u;
        }
        s_window_start_us = now_us;
        s_sum_us = s_count = s_max_us = 0u;
    }
}

tiles_loop_stats_t tiles_loop_stats_get(void) {
    return s_done;
}
