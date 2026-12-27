#include "hall.h"

#include "board_pins.h"
#include "pad_config.h"
#include "rest_guard.h"

#include "tca9548a.h"
#include "tmag5273.h"

#include "touch.h"

#include "pico/time.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static tiles_tca9548a_t s_hall_muxes[TILES_NUM_HALL_MUXES]; /* index 0/1/2 = mux 1/2/3 */
static bool s_pad_init_ok[TILES_NUM_PADS];
static tiles_hall_sample_t s_pad_sample[TILES_NUM_PADS];
/* Each pad's rest Z and the rules that keep it true (rest_guard.h). */
static tiles_rest_guard_t s_rest[TILES_NUM_PADS];
static uint8_t s_scan_cursor;
/* The one Hall channel left open (mux index 0-2, -1 = none or unknown):
 * a read switches channels instead of closing all three muxes before and
 * after (six writes a read). Every sensor sits at 0x35 behind a mux, and
 * no other device on I2C0 uses that address, so one open channel is safe
 * between reads. */
static int8_t s_open_mux = -1;
static uint8_t s_open_channel;
/* Sensor upkeep (tiles_hall_scan()): consecutive failed reads per pad, the
 * next config check, the next retry of a dead sensor, and counts for INFO. */
static uint8_t s_pad_fail_streak[TILES_NUM_PADS];
static uint8_t s_check_cursor;
static uint32_t s_next_check_ms;
static uint32_t s_next_retry_ms;
static uint32_t s_reinits;
static uint32_t s_boot_us; /* init and the boot recapture */
#define HALL_FAIL_LIMIT 10u   /* failed reads in a row: the sensor is retried */
#define HALL_CHECK_MS 250u    /* one pad's config checked: each every ~6 s */
#define HALL_RETRY_MS 2000u   /* one dead sensor retried */
/* Release follow-up (hall.h): touched last call, and when a released pad
 * stops being read every call (0 = not following). */
static bool s_pad_was_touched[TILES_NUM_PADS];
static uint32_t s_pad_follow_until_ms[TILES_NUM_PADS];
/* Live tuning applied here (tune.h): the averaging every sensor has, and
 * each pad's depth gain from its rest field with what it was worked out
 * from. */
static uint32_t s_applied_averaging;
static float s_gain[TILES_NUM_PADS];
static float s_gain_exponent = -1.0f;
static int16_t s_gain_baseline[TILES_NUM_PADS];

/* Pressed keys (follow_key()), a bit per pad: seen up since its last press,
 * and read past the strike depth once. */
static uint32_t s_key_up;
static uint32_t s_key_deep;

static int mux_index_for_addr(uint8_t mux_i2c_addr) {
    if (mux_i2c_addr == TILES_I2C0_ADDR_HALL_MUX1) {
        return 0;
    }
    if (mux_i2c_addr == TILES_I2C0_ADDR_HALL_MUX2) {
        return 1;
    }
    if (mux_i2c_addr == TILES_I2C0_ADDR_HALL_MUX3) {
        return 2;
    }
    return -1;
}

static void disable_all_hall_muxes(void) {
    for (uint8_t i = 0; i < TILES_NUM_HALL_MUXES; i++) {
        tiles_tca9548a_disable_all(&s_hall_muxes[i]);
    }
    s_open_mux = -1;
}

/* Opens this pad's channel, closing the one open on another mux first, so
 * at most one channel across the three muxes is ever open. A failed write
 * closes everything (the state is unknown). */
static bool select_pad(const tiles_pad_config_t *cfg) {
    int idx = mux_index_for_addr(cfg->hall.mux_i2c_addr);
    if (idx < 0) {
        return false;
    }
    if (s_open_mux == idx && s_open_channel == cfg->hall.mux_channel) {
        return true;
    }
    if (s_open_mux >= 0 && s_open_mux != idx && !tiles_tca9548a_disable_all(&s_hall_muxes[s_open_mux])) {
        disable_all_hall_muxes();
        return false;
    }
    s_open_mux = -1;
    if (!tiles_tca9548a_select_channel(&s_hall_muxes[idx], cfg->hall.mux_channel)) {
        disable_all_hall_muxes();
        return false;
    }
    s_open_mux = (int8_t)idx;
    s_open_channel = cfg->hall.mux_channel;
    return true;
}

static void store_read(uint8_t pad_index, bool ok) {
    if (ok) {
        s_pad_sample[pad_index].sample_time_ms = to_ms_since_boot(get_absolute_time());
        s_pad_fail_streak[pad_index] = 0u;
    } else {
        disable_all_hall_muxes();
        if (s_pad_fail_streak[pad_index] < 255u) {
            s_pad_fail_streak[pad_index]++;
        }
    }
    s_pad_sample[pad_index].valid = ok;
}

/* Selects and reads one pad (its channel stays open); stores the
 * timestamped sample. X/Y too for a touched key (tilt); Z only at rest. */
static void read_pad(uint8_t pad_index /* 0-23 */, bool with_tilt) {
    const tiles_pad_config_t *cfg = board_pad_config((uint8_t)(pad_index + 1u));
    if (cfg == NULL || !select_pad(cfg)) {
        s_pad_sample[pad_index].valid = false;
        return;
    }

    tiles_tmag5273_t dev = {.bus = i2c0, .addr = cfg->hall.sensor_i2c_addr};
    bool ok;
    if (with_tilt) {
        tiles_tmag5273_sample_t raw;
        ok = tiles_tmag5273_read_xyz(&dev, &raw);
        if (ok) {
            s_pad_sample[pad_index].x = raw.x;
            s_pad_sample[pad_index].y = raw.y;
            s_pad_sample[pad_index].z = raw.z;
        }
    } else {
        ok = tiles_tmag5273_read_z(&dev, &s_pad_sample[pad_index].z);
    }
    store_read(pad_index, ok);
}

/* Identifies and configures one pad's sensor; true if it answered. */
static bool setup_sensor(uint8_t pad_index) {
    const tiles_pad_config_t *cfg = board_pad_config((uint8_t)(pad_index + 1u));
    if (cfg == NULL || !select_pad(cfg)) {
        return false;
    }
    tiles_tmag5273_t dev;
    return tiles_tmag5273_identify(i2c0, cfg->hall.sensor_i2c_addr) &&
           tiles_tmag5273_init(&dev, i2c0, cfg->hall.sensor_i2c_addr, (uint8_t)tiles_tune()->sensor_averaging);
}

/* After each read: a key past the strike depth twice in a row, toward the
 * sensor (a stronger field) and seen up since its last press, is pressed
 * until it comes up, finger sensed or not (touch.h). One with no finger
 * sensed for key.pressed_dropout_ms isn't a finger's: let go, and its rest
 * guard takes over. */
static void follow_key(uint8_t i, uint32_t now_ms) {
    uint8_t pad = (uint8_t)(i + 1u);
    uint32_t bit = 1u << i, longest = tiles_tune()->pressed_dropout_ms;
    if (!s_pad_sample[i].valid) {
        if (s_pad_fail_streak[i] >= HALL_FAIL_LIMIT) {
            tiles_touch_set_key(pad, false);
        }
        return;
    }
    uint16_t depth = tiles_hall_get_depth(pad);
    if (depth < TILES_HALL_KEY_UP_DEPTH) {
        s_key_up |= bit;
        s_key_deep &= ~bit;
        tiles_touch_set_key(pad, false);
        return;
    }
    if (tiles_touch_key_pressed(pad)) {
        if (!tiles_touch_is_sensed(pad) && now_ms - tiles_touch_seen_ms(pad) >= longest) {
            tiles_touch_set_key(pad, false);
        }
        return;
    }
    bool closer = abs(s_pad_sample[i].z) > abs(s_rest[i].baseline);
    if ((s_key_up & bit) == 0u || !closer || longest == 0u || (float)depth < tiles_tune()->strike_depth) {
        s_key_deep &= ~bit;
    } else if ((s_key_deep & bit) == 0u) {
        s_key_deep |= bit;
        s_pad_follow_until_ms[i] = (now_ms + TILES_HALL_RELEASE_FOLLOW_MS) | 1u; /* read again next pass */
    } else {
        s_key_up &= ~bit;
        s_key_deep &= ~bit;
        tiles_touch_set_key(pad, true);
    }
}

/* For a pad just read by the background pass (untouched): its rest guard
 * drifts, re-zeroes or confirms (rest_guard.h). */
static void update_rest_guard(uint8_t pad_index) {
    if (!s_pad_init_ok[pad_index] || !s_pad_sample[pad_index].valid) {
        return;
    }
    tiles_rest_guard_t *g = &s_rest[pad_index];
    if (tiles_touch_is_touched((uint8_t)(pad_index + 1u))) {
        tiles_rest_guard_touched(g);
        return;
    }
    bool was_confirmed = g->confirmed;
    int16_t old = g->baseline;
    if (tiles_rest_guard_untouched(g, s_pad_sample[pad_index].z, s_pad_sample[pad_index].sample_time_ms)) {
        printf("[hall] pad %u %s (rest moved %d)\n", (unsigned)(pad_index + 1u),
               was_confirmed ? "re-zeroed" : "confirmed at rest", (int)(g->baseline - old));
    }
}

bool tiles_hall_init(void) {
    tiles_tca9548a_init(&s_hall_muxes[0], i2c0, TILES_I2C0_ADDR_HALL_MUX1);
    tiles_tca9548a_init(&s_hall_muxes[1], i2c0, TILES_I2C0_ADDR_HALL_MUX2);
    tiles_tca9548a_init(&s_hall_muxes[2], i2c0, TILES_I2C0_ADDR_HALL_MUX3);
    disable_all_hall_muxes();

    bool all_ok = true;
    s_scan_cursor = 0;

    uint32_t start_us = time_us_32();
    s_applied_averaging = tiles_tune()->sensor_averaging;
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        s_gain[i] = 1.0f;
        s_pad_sample[i] = (tiles_hall_sample_t){0};
        s_pad_fail_streak[i] = 0u;
        tiles_rest_guard_set(&s_rest[i], 0, true);
        bool ok = setup_sensor(i);
        /* Baseline: this pad is assumed at rest now (see the header); the
         * rest guard repairs it if it wasn't. */
        if (ok) {
            read_pad(i, true);
            if (s_pad_sample[i].valid) {
                tiles_rest_guard_set(&s_rest[i], s_pad_sample[i].z, true);
            }
        }
        s_pad_init_ok[i] = ok;
        all_ok = all_ok && ok;
    }
    disable_all_hall_muxes();
    s_boot_us += time_us_32() - start_us;
    s_next_retry_ms = to_ms_since_boot(get_absolute_time()) + HALL_RETRY_MS;
    return all_ok;
}

bool tiles_hall_last_init_ok(uint8_t logical_pad) {
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS) {
        return false;
    }
    return s_pad_init_ok[logical_pad - 1u];
}

/* Sensor upkeep, only with no pad touched (a retry or re-setup can take
 * about a millisecond): a pad whose reads keep failing is set aside and,
 * like one that never set up, retried every HALL_RETRY_MS; and every
 * HALL_CHECK_MS one pad's config is checked, since a sensor that lost
 * power still answers but stops measuring. */
static void sensor_upkeep(uint32_t now_ms) {
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        if (tiles_touch_is_touched((uint8_t)(i + 1u))) {
            return;
        }
    }
    if (tiles_tune()->sensor_averaging != s_applied_averaging) {
        /* Live tuning changed the averaging: every sensor, at once. */
        s_applied_averaging = tiles_tune()->sensor_averaging;
        for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
            const tiles_pad_config_t *cfg = board_pad_config((uint8_t)(i + 1u));
            if (s_pad_init_ok[i] && cfg != NULL && select_pad(cfg)) {
                tiles_tmag5273_t dev = {.bus = i2c0, .addr = cfg->hall.sensor_i2c_addr};
                tiles_tmag5273_set_averaging(&dev, (uint8_t)s_applied_averaging);
            }
        }
    }
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        if (s_pad_init_ok[i] && s_pad_fail_streak[i] >= HALL_FAIL_LIMIT) {
            s_pad_init_ok[i] = false;
            printf("[hall] pad %u stopped answering; retrying\n", (unsigned)(i + 1u));
        }
    }
    if ((int32_t)(now_ms - s_next_retry_ms) >= 0) {
        s_next_retry_ms = now_ms + HALL_RETRY_MS;
        for (uint8_t n = 0; n < TILES_NUM_PADS; n++) {
            uint8_t i = (uint8_t)((s_check_cursor + n) % TILES_NUM_PADS);
            if (s_pad_init_ok[i]) {
                continue;
            }
            if (setup_sensor(i)) {
                read_pad(i, false);
                if (s_pad_sample[i].valid) {
                    s_pad_init_ok[i] = true;
                    tiles_rest_guard_set(&s_rest[i], s_pad_sample[i].z, true); /* untouched: at rest */
                    s_reinits++;
                    printf("[hall] pad %u sensor back\n", (unsigned)(i + 1u));
                }
            } else {
                disable_all_hall_muxes();
            }
            break; /* one a time */
        }
    }
    if ((int32_t)(now_ms - s_next_check_ms) >= 0) {
        s_next_check_ms = now_ms + HALL_CHECK_MS;
        uint8_t i = s_check_cursor;
        s_check_cursor = (uint8_t)((s_check_cursor + 1u) % TILES_NUM_PADS);
        const tiles_pad_config_t *cfg = board_pad_config((uint8_t)(i + 1u));
        if (!s_pad_init_ok[i] || cfg == NULL || !select_pad(cfg)) {
            return;
        }
        tiles_tmag5273_t dev = {.bus = i2c0, .addr = cfg->hall.sensor_i2c_addr};
        if (!tiles_tmag5273_config_ok(&dev)) {
            if (tiles_tmag5273_init(&dev, i2c0, cfg->hall.sensor_i2c_addr, (uint8_t)s_applied_averaging)) {
                s_reinits++;
                printf("[hall] pad %u sensor had reset; set up again\n", (unsigned)(i + 1u));
            } else {
                disable_all_hall_muxes();
                s_pad_init_ok[i] = false;
            }
        }
    }
}

static int compare_u16(const void *a, const void *b) {
    return (int)*(const uint16_t *)a - (int)*(const uint16_t *)b;
}

/* Each pad's depth gain, (median rest |Bz| / its own)^key.depth_gain, worked
 * out again when the exponent or a rest baseline changes. A dipole's depth
 * for the same travel grows with its field (about the 1-1.33 power), so
 * this evens out pads whose magnets sit higher or are weaker. */
static void update_depth_gains(void) {
    float exponent = tiles_tune()->depth_gain;
    bool changed = exponent != s_gain_exponent;
    for (uint8_t i = 0; i < TILES_NUM_PADS && !changed; i++) {
        changed = s_pad_init_ok[i] && s_rest[i].baseline != s_gain_baseline[i];
    }
    if (!changed) {
        return;
    }
    s_gain_exponent = exponent;
    uint16_t rest[TILES_NUM_PADS];
    uint8_t n = 0u;
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        s_gain_baseline[i] = s_rest[i].baseline;
        if (s_pad_init_ok[i] && s_rest[i].baseline != 0) {
            rest[n++] = (uint16_t)abs(s_rest[i].baseline);
        }
    }
    if (n == 0u) {
        return;
    }
    qsort(rest, n, sizeof(rest[0]), compare_u16);
    float median = (float)rest[n / 2u];
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        float own = (float)abs(s_rest[i].baseline);
        float gain = (exponent > 0.0f && own > 0.0f) ? powf(median / own, exponent) : 1.0f;
        s_gain[i] = gain < 0.5f ? 0.5f : (gain > 2.5f ? 2.5f : gain);
    }
}

/* The next pad for the background pass (untouched, initialized); false if none. */
static bool next_background_pad(uint8_t *pad_index) {
    for (uint8_t attempts = 0; attempts < TILES_NUM_PADS; attempts++) {
        uint8_t i = s_scan_cursor;
        s_scan_cursor = (uint8_t)((s_scan_cursor + 1u) % TILES_NUM_PADS);
        /* Touched: covered by the priority pass. */
        if (s_pad_init_ok[i] && !tiles_touch_is_touched((uint8_t)(i + 1u))) {
            *pad_index = i;
            return true;
        }
    }
    return false;
}

static uint8_t s_ahead_pad; /* 1-24 = its read is started, 0 = none */

void tiles_hall_read_ahead(void) {
    uint8_t i;
    if (s_ahead_pad != 0u || !next_background_pad(&i)) {
        return;
    }
    const tiles_pad_config_t *cfg = board_pad_config((uint8_t)(i + 1u));
    if (cfg == NULL || !select_pad(cfg)) {
        s_pad_sample[i].valid = false;
        return;
    }
    tiles_tmag5273_read_z_start(&(tiles_tmag5273_t){.bus = i2c0, .addr = cfg->hall.sensor_i2c_addr});
    s_ahead_pad = (uint8_t)(i + 1u);
}

void tiles_hall_scan(void) {
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    update_depth_gains();
    uint8_t background = s_ahead_pad;
    s_ahead_pad = 0u;
    if (background != 0u) {
        uint8_t i = (uint8_t)(background - 1u);
        store_read(i, tiles_tmag5273_read_z_finish(&(tiles_tmag5273_t){.bus = i2c0}, &s_pad_sample[i].z));
        update_rest_guard(i);
        follow_key(i, now_ms);
    }
    /* Priority pass: every touched, initialized pad is read this call, and
     * every pad just released until its key reads up (see hall.h). */
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        uint8_t pad = (uint8_t)(i + 1u);
        bool touched = tiles_touch_is_touched(pad);
        if (s_pad_was_touched[i] && !touched) {
            s_pad_follow_until_ms[i] = now_ms + TILES_HALL_RELEASE_FOLLOW_MS;
            if (s_pad_follow_until_ms[i] == 0u) {
                s_pad_follow_until_ms[i] = 1u;
            }
        }
        s_pad_was_touched[i] = touched;
        bool following = !touched && s_pad_follow_until_ms[i] != 0u;
        if (following && (int32_t)(now_ms - s_pad_follow_until_ms[i]) >= 0) {
            s_pad_follow_until_ms[i] = 0u;
            following = false;
        }
        if (!s_pad_init_ok[i] || (!touched && !following)) {
            continue;
        }
        read_pad(i, true);
        follow_key(i, now_ms);
        if (following && tiles_hall_get_depth(pad) < TILES_HALL_KEY_UP_DEPTH) {
            s_pad_follow_until_ms[i] = 0u; /* key is up: back to the round-robin */
        }
    }

    /* Background pass: one untouched, initialized pad per call, unless it was read ahead. */
    uint8_t pad_index;
    if (background == 0u && next_background_pad(&pad_index)) {
        read_pad(pad_index, false);
        update_rest_guard(pad_index);
        follow_key(pad_index, now_ms);
    }
    sensor_upkeep(now_ms);
}

tiles_hall_sample_t tiles_hall_get_sample(uint8_t logical_pad) {
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS) {
        return (tiles_hall_sample_t){0};
    }
    return s_pad_sample[logical_pad - 1u];
}

bool tiles_hall_recapture_baseline(void) {
    uint32_t start_us = time_us_32();
    bool all_ok = true;
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        if (!s_pad_init_ok[i]) {
            continue;
        }
        read_pad(i, true);
        if (!s_pad_sample[i].valid) {
            all_ok = false;
        } else if (tiles_touch_is_touched((uint8_t)(i + 1u))) {
            /* A finger on it: this reading may be pressed. Keep the old
             * baseline, untrusted, until the pad is seen at rest. */
            tiles_rest_guard_set(&s_rest[i], s_rest[i].baseline, false);
        } else {
            tiles_rest_guard_set(&s_rest[i], s_pad_sample[i].z, true);
        }
    }
    s_boot_us += time_us_32() - start_us;
    return all_ok;
}

uint16_t tiles_hall_get_depth(uint8_t logical_pad) {
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS) {
        return 0u;
    }
    uint8_t i = (uint8_t)(logical_pad - 1u);
    if (!s_pad_init_ok[i] || !s_pad_sample[i].valid) {
        return 0u;
    }
    uint16_t depth = tiles_rest_guard_depth(&s_rest[i], s_pad_sample[i].z);
    if (s_gain[i] == 1.0f) {
        return depth;
    }
    float scaled = (float)depth * s_gain[i] + 0.5f;
    return (uint16_t)(scaled < 65535.0f ? scaled : 65535.0f);
}

float tiles_hall_get_depth_gain(uint8_t logical_pad) {
    return (logical_pad >= 1u && logical_pad <= TILES_NUM_PADS) ? s_gain[logical_pad - 1u] : 1.0f;
}

bool tiles_hall_get_rest(uint8_t logical_pad, int16_t *baseline_z, bool *confirmed) {
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS || !s_pad_init_ok[logical_pad - 1u]) {
        return false;
    }
    *baseline_z = s_rest[logical_pad - 1u].baseline;
    *confirmed = s_rest[logical_pad - 1u].confirmed;
    return true;
}

tiles_hall_rest_info_t tiles_hall_get_rest_info(void) {
    tiles_hall_rest_info_t info = {0u, 0u, s_reinits, 0u, s_boot_us / 1000u};
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        info.rezeros += s_rest[i].rezeros;
        if (s_pad_init_ok[i] && !s_rest[i].confirmed) {
            info.unconfirmed++;
        }
        if (!s_pad_init_ok[i]) {
            info.dead++;
        }
    }
    return info;
}
