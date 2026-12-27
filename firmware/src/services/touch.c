#include "touch.h"

#include "board_pins.h"
#include "pad_config.h"

#include "lighting.h"
#include "mpr121.h"
#include "tune.h"

#include "pico/time.h"

#include <stdio.h>

static tiles_mpr121_t s_touch1; /* TILES_I2C0_ADDR_TOUCH1 */
static tiles_mpr121_t s_touch2; /* TILES_I2C0_ADDR_TOUCH2 */
static bool s_touch1_ok;
static bool s_touch2_ok;
static uint32_t s_sensed; /* bit per pad: its electrode senses a finger */
static uint32_t s_keys;   /* bit per pad: its key is pressed (hall.c) */
static uint32_t s_seen_ms[TILES_NUM_PADS];

/* Upkeep (touch_upkeep()): each controller is checked every
 * TOUCH_CHECK_MS (one register read); one that fails two checks in a row
 * (reset, or never set up) is set up again. Two, so a single bad read
 * can't reset a working controller under the fingers. With no pad touched
 * its charge is checked too, and found again if it no longer fits or the
 * thresholds changed; TOUCH_SEARCHES bad ones in a row: the fixed charge. */
#define TOUCH_CHECK_MS 1000u
#define TOUCH_SEARCHES 3u
static uint32_t s_next_check_ms;
static uint8_t s_failed_checks[2];
static uint8_t s_searches[2];
static uint32_t s_thresholds[2]; /* set in each: touch << 8 | release */
static tiles_touch_info_t s_info;
static void touch_upkeep(uint32_t now_ms);

static uint32_t wanted_thresholds(void) {
    return tiles_tune()->touch_threshold << 8 | tiles_tune()->release_threshold;
}

static bool set_up(uint8_t c) {
    static const uint8_t addrs[2] = {TILES_I2C0_ADDR_TOUCH1, TILES_I2C0_ADDR_TOUCH2};
    bool fixed = s_searches[c] >= TOUCH_SEARCHES;
    s_thresholds[c] = wanted_thresholds();
    return tiles_mpr121_init(c == 0u ? &s_touch1 : &s_touch2, i2c0, addrs[c],
                             fixed ? 0u : (uint8_t)(s_thresholds[c] >> 8), (uint8_t)s_thresholds[c]);
}

bool tiles_touch_init(void) {
    s_touch1_ok = set_up(0u);
    s_touch2_ok = set_up(1u);
    s_sensed = 0u;
    s_keys = 0u;
    return s_touch1_ok && s_touch2_ok;
}

/* This pass's reads: how many are started, and controller 1's result. */
static uint8_t s_ahead;
static uint16_t s_ahead_mask1;
static bool s_ahead_ok1;

static void finish_first(void) {
    s_ahead_mask1 = s_touch1_ok ? tiles_mpr121_touched_finish(&s_touch1, &s_ahead_ok1) : 0u;
    s_ahead_ok1 = s_ahead_ok1 && s_touch1_ok;
}

void tiles_touch_read_ahead(void) {
    if (s_ahead == 0u) {
        if (s_touch1_ok) {
            tiles_mpr121_touched_start(&s_touch1);
        }
        s_ahead = 1u;
    } else if (s_ahead == 1u) {
        finish_first();
        if (s_touch2_ok) {
            tiles_mpr121_touched_start(&s_touch2);
        }
        s_ahead = 2u;
    }
}

void tiles_touch_scan(void) {
    while (s_ahead < 2u) {
        tiles_touch_read_ahead();
    }
    s_ahead = 0u;
    uint16_t mask1 = s_ahead_mask1;
    bool ok1 = s_ahead_ok1;
    bool ok2 = false;
    uint16_t mask2 = s_touch2_ok ? tiles_mpr121_touched_finish(&s_touch2, &ok2) : 0u;
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());

    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        const tiles_pad_config_t *cfg = board_pad_config((uint8_t)(i + 1u));
        if (cfg == NULL) {
            continue;
        }

        bool touched = false;
        if (cfg->touch.mpr121_i2c_addr == TILES_I2C0_ADDR_TOUCH1 && ok1) {
            touched = (mask1 & (1u << cfg->touch.electrode)) != 0;
        } else if (cfg->touch.mpr121_i2c_addr == TILES_I2C0_ADDR_TOUCH2 && ok2) {
            touched = (mask2 & (1u << cfg->touch.electrode)) != 0;
        }

        if (touched) {
            s_sensed |= 1u << i;
            s_seen_ms[i] = now_ms;
        } else {
            s_sensed &= ~(1u << i);
        }
        tiles_lighting_set_pad_press(cfg->logical_pad, tiles_touch_is_touched(cfg->logical_pad) ? 1.0f : 0.0f);
    }
    touch_upkeep(now_ms);
}

static void check_charge(uint8_t c, tiles_mpr121_t *chip, bool *ok) {
    bool failed = false;
    bool fits = s_searches[c] >= TOUCH_SEARCHES || tiles_mpr121_charge_ok(chip, &failed);
    if (fits && s_thresholds[c] == wanted_thresholds()) {
        s_searches[c] = s_searches[c] >= TOUCH_SEARCHES ? s_searches[c] : 0u;
        return;
    }
    if (!fits) {
        s_info.recharges++;
        if (++s_searches[c] >= TOUCH_SEARCHES) {
            s_info.fixed++;
        }
    }
    *ok = set_up(c);
}

static void touch_upkeep(uint32_t now_ms) {
    if ((int32_t)(now_ms - s_next_check_ms) >= 0) {
        s_next_check_ms = now_ms + TOUCH_CHECK_MS;
        tiles_mpr121_t *chips[2] = {&s_touch1, &s_touch2};
        bool *oks[2] = {&s_touch1_ok, &s_touch2_ok};
        for (uint8_t c = 0; c < 2u; c++) {
            if (*oks[c] && tiles_mpr121_running(chips[c])) {
                s_failed_checks[c] = 0u;
                if ((s_sensed | s_keys) == 0u) {
                    check_charge(c, chips[c], oks[c]);
                }
                continue;
            }
            if (*oks[c] && ++s_failed_checks[c] < 2u) {
                continue;
            }
            s_failed_checks[c] = 0u;
            bool was_ok = *oks[c];
            *oks[c] = set_up(c);
            if (*oks[c]) {
                s_info.recoveries++;
                printf("[touch] controller %u %s; set up again\n", (unsigned)c + 1u, was_ok ? "had reset" : "came back");
            }
        }
    }
}

tiles_touch_info_t tiles_touch_get_info(void) {
    return s_info;
}

bool tiles_touch_read_electrode(uint8_t logical_pad, uint16_t *filtered, uint16_t *baseline) {
    const tiles_pad_config_t *cfg = board_pad_config(logical_pad);
    if (cfg == NULL) {
        return false;
    }
    tiles_mpr121_t *chip = cfg->touch.mpr121_i2c_addr == TILES_I2C0_ADDR_TOUCH1 ? &s_touch1 : &s_touch2;
    uint16_t f[12], b[12];
    if (!tiles_mpr121_read_electrodes(chip, f, b)) {
        return false;
    }
    *filtered = f[cfg->touch.electrode];
    *baseline = b[cfg->touch.electrode];
    return true;
}

static bool in(uint32_t pads, uint8_t logical_pad) {
    return logical_pad >= 1u && logical_pad <= TILES_NUM_PADS && ((pads >> (logical_pad - 1u)) & 1u) != 0u;
}

bool tiles_touch_is_touched(uint8_t logical_pad) {
    return in(s_sensed | s_keys, logical_pad);
}

bool tiles_touch_is_sensed(uint8_t logical_pad) {
    return in(s_sensed, logical_pad);
}

bool tiles_touch_key_pressed(uint8_t logical_pad) {
    return in(s_keys, logical_pad);
}

uint32_t tiles_touch_seen_ms(uint8_t logical_pad) {
    return logical_pad >= 1u && logical_pad <= TILES_NUM_PADS ? s_seen_ms[logical_pad - 1u] : 0u;
}

bool tiles_touch_is_held(uint8_t logical_pad) {
    if (tiles_touch_is_touched(logical_pad)) {
        return true;
    }
    uint32_t seen = tiles_touch_seen_ms(logical_pad); /* 0: never */
    return seen != 0u && to_ms_since_boot(get_absolute_time()) - seen < tiles_tune()->touch_dropout_ms;
}

void tiles_touch_set_key(uint8_t logical_pad, bool pressed) {
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS || pressed == tiles_touch_key_pressed(logical_pad)) {
        return;
    }
    uint32_t bit = 1u << (logical_pad - 1u);
    s_keys ^= bit;
    if (pressed && (s_sensed & bit) == 0u) {
        s_info.by_key++;
        s_seen_ms[logical_pad - 1u] = to_ms_since_boot(get_absolute_time());
    }
}
