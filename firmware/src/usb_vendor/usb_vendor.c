#include "usb_vendor.h"

#include "bend_core.h"
#include "board/unit_id.h"
#include "board_pins.h"
#include "buttons.h"
#include "content.h"
#include "controls.h"
#include "deck.h"
#include "device_mode.h"
#include "diagnostics/capture.h"
#include "diagnostics/boot_stage.h"
#include "diagnostics/chip.h"
#include "diagnostics/fault.h"
#include "diagnostics/loop_stats.h"
#include "drum_seq.h"
#include "expression.h"
#include "hall.h"
#include "i2c_bus.h"
#include "haptics.h"
#include "lighting.h"
#include "menu_order.h"
#include "midi_clock.h"
#include "midi_in.h"
#include "note_map.h"
#include "op_mode.h"
#include "parse_float.h"
#include "play_state.h"
#include "power.h"
#include "product_identity.h"
#include "fm_bank.h"
#include "sample_store.h"
#include "wt_store.h"
#include "mode_overrides.h"
#include "settings.h"
#include "settings_persist.h"
#include "storage_flash.h"
#include "touch.h"
#include "audio_engine.h"
#include "fx_memory.h"
#include "fx.h"
#include "master.h"
#include "presets.h"
#include "kv_store.h"
#include "flash_staging.h"
#include "i2s_out.h"
#include "usb_audio.h"
#include "usb_device.h"
#include "tune.h"

#include "tusb.h"

#include "hardware/gpio.h"
#include "hardware/structs/m33.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/time.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define USB_VENDOR_LINE_MAX 128u
/* A streamed listing row: SCHEMA's mode.<mode>.scale.name rows, every scale
 * named, run ~375 characters. */
#define USB_VENDOR_ROW_MAX 512u

/* Replies are queued here and drained into the 64-byte TinyUSB FIFO as it
 * has room (pump_out()); the next command is read only once the previous
 * reply is fully sent. Listings that can outgrow it (LIST, SCHEMA -- ~5 KB
 * with the colour rows -- SCALES, CONTENT LIST, PRESET LIST) are streamed instead: rows
 * are added as the buffer drains (fill_listing()), so their size is
 * unbounded. Single replies (INFO, ~3 KB with tags) are built whole. */
#define USB_VENDOR_OUT_MAX 4096u

static char s_rx_line[USB_VENDOR_LINE_MAX];
static size_t s_rx_len;

/* SAMPLE BEGIN switches the input to raw audio bytes until the announced
 * count has arrived (a failed load keeps taking them, so nothing is read
 * as a command). Up to 4 KB per pass (16 page programs and one sector
 * erase, ~55 ms), pumping USB for up to 6 ms to get it: one 64-byte packet
 * per pass would take 9 s a slot. A sender silent this long is dropped. */
#define USB_VENDOR_RAW_PER_PASS 4096u
#define USB_VENDOR_RAW_PASS_US 6000u
#define USB_VENDOR_RAW_TIMEOUT_MS 3000u
static uint32_t s_raw_left;
static uint32_t s_raw_last_ms;
static tiles_sample_result_t s_raw_result;
static bool s_raw_wt; /* the raw bytes are a wavetable's (WAVETABLE PUT), not a drum sample's */
/* The raw bytes are a DX7 bank (SYNTH BANK PUT), not a sample. */
static bool s_raw_bank;
static tiles_fm_bank_result_t s_raw_bank_result;
/* Or a preset record (PRESET PUT): gathered here, then checked and
 * written whole. */
static bool s_raw_preset;
static uint8_t s_preset_slot;
static uint32_t s_preset_crc, s_preset_fill;

/* A partial line (no newline yet) is dropped once nothing has arrived for
 * this long while the device waits for input. A host that gave up
 * mid-write (a batch that timed out, an app quitting) would otherwise glue
 * its tail onto the next session's first command. A real command arrives
 * in one write, far quicker. */
#define USB_VENDOR_PARTIAL_LINE_MS 1000u
static uint32_t s_rx_idle_since_ms;

/* Request tags: a command line may start with "@<tag> " (1-16 of
 * A-Z a-z 0-9 _ -), and then every line of its reply starts with the same
 * "@<tag> ". A host can then keep several commands in flight and match
 * each line to its request, and skip lines left over from an earlier
 * session (a reply still streaming when the last app quit). Untagged
 * commands are answered untagged, as always. */
#define USB_VENDOR_TAG_MAX 16u
static char s_tag[USB_VENDOR_TAG_MAX + 3u]; /* "@" tag " " NUL; empty = untagged */

static char s_out[USB_VENDOR_OUT_MAX];
/* A preset record on its way in or out waits at the reply buffer's end: no
 * reply around it (OK, an error, its own 1.2 KB of hex) reaches there. */
#define s_preset_rx ((uint8_t *)&s_out[USB_VENDOR_OUT_MAX - TILES_PRESET_RECORD_BYTES])
_Static_assert(USB_VENDOR_OUT_MAX >= 4u * TILES_PRESET_RECORD_BYTES, "a record's hex and the record fit the reply buffer");
static size_t s_out_len;  /* bytes queued */
static size_t s_out_sent; /* of those, bytes already handed to TinyUSB */

/* The listing being streamed, and the next row/slot to produce. */
typedef enum {
    LISTING_NONE = 0,
    LISTING_SETTINGS,
    LISTING_SCHEMA,
    LISTING_SCALES,
    LISTING_CONTENT,
    LISTING_CAPTURE,
    LISTING_HALL,
    LISTING_PATHS,
    LISTING_TUNE,
    LISTING_WAVETABLE,
    LISTING_PRESETS,
} listing_t;
static listing_t s_listing;
static size_t s_listing_next;
/* CAPTURE READ: the sequence number to stop before, and whether the rows
 * are the compact live ones (READ <from>) with a "seq=" line first. */
static uint32_t s_listing_end;
static bool s_listing_live;
static bool s_listing_header;
static uint8_t s_listing_wt; /* WAVETABLE GET's slot, 0-7 */

/* CAPTURE READ <from> sends at most this many rows; the host asks again. */
#define CAPTURE_READ_MAX_ROWS 300u

/* The recorded pad's bend setup when the capture started, so a replay
 * starts where the device did (CAPTURE STATUS). */
static struct {
    uint8_t mode;
    float sensitivity;
    float bx, by;
    uint16_t strokes;
} s_capture_setup;

static void out_append(const char *text) {
    size_t n = strlen(text);
    /* Written so the sum can't wrap (s_out_len + n + 1 could, in principle,
     * which GCC 15 flags): room for n bytes plus a spare one. */
    if (s_out_len >= sizeof(s_out) || n >= sizeof(s_out) - s_out_len) {
        return; /* never happens for any reply built here; truncates rather than overrun */
    }
    memcpy(&s_out[s_out_len], text, n);
    s_out_len += n;
}

static void reply(const char *text) {
    out_append(s_tag);
    out_append(text);
    out_append("\n");
}

/* Core 0's stack, painted at init down to scratch Y's data (the I2S halves):
 * the paint left is what it never reached. */
#define STACK0_PAINT 0x5AFEC0DEu
#define STACK0_TOP ((const uint32_t *)0x20082000u)
extern uint32_t __scratch_y_end__;

static void paint_stack0(void) {
    uint32_t here;
    for (volatile uint32_t *p = &__scratch_y_end__; p < &here - 32; p++) {
        *p = STACK0_PAINT;
    }
}

static uint32_t stack0_free(void) {
    const uint32_t *p = &__scratch_y_end__;
    uint32_t n = 0;
    while (&p[n] < STACK0_TOP && p[n] == STACK0_PAINT) {
        n++;
    }
    return n * 4u;
}

static void reply_ok(void) {
    reply("OK");
}

static void reply_err(const char *reason) {
    char buf[USB_VENDOR_LINE_MAX];
    snprintf(buf, sizeof(buf), "ERR %s", reason);
    reply(buf);
}

/* Hands as much of the queued response to TinyUSB as fits right now. Called
 * every scan, so a long response streams out across iterations. */
static void pump_out(void) {
    while (s_out_sent < s_out_len) {
        uint32_t room = tud_vendor_write_available();
        if (room == 0u) {
            break;
        }
        size_t n = s_out_len - s_out_sent;
        if (n > room) {
            n = room;
        }
        uint32_t wrote = tud_vendor_write(&s_out[s_out_sent], (uint32_t)n);
        if (wrote == 0u) {
            break;
        }
        s_out_sent += wrote;
    }
    tud_vendor_flush();
    if (s_out_sent >= s_out_len) {
        s_out_len = 0u;
        s_out_sent = 0u;
    }
}

static const char *kv_result_name(tiles_kv_result_t r) {
    switch (r) {
    case TILES_KV_OK:
        return "ok";
    case TILES_KV_ERR_NOT_INIT:
        return "not-initialized";
    case TILES_KV_ERR_TOO_BIG:
        return "too-big";
    case TILES_KV_ERR_ERASE:
        return "erase-failed";
    case TILES_KV_ERR_PROGRAM:
        return "program-failed";
    case TILES_KV_ERR_VERIFY:
        return "verify-failed";
    }
    return "unknown";
}

/* "0,2,3,7,8" -- the form SCALE PUT takes and SCALES prints. */
static void format_intervals(const int8_t *intervals, uint8_t count, char *out, size_t cap) {
    size_t at = 0u;
    out[0] = '\0';
    for (uint8_t i = 0u; i < count && at < cap; i++) {
        int n = snprintf(&out[at], cap - at, i == 0u ? "%d" : ",%d", (int)intervals[i]);
        if (n < 0) {
            break;
        }
        at += (size_t)n;
    }
}

static bool parse_intervals(char *text, int8_t *out, uint8_t *count) {
    *count = 0u;
    for (char *tok = strtok(text, ","); tok != NULL; tok = strtok(NULL, ",")) {
        char *end;
        long v = strtol(tok, &end, 10);
        if (*tok == '\0' || *end != '\0' || v < 0 || v > 11 || *count >= TILES_NOTE_MAP_MAX_SCALE_NOTES) {
            return false;
        }
        out[(*count)++] = (int8_t)v;
    }
    return *count > 0u;
}

/* One SCALES row: "<slot> <name> <intervals> [pack=..] [item=..] version=N",
 * which is exactly SCALE PUT's arguments, so a pulled scale pushes back. */
static void format_scale(const tiles_content_scale_t *s, char *out, size_t cap) {
    char intervals[40];
    format_intervals(s->intervals, s->count, intervals, sizeof(intervals));
    int n = snprintf(out, cap, "%u %s %s", (unsigned)s->slot, s->name, intervals);
    if (n > 0 && (size_t)n < cap && s->pack[0] != '\0') {
        n += snprintf(&out[n], cap - (size_t)n, " pack=%s", s->pack);
    }
    if (n > 0 && (size_t)n < cap && s->item[0] != '\0') {
        n += snprintf(&out[n], cap - (size_t)n, " item=%s", s->item);
    }
    if (n > 0 && (size_t)n < cap) {
        snprintf(&out[n], cap - (size_t)n, " version=%u", (unsigned)s->version);
    }
}

/* Produces the current listing's next row into `text`; false when done. */
static bool listing_row(char *text, size_t cap) {
    switch (s_listing) {
    case LISTING_SETTINGS:
        if (s_listing_next < tiles_settings_count()) {
            const tiles_setting_def_t *def = tiles_settings_at(s_listing_next++);
            char value[48];
            tiles_settings_format(def, def->get(), value, sizeof(value));
            snprintf(text, cap, "%s=%s", def->key, value);
            return true;
        }
        return false;
    case LISTING_SCHEMA:
        while (s_listing_next < tiles_settings_count()) {
            const tiles_setting_def_t *def = tiles_settings_at(s_listing_next++);
            if (tiles_settings_in_schema(def)) {
                tiles_settings_describe(def, text, cap);
                return true;
            }
        }
        return false;
    case LISTING_SCALES:
        while (s_listing_next < TILES_NOTE_MAP_NUM_CUSTOM_SCALES) {
            tiles_content_scale_t s;
            if (tiles_content_get_scale((uint8_t)(++s_listing_next), &s)) {
                format_scale(&s, text, cap);
                return true;
            }
        }
        return false;
    case LISTING_CONTENT: {
        tiles_content_record_t r;
        if (!tiles_content_record_at(s_listing_next++, &r)) {
            return false;
        }
        if (r.type == TILES_CONTENT_TYPE_SCALE) {
            int n = snprintf(text, cap, "scale %u bytes=%u version=%u", (unsigned)r.slot, (unsigned)r.bytes,
                             (unsigned)r.version);
            if (n > 0 && (size_t)n < cap && r.pack[0] != '\0') {
                n += snprintf(&text[n], cap - (size_t)n, " pack=%s", r.pack);
            }
            if (n > 0 && (size_t)n < cap && r.item[0] != '\0') {
                snprintf(&text[n], cap - (size_t)n, " item=%s", r.item);
            }
        } else {
            if (r.type == TILES_CONTENT_TYPE_MENU) {
                snprintf(text, cap, "menu %s bytes=%u",
                         r.slot == TILES_CONTENT_MENU_MODES    ? "modes"
                         : r.slot == TILES_CONTENT_MENU_SOUNDS ? "sounds"
                                                               : "drums",
                         (unsigned)r.bytes);
            } else {
                snprintf(text, cap, "type%u %u bytes=%u", (unsigned)r.type, (unsigned)r.slot, (unsigned)r.bytes);
            }
        }
        return true;
    }
    case LISTING_CAPTURE: {
        if (s_listing_header) {
            s_listing_header = false;
            snprintf(text, cap, "seq=%lu", (unsigned long)s_listing_next);
            return true;
        }
        /* t,x,y,z,depth,smoothed_depth,bend,flags,state,velocity,aftertouch,
         * strike_ms,peak_depth; %.9g round-trips a float, so a replay gets
         * bend_core's exact input. Live rows round it to fit the USB pipe. */
        const tiles_capture_record_t *r =
            s_listing_next < s_listing_end ? tiles_capture_get((uint32_t)s_listing_next++) : NULL;
        if (r == NULL) {
            return false;
        }
        snprintf(text, cap,
                 s_listing_live ? "%lu,%d,%d,%d,%u,%.1f,%u,%u,%u,%u,%u,%u,%u" : "%lu,%d,%d,%d,%u,%.9g,%u,%u,%u,%u,%u,%u,%u",
                 (unsigned long)r->t_ms, r->x, r->y, r->z, (unsigned)r->depth, (double)r->smoothed_depth,
                 (unsigned)r->bend, (unsigned)r->flags, (unsigned)r->state, (unsigned)r->velocity,
                 (unsigned)r->aftertouch, (unsigned)r->strike_ms, (unsigned)r->peak_depth);
        return true;
    }
    case LISTING_HALL: {
        /* pad,x,y,z,depth,valid,touched,rest_z,rest_confirmed,sensor_ok,
         * depth_gain: every pad now. */
        if (s_listing_next >= TILES_NUM_PADS) {
            return false;
        }
        uint8_t pad = (uint8_t)(++s_listing_next);
        tiles_hall_sample_t hs = tiles_hall_get_sample(pad);
        int16_t rest_z = 0;
        bool rest_ok = false;
        bool sensor_ok = tiles_hall_get_rest(pad, &rest_z, &rest_ok);
        snprintf(text, cap, "%u,%d,%d,%d,%u,%u,%u,%d,%u,%u,%.3f", (unsigned)pad, hs.x, hs.y, hs.z,
                 (unsigned)tiles_hall_get_depth(pad), hs.valid ? 1u : 0u, tiles_touch_is_touched(pad) ? 1u : 0u,
                 rest_z, rest_ok ? 1u : 0u, sensor_ok ? 1u : 0u, (double)tiles_hall_get_depth_gain(pad));
        return true;
    }
    case LISTING_PATHS: {
        float bx;
        float by;
        uint16_t strokes;
        if (s_listing_next >= TILES_NUM_PADS ||
            !tiles_expression_get_press_path((uint8_t)(s_listing_next + 1u), &bx, &by, &strokes)) {
            return false;
        }
        s_listing_next++;
        snprintf(text, cap, "pad=%u bx=%.9g by=%.9g strokes=%u", (unsigned)s_listing_next, (double)bx, (double)by,
                 (unsigned)strokes);
        return true;
    }
    case LISTING_TUNE:
        return tiles_tune_describe((uint16_t)s_listing_next++, text, cap);
    case LISTING_WAVETABLE: {
        /* bytes=<n>, then hex lines of 48 bytes, as PRESET GET. */
        if (s_listing_header) {
            s_listing_header = false;
            snprintf(text, cap, "bytes=%u", (unsigned)TILES_WT_STORE_BYTES);
            return true;
        }
        uint8_t raw[48];
        uint32_t at = (uint32_t)s_listing_next, n = TILES_WT_STORE_BYTES - at < sizeof(raw) ? TILES_WT_STORE_BYTES - at : sizeof(raw);
        if (at >= TILES_WT_STORE_BYTES || cap < 2u * sizeof(raw) + 1u || !tiles_wt_store_read(s_listing_wt, at, raw, n)) {
            return false;
        }
        for (uint32_t i = 0; i < n; i++) {
            snprintf(&text[2u * i], 3, "%02x", raw[i]);
        }
        s_listing_next += n;
        return true;
    }
    case LISTING_PRESETS:
        while (s_listing_next < TILES_PRESET_SLOTS) {
            char name[TILES_PRESET_NAME_MAX + 1u];
            uint8_t p = (uint8_t)s_listing_next++;
            tiles_preset_name(p, name);
            if (name[0] != '\0') {
                snprintf(text, cap, "%u %s %s", (unsigned)p + 1u, name, tiles_preset_stored(p) ? "stored" : "factory");
                return true;
            }
        }
        return false;
    case LISTING_NONE:
    default:
        return false;
    }
}

/* Adds listing rows while there's room for another full row, then "OK"
 * when the listing runs out. Rows are written straight into s_out: no row
 * buffer that long in RAM. */
static void fill_listing(void) {
    while (s_listing != LISTING_NONE && sizeof(s_out) - s_out_len > USB_VENDOR_ROW_MAX + sizeof(s_tag) + 4u) {
        out_append(s_tag);
        char *row = &s_out[s_out_len];
        if (!listing_row(row, USB_VENDOR_ROW_MAX)) {
            strcpy(row, "OK");
            s_listing = LISTING_NONE;
        }
        s_out_len += strlen(row);
        out_append("\n");
    }
}

static void start_listing(listing_t kind) {
    s_listing = kind;
    s_listing_next = 0u;
    fill_listing();
}

static void reply_content_result(tiles_content_result_t r) {
    char text[48];
    switch (r) {
    case TILES_CONTENT_OK:
        reply_ok();
        return;
    case TILES_CONTENT_BAD_SLOT:
        reply_err("bad-slot");
        return;
    case TILES_CONTENT_BAD_INTERVALS:
        reply_err("bad-intervals");
        return;
    case TILES_CONTENT_BAD_TEXT:
        reply_err("bad-name");
        return;
    case TILES_CONTENT_FULL:
        reply_err("content-full");
        return;
    case TILES_CONTENT_NEWER_FORMAT:
        reply_err("newer-format");
        return;
    case TILES_CONTENT_NO_STORAGE:
        reply_err("no-storage");
        return;
    case TILES_CONTENT_SAVE_FAILED:
        snprintf(text, sizeof(text), "save-failed-%s", kv_result_name(tiles_content_get_info().kv.last_result));
        reply_err(text);
        return;
    case TILES_CONTENT_BAD_ORDER:
        reply_err("bad-order");
        return;
    }
    reply_err("unknown");
}

/* A number first..last, or 0. */
static long parse_in(const char *text, long first, long last) {
    if (text == NULL || *text == '\0') {
        return 0;
    }
    char *end;
    long v = strtol(text, &end, 10);
    return *end == '\0' && v >= first && v <= last ? v : 0;
}

/* MENU DRUMS: the drum pads in reading order, a drum (1-8) each; MENU
 * DRUMS <pad 1-8> <drum 1-8> swaps it there. */
static void handle_menu_drums(char *at) {
    char line[64];
    if (at == NULL) {
        int n = snprintf(line, sizeof(line), "drums");
        for (uint32_t i = 0; i < TILES_MENU_ORDER_DRUMS; i++) {
            n += snprintf(&line[n], sizeof(line) - (size_t)n, " %u", (unsigned)tiles_menu_order_drums()[i] + 1u);
        }
        reply(line);
        reply_ok();
        return;
    }
    long pad = parse_in(at, 1, (long)TILES_MENU_ORDER_DRUMS);
    long drum = parse_in(strtok(NULL, " "), 1, (long)TILES_MENU_ORDER_DRUMS);
    if (pad == 0 || drum == 0) {
        reply_err(pad == 0 ? "bad-pad" : "bad-drum");
        return;
    }
    uint8_t order[TILES_MENU_ORDER_DRUMS];
    memcpy(order, tiles_menu_order_drums(), sizeof(order));
    (void)tiles_menu_order_place_drum(order, (uint8_t)(pad - 1), (uint8_t)(drum - 1));
    reply_content_result(tiles_content_put_menu(TILES_CONTENT_MENU_DRUMS, order));
}

/* MENU MODES: the mode menu by pad rows, a mode's name or "-" a pad;
 * MENU SOUNDS: the sound menu by pages, a preset slot (1-144) or "-" a pad.
 * MENU MODES <pad 1-24> <name|->, MENU SOUNDS <position 1-144> <slot|->: put
 * one there (what was there takes its old place); MENU DRUMS likewise for
 * the drum pads; MENU RESET MODES|SOUNDS|DRUMS. Saved before OK (the
 * content store). */
static void handle_menu(void) {
    char *what = strtok(NULL, " ");
    char line[200];
    if (what != NULL && strcmp(what, "RESET") == 0) {
        char *which = strtok(NULL, " ");
        uint8_t order[TILES_MENU_ORDER_SOUNDS];
        if (which != NULL && strcmp(which, "MODES") == 0) {
            tiles_menu_order_default_modes(order);
            reply_content_result(tiles_content_put_menu(TILES_CONTENT_MENU_MODES, order));
        } else if (which != NULL && strcmp(which, "SOUNDS") == 0) {
            tiles_menu_order_default_sounds(order);
            reply_content_result(tiles_content_put_menu(TILES_CONTENT_MENU_SOUNDS, order));
        } else if (which != NULL && strcmp(which, "DRUMS") == 0) {
            tiles_menu_order_default_drums(order);
            reply_content_result(tiles_content_put_menu(TILES_CONTENT_MENU_DRUMS, order));
        } else {
            reply_err(which == NULL ? "missing-key" : "unknown-key");
        }
        return;
    }
    if (what != NULL && strcmp(what, "DRUMS") == 0) {
        handle_menu_drums(strtok(NULL, " "));
        return;
    }
    bool modes = what != NULL && strcmp(what, "MODES") == 0;
    if (!modes && (what == NULL || strcmp(what, "SOUNDS") != 0)) {
        reply_err(what == NULL ? "missing-key" : "unknown-key");
        return;
    }
    char *at = strtok(NULL, " ");
    if (at == NULL) {
        const uint8_t *order = modes ? tiles_menu_order_modes() : tiles_menu_order_sounds();
        uint32_t lines = modes ? 4u : TILES_MENU_ORDER_SOUNDS / 24u;
        for (uint32_t l = 0; l < lines; l++) {
            int n = snprintf(line, sizeof(line), modes ? "row %u" : "page %u", (unsigned)(l + 1u));
            for (uint32_t i = 0; i < (modes ? 6u : 24u); i++) {
                uint8_t v = order[l * (modes ? 6u : 24u) + i];
                if (v == TILES_MENU_ORDER_EMPTY) {
                    n += snprintf(&line[n], sizeof(line) - (size_t)n, " -");
                } else if (modes) {
                    n += snprintf(&line[n], sizeof(line) - (size_t)n, " %s", tiles_menu_item_name(v));
                } else {
                    n += snprintf(&line[n], sizeof(line) - (size_t)n, " %u", (unsigned)v + 1u);
                }
            }
            reply(line);
        }
        reply_ok();
        return;
    }
    char *who = strtok(NULL, " ");
    long place = parse_in(at, 1, modes ? (long)TILES_MENU_ORDER_PADS : (long)TILES_MENU_ORDER_SOUNDS);
    if (place == 0) {
        reply_err(modes ? "bad-pad" : "bad-position");
        return;
    }
    if (who == NULL) {
        reply_err("missing-value");
        return;
    }
    uint8_t id = TILES_MENU_ORDER_EMPTY;
    if (strcmp(who, "-") != 0) {
        long v = modes ? tiles_menu_item_from_name(who) + 1 : parse_in(who, 1, (long)TILES_MENU_ORDER_SOUNDS);
        if (v <= 0) {
            reply_err(modes ? "unknown-mode" : "bad-slot");
            return;
        }
        id = (uint8_t)(v - 1);
    }
    uint8_t order[TILES_MENU_ORDER_SOUNDS];
    if (modes) {
        memcpy(order, tiles_menu_order_modes(), TILES_MENU_ORDER_PADS);
        if (!tiles_menu_order_place_mode(order, (uint8_t)(place - 1), id)) {
            reply_err("melodic-stays"); /* the menu's way back */
            return;
        }
    } else {
        memcpy(order, tiles_menu_order_sounds(), TILES_MENU_ORDER_SOUNDS);
        (void)tiles_menu_order_place_sound(order, (uint8_t)(place - 1), id);
    }
    reply_content_result(tiles_content_put_menu(modes ? TILES_CONTENT_MENU_MODES : TILES_CONTENT_MENU_SOUNDS, order));
}

static uint8_t parse_slot(const char *text) {
    if (text == NULL) {
        return 0u;
    }
    char *end;
    long v = strtol(text, &end, 10);
    return (*text != '\0' && *end == '\0' && v >= 1 && v <= (long)TILES_NOTE_MAP_NUM_CUSTOM_SCALES) ? (uint8_t)v : 0u;
}

/* SCALE PUT <slot> <name> <intervals> [pack=<id>] [item=<id>] [version=<n>]
 * SCALE GET <slot> | SCALE DELETE <slot> */
static void handle_scale(void) {
    char *what = strtok(NULL, " ");
    if (what == NULL) {
        reply_err("missing-key");
        return;
    }
    if (strcmp(what, "GET") == 0) {
        tiles_content_scale_t s;
        uint8_t slot = parse_slot(strtok(NULL, " "));
        if (slot == 0u) {
            reply_err("bad-slot");
        } else if (!tiles_content_get_scale(slot, &s)) {
            reply_err("empty");
        } else {
            char text[USB_VENDOR_LINE_MAX];
            format_scale(&s, text, sizeof(text));
            reply(text);
            reply_ok();
        }
        return;
    }
    if (strcmp(what, "DELETE") == 0) {
        uint8_t slot = parse_slot(strtok(NULL, " "));
        reply_content_result(slot == 0u ? TILES_CONTENT_BAD_SLOT : tiles_content_delete_scale(slot));
        return;
    }
    if (strcmp(what, "PUT") != 0) {
        reply_err("unknown-key");
        return;
    }
    tiles_content_scale_t s;
    memset(&s, 0, sizeof(s));
    s.slot = parse_slot(strtok(NULL, " "));
    char *name = strtok(NULL, " ");
    char *intervals = strtok(NULL, " ");
    if (s.slot == 0u) {
        reply_err("bad-slot");
        return;
    }
    if (name == NULL || strlen(name) > TILES_CONTENT_TEXT_MAX) {
        reply_err("bad-name");
        return;
    }
    strcpy(s.name, name);
    /* Optional fields first (strtok can't be nested: parse_intervals uses it). */
    for (char *field = strtok(NULL, " "); field != NULL; field = strtok(NULL, " ")) {
        char *value = strchr(field, '=');
        if (value == NULL) {
            reply_err("bad-field");
            return;
        }
        *value++ = '\0';
        if ((strcmp(field, "pack") == 0 || strcmp(field, "item") == 0) && strlen(value) <= TILES_CONTENT_TEXT_MAX) {
            strcpy(strcmp(field, "pack") == 0 ? s.pack : s.item, value);
        } else if (strcmp(field, "version") == 0) {
            char *end;
            long v = strtol(value, &end, 10);
            if (*value == '\0' || *end != '\0' || v < 0 || v > 65535) {
                reply_err("bad-field");
                return;
            }
            s.version = (uint16_t)v;
        } else {
            reply_err("bad-field");
            return;
        }
    }
    if (intervals == NULL || !parse_intervals(intervals, s.intervals, &s.count)) {
        reply_err("bad-intervals");
        return;
    }
    reply_content_result(tiles_content_put_scale(&s));
}

/* Takes a leading "@<tag> " off `line` into s_tag (cleared when there's
 * none). False for a malformed tag. */
static bool take_tag(char **line) {
    s_tag[0] = '\0';
    if ((*line)[0] != '@') {
        return true;
    }
    size_t n = strcspn(*line + 1, " ");
    if (n == 0u || n > USB_VENDOR_TAG_MAX) {
        return false;
    }
    for (size_t i = 1u; i <= n; i++) {
        char c = (*line)[i];
        if (!isalnum((unsigned char)c) && c != '_' && c != '-') {
            return false;
        }
    }
    memcpy(s_tag, *line, n + 1u);
    s_tag[n + 1u] = ' ';
    s_tag[n + 2u] = '\0';
    *line += n + 1u;
    return true;
}

/* SAMPLE LIST | BEGIN <slot> <channels> <frames> <crc32 hex> <name>, then
 * the audio as raw bytes (16-bit LE, 48 kHz, stereo interleaved; replies
 * OK <bytes>, then OK or ERR once they are in) | DELETE <slot> |
 * PLAY <slot> [velocity]. Slots 1-8: the first bank's drums. */
static void handle_sample(void) {
    char *what = strtok(NULL, " ");
    char text[USB_VENDOR_LINE_MAX];
    if (what != NULL && strcmp(what, "LIST") == 0) {
        for (uint8_t slot = 0; slot < TILES_SAMPLE_SLOT_COUNT; slot++) {
            tiles_sample_info_t info;
            if (tiles_sample_store_info(slot, &info)) {
                snprintf(text, sizeof(text), "%u %s %s %lu", (unsigned)slot + 1u, info.name,
                         info.channels == TILES_SAMPLE_LONG ? "long" : info.channels == 2u ? "stereo" : "mono",
                         (unsigned long)info.frames);
            } else {
                snprintf(text, sizeof(text), "%u empty", (unsigned)slot + 1u);
            }
            reply(text);
        }
        reply_ok();
        return;
    }
    char *slot_arg = strtok(NULL, " ");
    int slot = slot_arg != NULL ? atoi(slot_arg) : 0;
    if (slot < 1 || slot > (int)TILES_SAMPLE_SLOT_COUNT) {
        reply_err("slot-1-8");
        return;
    }
    if (what != NULL && strcmp(what, "PLAY") == 0) {
        char *vel = strtok(NULL, " ");
        int velocity = vel != NULL ? atoi(vel) : 100;
        tiles_usb_audio_drum_hit((uint8_t)(slot - 1), (uint8_t)(velocity < 1 ? 1 : velocity > 127 ? 127 : velocity));
        reply_ok();
        return;
    }
    if (what == NULL || (strcmp(what, "BEGIN") != 0 && strcmp(what, "DELETE") != 0)) {
        reply_err("unknown-key");
        return;
    }
    /* Both write flash (a load erases sectors): never while playing. */
    if (tiles_midi_clock_is_running() || !tiles_usb_audio_is_quiet()) {
        reply_err("playing");
        return;
    }
    if (strcmp(what, "DELETE") == 0) {
        tiles_sample_result_t r = tiles_sample_store_delete((uint8_t)(slot - 1));
        r == TILES_SAMPLE_OK ? reply_ok() : reply_err(tiles_sample_result_name(r));
        return;
    }
    char *channels = strtok(NULL, " ");
    char *frames = strtok(NULL, " ");
    char *crc = strtok(NULL, " ");
    char *name = strtok(NULL, " ");
    if (channels == NULL || frames == NULL || crc == NULL || name == NULL) {
        reply_err("missing-arg");
        return;
    }
    if (channels[0] < '0' || channels[0] > '2' || channels[1] != '\0') { /* TILES_SAMPLE_LONG, mono, stereo */
        reply_err("bad-format");
        return;
    }
    tiles_sample_info_t info;
    memset(&info, 0, sizeof(info));
    info.channels = (uint8_t)atoi(channels);
    info.frames = (uint32_t)strtoul(frames, NULL, 10);
    info.audio_crc = (uint32_t)strtoul(crc, NULL, 16);
    strncpy(info.name, name, TILES_SAMPLE_NAME_MAX);
    tiles_sample_result_t r = tiles_sample_store_begin((uint8_t)(slot - 1), &info);
    if (r != TILES_SAMPLE_OK) {
        reply_err(tiles_sample_result_name(r));
        return;
    }
    s_raw_left = tiles_sample_store_remaining();
    s_raw_result = TILES_SAMPLE_OK;
    s_raw_last_ms = to_ms_since_boot(get_absolute_time());
    snprintf(text, sizeof(text), "OK %lu", (unsigned long)s_raw_left);
    reply(text);
}

/* WAVETABLE LIST | BANKS: every wavetable a sound can read, factory and
 * imported | GET <slot>: an imported one's bytes | PUT <slot> <crc32 hex>
 * <name>, then 16,384 raw bytes (8 frames of 1024 samples, 16-bit LE;
 * replies OK <bytes>, then OK or ERR) | DELETE <slot>. Slot n plays as
 * wavetable bank 15 + n. */
static void handle_wavetable(void) {
    char *what = strtok(NULL, " ");
    char text[USB_VENDOR_LINE_MAX];
    if (what != NULL && strcmp(what, "BANKS") == 0) {
        for (uint32_t bank = 0; bank < TILES_WT_BANK_COUNT; bank++) {
            snprintf(text, sizeof(text), "%u %s factory", (unsigned)bank, tiles_wt_bank_name(bank));
            reply(text);
        }
        for (uint8_t slot = 0; slot < TILES_WT_STORE_SLOTS; slot++) {
            tiles_sample_info_t info;
            unsigned bank = TILES_WT_USER_FIRST + slot;
            if (tiles_wt_store_info(slot, &info)) {
                snprintf(text, sizeof(text), "%u %s imported", bank, info.name);
            } else {
                snprintf(text, sizeof(text), "%u empty", bank);
            }
            reply(text);
        }
        reply_ok();
        return;
    }
    if (what != NULL && strcmp(what, "GET") == 0) {
        char *arg = strtok(NULL, " ");
        int slot = arg != NULL ? atoi(arg) : 0;
        tiles_sample_info_t info;
        if (slot < 1 || slot > (int)TILES_WT_STORE_SLOTS) {
            reply_err("slot-1-8");
        } else if (!tiles_wt_store_info((uint8_t)(slot - 1), &info)) {
            reply_err("empty");
        } else {
            s_listing_wt = (uint8_t)(slot - 1);
            s_listing_header = true;
            start_listing(LISTING_WAVETABLE);
        }
        return;
    }
    if (what != NULL && strcmp(what, "LIST") == 0) {
        for (uint8_t slot = 0; slot < TILES_WT_STORE_SLOTS; slot++) {
            tiles_sample_info_t info;
            if (tiles_wt_store_info(slot, &info)) {
                snprintf(text, sizeof(text), "%u %s", (unsigned)slot + 1u, info.name);
            } else {
                snprintf(text, sizeof(text), "%u empty", (unsigned)slot + 1u);
            }
            reply(text);
        }
        reply_ok();
        return;
    }
    char *slot_arg = strtok(NULL, " ");
    int slot = slot_arg != NULL ? atoi(slot_arg) : 0;
    if (what == NULL || (strcmp(what, "PUT") != 0 && strcmp(what, "DELETE") != 0)) {
        reply_err("unknown-key");
        return;
    }
    if (slot < 1 || slot > (int)TILES_WT_STORE_SLOTS) {
        reply_err("slot-1-8");
        return;
    }
    /* Both write flash (a load erases sectors): never while playing. */
    if (tiles_midi_clock_is_running() || !tiles_usb_audio_is_quiet()) {
        reply_err("playing");
        return;
    }
    if (strcmp(what, "DELETE") == 0) {
        tiles_sample_result_t r = tiles_wt_store_delete((uint8_t)(slot - 1));
        r == TILES_SAMPLE_OK ? reply_ok() : reply_err(tiles_sample_result_name(r));
        return;
    }
    char *crc = strtok(NULL, " ");
    char *name = strtok(NULL, " ");
    if (crc == NULL || name == NULL) {
        reply_err("missing-arg");
        return;
    }
    tiles_sample_result_t r = tiles_wt_store_begin((uint8_t)(slot - 1), (uint32_t)strtoul(crc, NULL, 16), name);
    if (r != TILES_SAMPLE_OK) {
        reply_err(tiles_sample_result_name(r));
        return;
    }
    s_raw_wt = true;
    s_raw_left = tiles_wt_store_remaining();
    s_raw_result = TILES_SAMPLE_OK;
    s_raw_last_ms = to_ms_since_boot(get_absolute_time());
    snprintf(text, sizeof(text), "OK %lu", (unsigned long)s_raw_left);
    reply(text);
}

/* The bytes after SAMPLE BEGIN or WAVETABLE PUT: into the store as they
 * arrive, then the load's result. */
static void receive_raw(uint32_t now_ms) {
    uint32_t budget = USB_VENDOR_RAW_PER_PASS;
    uint32_t start_us = time_us_32();
    while (s_raw_left > 0u && budget > 0u && time_us_32() - start_us < USB_VENDOR_RAW_PASS_US) {
        if (!tud_vendor_available()) {
            tiles_usb_task(); /* re-arms the endpoint: the next packet */
            continue;
        }
        uint8_t buf[256];
        uint32_t want = s_raw_left < sizeof(buf) ? s_raw_left : sizeof(buf);
        want = want < budget ? want : budget;
        uint32_t got = tud_vendor_read(buf, want);
        if (got == 0u) {
            break;
        }
        s_raw_last_ms = now_ms;
        s_raw_left -= got;
        budget -= got;
        if (s_raw_preset) {
            memcpy(&s_preset_rx[s_preset_fill], buf, got);
            s_preset_fill += got;
        } else if (s_raw_bank) {
            if (s_raw_bank_result == TILES_FM_BANK_OK) {
                s_raw_bank_result = tiles_fm_bank_write(buf, got);
            }
        } else if (s_raw_result == TILES_SAMPLE_OK) {
            s_raw_result = s_raw_wt ? tiles_wt_store_write(buf, got) : tiles_sample_store_write(buf, got);
        }
    }
    if (s_raw_preset) {
        if (s_raw_left == 0u || now_ms - s_raw_last_ms > USB_VENDOR_RAW_TIMEOUT_MS) {
            bool timed_out = s_raw_left > 0u;
            s_raw_left = 0u;
            s_raw_preset = false;
            if (timed_out) {
                reply_err("timeout");
            } else if (tiles_kv_crc32(0u, s_preset_rx, TILES_PRESET_RECORD_BYTES) != s_preset_crc) {
                reply_err("crc");
            } else {
                tiles_preset_result_t r = tiles_preset_put(s_preset_slot, s_preset_rx, tiles_flash_staging());
                r == TILES_PRESET_OK ? reply_ok() : reply_err(tiles_preset_result_name(r));
            }
            pump_out();
        }
        return;
    }
    if (s_raw_bank) {
        if (s_raw_left == 0u || now_ms - s_raw_last_ms > USB_VENDOR_RAW_TIMEOUT_MS) {
            bool timed_out = s_raw_left > 0u;
            tiles_fm_bank_result_t r = tiles_fm_bank_finish(); /* also ends a failed load */
            s_raw_left = 0u;
            s_raw_bank = false;
            if (timed_out) {
                reply_err("timeout");
            } else if (s_raw_bank_result != TILES_FM_BANK_OK) {
                reply_err(tiles_fm_bank_result_name(s_raw_bank_result));
            } else {
                r == TILES_FM_BANK_OK ? reply_ok() : reply_err(tiles_fm_bank_result_name(r));
            }
            pump_out();
        }
        return;
    }
    if (s_raw_left == 0u) {
        if (s_raw_result == TILES_SAMPLE_OK) {
            s_raw_result = s_raw_wt ? tiles_wt_store_finish() : tiles_sample_store_finish();
        } else {
            s_raw_wt ? tiles_wt_store_abort() : tiles_sample_store_abort();
        }
        s_raw_wt = false;
        s_raw_result == TILES_SAMPLE_OK ? reply_ok() : reply_err(tiles_sample_result_name(s_raw_result));
        pump_out();
    } else if (now_ms - s_raw_last_ms > USB_VENDOR_RAW_TIMEOUT_MS) {
        s_raw_wt ? tiles_wt_store_abort() : tiles_sample_store_abort();
        s_raw_wt = false;
        s_raw_left = 0u;
        reply_err("timeout");
        pump_out();
    }
}

static uint32_t bench_cycles(void) {
    return m33_hw->dwt_cyccnt;
}

/* SYNTH FX names, in audio_engine.h's TILES_FX_* order. Values are typed
 * as 0-100, except the bus's predelay (ms) and time (sixteenths). */
static const char *const k_fx_track_names[TILES_FX_TRACK_PARAMS] = {"reverb", "delay", "chorus", "drive",
                                                                     "dark",   "crush", "pump",   "resonator"};
static const char *const k_fx_bus_names[TILES_FX_BUS_PARAMS] = {
    "decay", "damping", "predelay", "mod", "time", "feedback", "tone", "echo-verb", "chorus-rate",
    "chorus-depth", "pump-release", "resonator-decay"};

static float fx_unit(uint8_t target, uint8_t param) {
    bool literal = target == TILES_FX_TARGET_BUS &&
                   (param == TILES_FX_BUS_PREDELAY_MS || param == TILES_FX_BUS_SIXTEENTHS);
    return literal ? 1.0f : 0.01f;
}

/* SYNTH FX: every track's effects (5: the drums), then the shared ones'
 * settings. SYNTH FX <track 1-5|BUS> <name> <value>: sets one. */
static void handle_synth_fx(void) {
    char text[USB_VENDOR_LINE_MAX];
    char *target_arg = strtok(NULL, " ");
    if (target_arg == NULL) {
        for (uint8_t t = 0; t < TILES_FX_TARGETS; t++) {
            int n = snprintf(text, sizeof(text), "track %u", (unsigned)t + 1u);
            for (uint8_t p = 0; p < TILES_FX_TRACK_PARAMS && n < (int)sizeof(text); p++) {
                n += snprintf(text + n, sizeof(text) - (size_t)n, " %s=%d", k_fx_track_names[p],
                              (int)(tiles_audio_engine_fx(t, p) / fx_unit(t, p) + 0.5f));
            }
            reply(text);
        }
        for (uint8_t p = 0; p < TILES_FX_BUS_PARAMS; p++) {
            float v = tiles_audio_engine_fx(TILES_FX_TARGET_BUS, p) / fx_unit(TILES_FX_TARGET_BUS, p);
            snprintf(text, sizeof(text), "bus %s=%d", k_fx_bus_names[p], (int)(v + 0.5f));
            reply(text);
        }
        reply_ok();
        return;
    }
    char *name = strtok(NULL, " ");
    char *value_arg = strtok(NULL, " ");
    uint8_t target = strcmp(target_arg, "BUS") == 0 ? TILES_FX_TARGET_BUS : (uint8_t)(atoi(target_arg) - 1);
    if (target > TILES_FX_TARGET_BUS || (target == TILES_FX_TARGET_BUS && strcmp(target_arg, "BUS") != 0) ||
        name == NULL || value_arg == NULL) {
        reply_err("fx-<1-5|BUS>-<name>-<value>");
        return;
    }
    const char *const *names = target == TILES_FX_TARGET_BUS ? k_fx_bus_names : k_fx_track_names;
    uint8_t count = target == TILES_FX_TARGET_BUS ? TILES_FX_BUS_PARAMS : TILES_FX_TRACK_PARAMS;
    for (uint8_t p = 0; p < count; p++) {
        if (strcmp(name, names[p]) == 0) {
            char *end;
            float v = tiles_parse_float(value_arg, &end) * fx_unit(target, p);
            tiles_usb_audio_set_fx(target, p, v) ? reply_ok() : reply_err("busy");
            return;
        }
    }
    reply_err("unknown-fx");
}

/* SYNTH BANK: the DX7 bank's voices; BANK PUT <crc32 hex>, then the
 * 4,104-byte sysex as raw bytes (replies OK 4104, then OK or ERR once it
 * is in); VOICE <track 1-4> <voice 1-32>: a bank voice as the track's
 * sound. */
static void handle_synth_bank(bool voice) {
    char text[USB_VENDOR_LINE_MAX];
    if (voice) {
        char *track_arg = strtok(NULL, " ");
        char *voice_arg = strtok(NULL, " ");
        int track = track_arg != NULL ? atoi(track_arg) : 0;
        int n = voice_arg != NULL ? atoi(voice_arg) : 0;
        uint8_t v[TILES_DX7_VOICE_BYTES];
        char name[11];
        if (track < 1 || track > (int)TILES_AUDIO_TRACKS || n < 1 || n > (int)TILES_DX7_BANK_VOICES) {
            reply_err("track-1-4-voice-1-32");
        } else if (!tiles_fm_bank_voice((uint8_t)(n - 1), v)) {
            reply_err("no-bank");
        } else {
            tiles_dx7_name(v, name);
            tiles_usb_audio_set_fm_voice((uint8_t)(track - 1), v, name) ? reply_ok() : reply_err("busy");
        }
        return;
    }
    char *put = strtok(NULL, " ");
    if (put == NULL) {
        if (!tiles_fm_bank_present()) {
            reply_err("no-bank");
            return;
        }
        for (uint8_t n = 0; n < TILES_DX7_BANK_VOICES; n++) {
            char name[11];
            (void)tiles_fm_bank_name(n, name);
            snprintf(text, sizeof(text), "%u %s", (unsigned)n + 1u, name);
            reply(text);
        }
        reply_ok();
        return;
    }
    char *crc = strtok(NULL, " ");
    if (strcmp(put, "PUT") != 0 || crc == NULL) {
        reply_err("unknown-key");
        return;
    }
    /* Erasing pauses the sound: never while playing. */
    if (tiles_midi_clock_is_running() || !tiles_usb_audio_is_quiet()) {
        reply_err("playing");
        return;
    }
    tiles_fm_bank_result_t r = tiles_fm_bank_begin((uint32_t)strtoul(crc, NULL, 16));
    if (r != TILES_FM_BANK_OK) {
        reply_err(tiles_fm_bank_result_name(r));
        return;
    }
    s_raw_bank = true;
    s_raw_bank_result = TILES_FM_BANK_OK;
    s_raw_left = tiles_fm_bank_remaining();
    s_raw_last_ms = to_ms_since_boot(get_absolute_time());
    snprintf(text, sizeof(text), "OK %lu", (unsigned long)s_raw_left);
    reply(text);
}

/* PRESET LIST (the slots holding a sound: `<slot> <name> factory|stored`) |
 * GET <slot> (`bytes=508`, the record in hex lines) | PUT <slot> <crc32
 * hex> (OK 508, the record as raw bytes, then OK or ERR) | CLEAR <slot>
 * (back to its factory sound, or empty). Slots 1-144; writes only while
 * TILES is quiet (an erase pauses the sound). */
static void handle_preset(void) {
    char *what = strtok(NULL, " ");
    char *slot_arg = strtok(NULL, " ");
    char text[USB_VENDOR_LINE_MAX];
    char name[TILES_PRESET_NAME_MAX + 1u];
    if (what != NULL && strcmp(what, "LIST") == 0) {
        start_listing(LISTING_PRESETS);
        return;
    }
    int slot = slot_arg != NULL ? atoi(slot_arg) : 0;
    if (what == NULL || slot < 1 || slot > (int)TILES_PRESET_SLOTS) {
        reply_err("slot-1-144");
        return;
    }
    uint8_t s = (uint8_t)(slot - 1);
    if (strcmp(what, "GET") == 0) {
        if (!tiles_preset_record(s, s_preset_rx)) {
            reply_err("empty");
            return;
        }
        snprintf(text, sizeof(text), "bytes=%u", (unsigned)TILES_PRESET_RECORD_BYTES);
        reply(text);
        for (uint32_t at = 0; at < TILES_PRESET_RECORD_BYTES; at += 48u) {
            uint32_t n = TILES_PRESET_RECORD_BYTES - at < 48u ? TILES_PRESET_RECORD_BYTES - at : 48u;
            for (uint32_t i = 0; i < n; i++) {
                snprintf(&text[2u * i], 3, "%02x", s_preset_rx[at + i]);
            }
            reply(text);
        }
        reply_ok();
        return;
    }
    bool put = strcmp(what, "PUT") == 0, clear = strcmp(what, "CLEAR") == 0;
    if (!put && !clear) {
        reply_err("unknown-key");
        return;
    }
    if (tiles_midi_clock_is_running() || !tiles_usb_audio_is_quiet()) {
        reply_err("playing");
        return;
    }
    if (clear) {
        tiles_preset_result_t r = tiles_preset_clear(s, tiles_flash_staging());
        r == TILES_PRESET_OK ? reply_ok() : reply_err(tiles_preset_result_name(r));
        return;
    }
    char *crc = strtok(NULL, " ");
    if (crc == NULL) {
        reply_err("crc");
        return;
    }
    s_raw_preset = true;
    s_preset_slot = s;
    s_preset_crc = (uint32_t)strtoul(crc, NULL, 16);
    s_preset_fill = 0u;
    s_raw_left = TILES_PRESET_RECORD_BYTES;
    s_raw_last_ms = to_ms_since_boot(get_absolute_time());
    snprintf(text, sizeof(text), "OK %u", (unsigned)TILES_PRESET_RECORD_BYTES);
    reply(text);
}

/* SYNTH WAVETABLE: each track's wavetable (`track <t> <bank>`, `-` for an
 * FM, bowed or tape sound) | WAVETABLE <track 1-4> <bank>: the track's
 * sound reads that wavetable now, in RAM only, until its sound changes. */
static void handle_synth_wavetable(void) {
    char *track_arg = strtok(NULL, " ");
    char *bank_arg = strtok(NULL, " ");
    char text[USB_VENDOR_LINE_MAX];
    if (track_arg == NULL) {
        for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
            int bank = tiles_audio_engine_track_wavetable(t);
            if (bank < 0) {
                snprintf(text, sizeof(text), "track %u -", (unsigned)t + 1u);
            } else {
                snprintf(text, sizeof(text), "track %u %d", (unsigned)t + 1u, bank);
            }
            reply(text);
        }
        reply_ok();
        return;
    }
    int track = atoi(track_arg);
    if (track < 1 || track > (int)TILES_AUDIO_TRACKS || bank_arg == NULL) {
        reply_err("track-1-4");
        return;
    }
    int bank = atoi(bank_arg);
    if (bank_arg[0] < '0' || bank_arg[0] > '9' || !tiles_wt_bank_id_valid((uint32_t)bank)) {
        reply_err("unknown-wavetable");
        return;
    }
    if (tiles_audio_engine_track_wavetable((uint8_t)(track - 1)) < 0) {
        reply_err("no-wavetable"); /* an FM, bowed or tape sound */
        return;
    }
    switch (tiles_usb_audio_set_wavetable((uint8_t)(track - 1), (uint8_t)bank)) {
    case TILES_SOUND_READY:
    case TILES_SOUND_CURRENT:
        reply_ok();
        return;
    case TILES_SOUND_BUILDING:
        reply("OK building");
        return;
    case TILES_SOUND_FULL:
        reply_err("full"); /* the other tracks' sounds hold every wavetable slot */
        return;
    default:
        reply_err("busy"); /* the track's last change still switching */
        return;
    }
}

/* SYNTH LIST (the sounds, then each track's) | PATCH <track 1-4>
 * <number|name> | MIDI <status hex> <data1> <data2>: a message to the
 * engine only (not sent out), to play it from the computer | WAVETABLE,
 * FX (above) |
 * BENCH: each sound's cycles per sample for one voice | BANK, VOICE
 * (above). Standalone mode only. */
static void handle_synth(void) {
    char *what = strtok(NULL, " ");
    char text[USB_VENDOR_LINE_MAX];
    if (!tiles_usb_audio_started()) {
        reply_err("standalone-only");
        return;
    }
    char name[TILES_PRESET_NAME_MAX + 1u];
    if (what != NULL && strcmp(what, "LIST") == 0) {
        for (uint8_t p = 0; p < TILES_PRESET_SLOTS; p++) {
            tiles_preset_name(p, name);
            if (name[0] != '\0') {
                snprintf(text, sizeof(text), "%u %s", (unsigned)p + 1u, name);
                reply(text);
            }
        }
        for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
            snprintf(text, sizeof(text), "track %u %s", (unsigned)t + 1u, tiles_audio_engine_track_name(t));
            reply(text);
        }
        reply_ok();
        return;
    }
    if (what != NULL && strcmp(what, "PATCH") == 0) {
        char *track_arg = strtok(NULL, " ");
        char *patch_arg = strtok(NULL, " ");
        int track = track_arg != NULL ? atoi(track_arg) : 0;
        if (track < 1 || track > (int)TILES_AUDIO_TRACKS || patch_arg == NULL) {
            reply_err("track-1-4");
            return;
        }
        int patch = -1;
        for (uint8_t p = 0; p < TILES_PRESET_SLOTS && patch < 0; p++) {
            tiles_preset_name(p, name);
            if (strcmp(patch_arg, name) == 0) {
                patch = p;
            }
        }
        if (patch < 0 && patch_arg[0] >= '0' && patch_arg[0] <= '9') {
            patch = atoi(patch_arg) - 1; /* slots 1-144, as PRESET */
        }
        if (patch >= 0 && patch < (int)TILES_PRESET_SLOTS) {
            tiles_preset_name((uint8_t)patch, name);
        }
        if (patch < 0 || patch >= (int)TILES_PRESET_SLOTS || name[0] == '\0') {
            reply_err("unknown-patch");
            return;
        }
        tiles_usb_audio_set_patch((uint8_t)(track - 1), (uint8_t)patch, false) ? reply_ok() : reply_err("busy");
        return;
    }
    if (what != NULL && strcmp(what, "WAVETABLE") == 0) {
        handle_synth_wavetable();
        return;
    }
    if (what != NULL && strcmp(what, "FX") == 0) {
        handle_synth_fx();
        return;
    }
    if (what != NULL && (strcmp(what, "BANK") == 0 || strcmp(what, "VOICE") == 0)) {
        handle_synth_bank(strcmp(what, "VOICE") == 0);
        return;
    }
    if (what != NULL && strcmp(what, "BENCH") == 0) {
        /* On core 0 with its interrupts off, ~5 ms a sound; the sound and its
         * voice in the effects' memory, which go quiet meanwhile. */
        if (tiles_fx_memory_lent()) {
            reply_err("effects memory lent (CAPTURE RELEASE)");
            return;
        }
        void *area = tiles_fx_memory_borrow();
        if (area == NULL || tiles_fx_memory_borrow_bytes() < tiles_audio_engine_bench_bytes()) {
            if (area != NULL) {
                tiles_fx_memory_return();
            }
            reply_err("busy");
            return;
        }
        m33_hw->demcr |= M33_DEMCR_TRCENA_BITS;
        m33_hw->dwt_ctrl |= M33_DWT_CTRL_CYCCNTENA_BITS;
        for (uint8_t p = 0; p < TILES_PRESET_SLOTS; p++) {
            tiles_preset_name(p, name);
            if (name[0] == '\0') {
                continue;
            }
            watchdog_update(); /* the sounds and their wavetable builds outlast the loop's 1 s */
            if (!tiles_audio_engine_bench_ready(p, area)) {
                snprintf(text, sizeof(text), "%s no-wavetable-room", name);
                reply(text);
                continue;
            }
            uint32_t irq = save_and_disable_interrupts();
            uint32_t c = tiles_audio_engine_bench(p, 2400u, bench_cycles, area);
            restore_interrupts(irq);
            snprintf(text, sizeof(text), "%s %lu", name, (unsigned long)c);
            reply(text);
        }
        tiles_fx_memory_return();
        for (uint32_t t0 = time_us_32(); tiles_fx_memory_lent() && time_us_32() - t0 < 20000u;) {
            tight_loop_contents(); /* core 1 takes the effects' memory back between two blocks */
        }
        /* The effects share core 1's state: only while it isn't rendering. */
        static const char *const k_fx_bench_names[TILES_FX_BENCH_COUNT] = {"chorus", "delay", "reverb", "drive",
                                                                          "crush",  "pump",  "resample", "clear"};
        for (uint32_t f = 0; f < TILES_FX_BENCH_COUNT && !tiles_usb_audio_get_info().streaming; f++) {
            uint32_t irq = save_and_disable_interrupts();
            uint32_t c = tiles_fx_bench(f, 2400u, bench_cycles);
            restore_interrupts(irq);
            snprintf(text, sizeof(text), "fx-%s %lu", k_fx_bench_names[f], (unsigned long)c);
            reply(text);
        }
        if (!tiles_usb_audio_get_info().streaming) {
            uint32_t irq = save_and_disable_interrupts();
            uint32_t c = tiles_master_bench(2400u, bench_cycles);
            restore_interrupts(irq);
            snprintf(text, sizeof(text), "fx-master %lu", (unsigned long)c);
            reply(text);
        }
        reply_ok();
        return;
    }
    if (what != NULL && strcmp(what, "MIDI") == 0) {
        char *st = strtok(NULL, " ");
        char *d1 = strtok(NULL, " ");
        char *d2 = strtok(NULL, " ");
        unsigned long status = st != NULL ? strtoul(st, NULL, 16) : 0u;
        if (status < 0x80u || status > 0xEFu || d1 == NULL) {
            reply_err("status-80-ef");
            return;
        }
        tiles_usb_audio_midi((uint8_t)status, (uint8_t)(atoi(d1) & 0x7F), (uint8_t)(d2 != NULL ? atoi(d2) & 0x7F : 0));
        reply_ok();
        return;
    }
    reply_err("unknown-key");
}

static void handle_line(char *line) {
    if (!take_tag(&line)) {
        reply_err("bad-tag");
        return;
    }
    char *cmd = strtok(line, " ");
    if (cmd == NULL) {
        if (s_tag[0] != '\0') {
            reply_err("missing-command"); /* a tagged request always gets an answer */
        }
        return; /* blank line: no reply, like a terminal */
    }
    char text[USB_VENDOR_LINE_MAX];

    if (strcmp(cmd, "LIST") == 0) {
        start_listing(LISTING_SETTINGS);
        return;
    }

    /* One line per setting (id, key, type, range/values, default): enough for
     * a UI to build a control without a hard-coded list. */
    if (strcmp(cmd, "SCHEMA") == 0) {
        start_listing(LISTING_SCHEMA);
        return;
    }

    /* Custom scales (profiles/content.h): SCALES lists the filled slots, one
     * SCALE PUT-shaped line each; SCALE GET/PUT/DELETE edit one slot. */
    if (strcmp(cmd, "SCALES") == 0) {
        start_listing(LISTING_SCALES);
        return;
    }
    if (strcmp(cmd, "SYNTH") == 0) {
        handle_synth();
        return;
    }
    if (strcmp(cmd, "PRESET") == 0) {
        handle_preset();
        return;
    }
    /* The app's mirror: MIRROR, or MIRROR KEYS with the keys and lights. */
    if (strcmp(cmd, "MIRROR") == 0) {
        char *what = strtok(NULL, " ");
        char line[200];
        tiles_op_mode_mirror(line, sizeof(line), what != NULL && strcmp(what, "KEYS") == 0);
        reply(line);
        return;
    }
    if (strcmp(cmd, "WAVETABLE") == 0) {
        handle_wavetable();
        return;
    }
    if (strcmp(cmd, "SAMPLE") == 0) {
        handle_sample();
        return;
    }
    /* Sensor capture (diagnostics/capture.h): START <pad> records one pad
     * (~8 s), WATCH <pad> keeps recording (the studio), STOP ends it,
     * RELEASE gives its memory back to the effects (quiet until then),
     * STATUS reports, READ streams every record held, READ <from> the live
     * rows from that sequence number on. */
    if (strcmp(cmd, "CAPTURE") == 0) {
        char *what = strtok(NULL, " ");
        char *arg = strtok(NULL, " ");
        bool watch = what != NULL && strcmp(what, "WATCH") == 0;
        if (what != NULL && (watch || strcmp(what, "START") == 0) && arg != NULL) {
            int pad = atoi(arg);
            if (pad < 1 || pad > 24) {
                reply_err("pad-1-24");
                return;
            }
            s_capture_setup.mode = tiles_expression_get_pitch_bend_mode();
            s_capture_setup.sensitivity = tiles_expression_get_pitch_bend_sensitivity();
            tiles_expression_get_press_path((uint8_t)pad, &s_capture_setup.bx, &s_capture_setup.by,
                                            &s_capture_setup.strokes);
            bool started = watch ? tiles_capture_watch((uint8_t)pad) : tiles_capture_start((uint8_t)pad);
            started ? reply_ok() : reply_err("memory-busy");
        } else if (what != NULL && strcmp(what, "STOP") == 0) {
            tiles_capture_stop();
            reply_ok();
        } else if (what != NULL && strcmp(what, "RELEASE") == 0) {
            tiles_capture_release();
            reply_ok();
        } else if (what != NULL && strcmp(what, "STATUS") == 0) {
            snprintf(text, sizeof(text), "pad=%u running=%u count=%u max=%u watching=%u total=%lu",
                     (unsigned)tiles_capture_pad(), tiles_capture_running() ? 1u : 0u,
                     (unsigned)tiles_capture_count(), (unsigned)tiles_capture_capacity(),
                     tiles_capture_watching() ? 1u : 0u, (unsigned long)tiles_capture_total());
            reply(text);
            snprintf(text, sizeof(text), "bend mode=%s sensitivity=%.9g bx=%.9g by=%.9g strokes=%u",
                     TILES_BEND_MODE_NAMES[s_capture_setup.mode % TILES_BEND_MODE_COUNT],
                     (double)s_capture_setup.sensitivity, (double)s_capture_setup.bx, (double)s_capture_setup.by,
                     (unsigned)s_capture_setup.strokes);
            reply(text);
            reply_ok();
        } else if (what != NULL && strcmp(what, "READ") == 0) {
            uint32_t total = tiles_capture_total();
            uint32_t cap = tiles_capture_capacity();
            uint32_t oldest = total > cap ? total - cap : 0u;
            uint32_t from = oldest;
            s_listing_live = arg != NULL;
            if (s_listing_live) {
                from = (uint32_t)strtoul(arg, NULL, 10);
                from = from < oldest ? oldest : (from > total ? total : from);
            }
            s_listing_end = total;
            if (s_listing_live && total - from > CAPTURE_READ_MAX_ROWS) {
                s_listing_end = from + CAPTURE_READ_MAX_ROWS;
            }
            s_listing_header = s_listing_live;
            s_listing = LISTING_CAPTURE;
            s_listing_next = from;
            fill_listing();
        } else {
            reply_err("capture-start|watch|stop|release|status|read");
        }
        return;
    }
    /* Bring-up (tools/bringup.py): which chips answer, every Hall sensor,
     * and the controls as read. */
    if (strcmp(cmd, "PROBE") == 0) {
        static const struct {
            const char *name;
            uint8_t bus, addr;
        } k_dev[] = {
            {"hall_mux1", 0u, TILES_I2C0_ADDR_HALL_MUX1},  {"hall_mux2", 0u, TILES_I2C0_ADDR_HALL_MUX2},
            {"hall_mux3", 0u, TILES_I2C0_ADDR_HALL_MUX3},  {"touch1", 0u, TILES_I2C0_ADDR_TOUCH1},
            {"touch2", 0u, TILES_I2C0_ADDR_TOUCH2},        {"led_select", 1u, TILES_I2C1_ADDR_LED_MUX_TCA9554},
            {"haptic1", 1u, TILES_I2C1_ADDR_HAPTIC_PCA9685_1}, {"haptic2", 1u, TILES_I2C1_ADDR_HAPTIC_PCA9685_2},
#if TILES_BOARD_FIRST_EDITION
            {"keys", 1u, TILES_I2C1_ADDR_KEYS_TCA9555},
#endif
        };
        reply("board=" TILES_BOARD_NAME);
        for (uint32_t i = 0; i < sizeof(k_dev) / sizeof(k_dev[0]); i++) {
            uint8_t b;
            bool ok = tiles_i2c_read(k_dev[i].bus ? i2c1 : i2c0, k_dev[i].addr, &b, 1, false);
            snprintf(text, sizeof(text), "chip.%s=i2c%u 0x%02X %s", k_dev[i].name, (unsigned)k_dev[i].bus,
                     (unsigned)k_dev[i].addr, ok ? "ok" : "missing");
            reply(text);
        }
        unsigned hall_ok = 0;
        int at = snprintf(text, sizeof(text), "hall.missing=");
        for (uint8_t pad = 1; pad <= TILES_NUM_PADS; pad++) {
            int16_t z;
            bool rest;
            if (tiles_hall_get_rest(pad, &z, &rest)) {
                hall_ok++;
            } else if (at < (int)sizeof(text) - 4) {
                at += snprintf(text + at, sizeof(text) - (size_t)at, "%u,", (unsigned)pad);
            }
        }
        reply(text);
        snprintf(text, sizeof(text), "hall.sensors=%u/%u", hall_ok, (unsigned)TILES_NUM_PADS);
        reply(text);
#if TILES_BOARD_FIRST_EDITION
        uint8_t reg = 0u, keys = 0xFFu;
        bool keys_ok = tiles_i2c_write(i2c1, TILES_I2C1_ADDR_KEYS_TCA9555, &reg, 1, true) &&
                       tiles_i2c_read(i2c1, TILES_I2C1_ADDR_KEYS_TCA9555, &keys, 1, false);
        snprintf(text, sizeof(text), "keys.raw=0x%02X %s", (unsigned)keys, keys_ok ? "ok" : "unread");
        reply(text);
        int32_t enc;
        bool enc_ok;
        tiles_controls_raw(&enc, &enc_ok);
        snprintf(text, sizeof(text), "encoder=%ld %s", (long)enc, enc_ok ? "ok" : "no-pio");
        reply(text);
        snprintf(text, sizeof(text), "stereo_out=%s underruns=%lu", tiles_usb_audio_out_running() ? "running" : "off",
                 (unsigned long)tiles_usb_audio_out_underruns());
        reply(text);
        /* The stereo out's pins as their pads read them for 2 ms: edges
         * seen (LRCK ~192; BCK aliases), and XSMT driven vs on the pin. */
        uint32_t was = gpio_get_all(), lr = 0, bck = 0, din = 0, t0 = time_us_32();
        while (time_us_32() - t0 < 2000u) {
            uint32_t now = gpio_get_all(), flip = now ^ was;
            lr += (flip >> TILES_GPIO_I2S_LRCK) & 1u;
            bck += (flip >> TILES_GPIO_I2S_BCK) & 1u;
            din += (flip >> TILES_GPIO_I2S_DIN) & 1u;
            was = now;
        }
        snprintf(text, sizeof(text), "dac.pins=xsmt %u/%u lrck %lu bck %lu din %lu",
                 (unsigned)gpio_get_out_level(TILES_GPIO_DAC_XSMT), (unsigned)gpio_get(TILES_GPIO_DAC_XSMT),
                 (unsigned long)lr, (unsigned long)bck, (unsigned long)din);
        reply(text);
#endif
        snprintf(text, sizeof(text), "volume=%u", (unsigned)(tiles_controls_volume() * 1000.0f + 0.5f));
        reply(text);
        snprintf(text, sizeof(text), "power.source=%s",
                 gpio_get(TILES_GPIO_POWER_SOURCE_STATUS) ? "usb" : "external-12v");
        reply(text);
        reply_ok();
        return;
    }
    /* Every pad's Hall reading now, one row each (the studio's grid). */
    if (strcmp(cmd, "HALL") == 0) {
        start_listing(LISTING_HALL);
        return;
    }
    /* Live tuning (services/tune.h), lost at power-off: TUNE lists every
     * key, TUNE SET <key> <value>, TUNE RESET [<key>]. */
    if (strcmp(cmd, "TUNE") == 0) {
        char *what = strtok(NULL, " ");
        char *key = strtok(NULL, " ");
        if (what == NULL || strcmp(what, "LIST") == 0) {
            start_listing(LISTING_TUNE);
        } else if (strcmp(what, "SET") == 0) {
            switch (tiles_tune_set(key, strtok(NULL, " "))) {
            case TILES_TUNE_OK:
                reply_ok();
                break;
            case TILES_TUNE_UNKNOWN_KEY:
                reply_err("unknown-key");
                break;
            case TILES_TUNE_OUT_OF_RANGE:
                reply_err("out-of-range");
                break;
            case TILES_TUNE_CONFLICT:
                reply_err("conflict");
                break;
            case TILES_TUNE_BAD_VALUE:
            default:
                reply_err("bad-value");
                break;
            }
        } else if (strcmp(what, "RESET") == 0) {
            if (tiles_tune_reset(key)) {
                reply_ok();
            } else {
                reply_err("unknown-key");
            }
        } else {
            reply_err("tune-list|set|reset");
        }
        return;
    }
    /* Learned press paths (services/bend_core.h): PATHS lists them, RESET
     * forgets them all. */
    if (strcmp(cmd, "BEND") == 0) {
        char *what = strtok(NULL, " ");
        if (what != NULL && strcmp(what, "PATHS") == 0) {
            start_listing(LISTING_PATHS);
        } else if (what != NULL && strcmp(what, "RESET") == 0) {
            tiles_expression_reset_press_paths();
            reply_ok();
        } else {
            reply_err("bend-paths|reset");
        }
        return;
    }
    if (strcmp(cmd, "SCALE") == 0) {
        handle_scale();
        return;
    }
    if (strcmp(cmd, "MENU") == 0) {
        handle_menu();
        return;
    }

    /* CONTENT LIST: every record in the content store (packs show here);
     * CONTENT CLEAR: wipe it (all custom scales, everything). */
    if (strcmp(cmd, "CONTENT") == 0) {
        char *what = strtok(NULL, " ");
        if (what != NULL && strcmp(what, "LIST") == 0) {
            start_listing(LISTING_CONTENT);
        } else if (what != NULL && strcmp(what, "CLEAR") == 0) {
            reply_content_result(tiles_content_clear());
        } else {
            reply_err(what == NULL ? "missing-key" : "unknown-key");
        }
        return;
    }

    /* Unit, firmware version, then flash-store status (for "did it save?"). */
#if TILES_DSP_BENCH
    /* BENCH START runs the DSP stress test on core 1; BENCH reports it
     * (one line per kernel: cycles per sample per voice), or "running".
     * BENCH SOAK <ms> <cached 0|1> streams the sample slots from flash. */
    if (strcmp(cmd, "BENCH") == 0) {
        char *what = strtok(NULL, " ");
        if (what != NULL && strcmp(what, "START") == 0) {
            tiles_usb_audio_bench_start();
            reply_ok();
            return;
        }
        if (what != NULL && strcmp(what, "SOAK") == 0) {
            char *ms = strtok(NULL, " ");
            char *cached = strtok(NULL, " ");
            if (ms == NULL || cached == NULL) {
                reply_err("missing-arg");
                return;
            }
            uint32_t soak_ms = (uint32_t)strtoul(ms, NULL, 10);
            tiles_usb_audio_bench_soak(soak_ms > 60000u ? 60000u : soak_ms, cached[0] == '1');
            reply_ok();
            return;
        }
        const tiles_dsp_bench_t *b = tiles_usb_audio_bench_result();
        if (b == NULL) {
            reply("running");
        } else {
            snprintf(text, sizeof(text), "clk_mhz=%lu", (unsigned long)b->clk_mhz);
            reply(text);
            for (uint32_t i = 0; i < b->count; i++) {
                snprintf(text, sizeof(text), "%s units=%lu cycles=%lu.%03lu peak=%ld", b->item[i].name,
                         (unsigned long)b->item[i].units, (unsigned long)(b->item[i].milli_cycles / 1000u),
                         (unsigned long)(b->item[i].milli_cycles % 1000u), (long)b->item[i].peak_milli);
                reply(text);
            }
        }
        reply_ok();
        return;
    }
#endif
    if (strcmp(cmd, "INFO") == 0) {
        tiles_settings_persist_info_t info = tiles_settings_persist_get_info();
        snprintf(text, sizeof(text), "unit=%u/%u", (unsigned)TILES_UNIT_NUMBER, (unsigned)TILES_UNIT_COUNT);
        reply(text);
        /* Rev A0 is the pre-production board (units 1-4). */
        snprintf(text, sizeof(text), "board=%s%s", TILES_BOARD_NAME, TILES_BOARD_FIRST_EDITION ? "" : " pre-production");
        reply(text);
        snprintf(text, sizeof(text), "controls.volume=%u", (unsigned)(tiles_controls_volume() * 1000.0f + 0.5f));
        reply(text);
#if TILES_BOARD_FIRST_EDITION
        snprintf(text, sizeof(text), "controls.jack_sense=%d keys_read_fails=%lu", tiles_buttons_jack_sense() ? 1 : 0,
                 (unsigned long)tiles_buttons_keys_read_fails());
        reply(text);
        snprintf(text, sizeof(text), "audio.out_stalls=%lu", (unsigned long)tiles_i2s_out_stalls());
        reply(text);
        snprintf(text, sizeof(text), "audio.out_underruns=%lu", (unsigned long)tiles_usb_audio_out_underruns());
        reply(text);
        snprintf(text, sizeof(text), "audio.out_cuts=%lu", (unsigned long)tiles_usb_audio_out_cuts());
        reply(text);
        tiles_audio_pop_t pop = tiles_usb_audio_last_pop();
        if (pop.ms == 0u) {
            snprintf(text, sizeof(text), "audio.last_pop=never");
        } else {
            snprintf(text, sizeof(text), "audio.last_pop=%lu s ago, %s, load %u %%, %u voices",
                     (unsigned long)((to_ms_since_boot(get_absolute_time()) - pop.ms) / 1000u), pop.cut ? "a save over a sound" : "a late block",
                     (unsigned)pop.load_pct, (unsigned)pop.voices);
        }
        reply(text);
        uint32_t slow, longest_us, between_us, low;
        tiles_usb_audio_out_slow(&slow, &longest_us, &between_us, &low);
        snprintf(text, sizeof(text), "audio.out_slow=%lu, longest %lu us, between %lu us, ready %lu", (unsigned long)slow,
                 (unsigned long)longest_us, (unsigned long)between_us, (unsigned long)low);
        reply(text);
#endif
        if (TILES_FW_POINT == 0u) {
            snprintf(text, sizeof(text), "firmware=%s.%u", TILES_FW_STAGE_NAME, (unsigned)TILES_FW_BUILD);
        } else {
            snprintf(text, sizeof(text), "firmware=%s.%u.%u", TILES_FW_STAGE_NAME, (unsigned)TILES_FW_BUILD,
                     (unsigned)TILES_FW_POINT);
        }
        reply(text);
        snprintf(text, sizeof(text), "settings=%u", (unsigned)tiles_settings_count());
        reply(text);
        tiles_power_state_t power = tiles_power_get_state();
        static const char *const k_power_names[] = {"usb_only", "external_only", "usb_and_external", "fault"};
        snprintf(text, sizeof(text), "power=%s", (unsigned)power.mode < 4u ? k_power_names[power.mode] : "unknown");
        reply(text);
        snprintf(text, sizeof(text), "power.budget_ma=%lu", (unsigned long)power.main_5v_budget_ma);
        reply(text);
        snprintf(text, sizeof(text), "power.led_ceiling_percent=%u", (unsigned)power.led_brightness_ceiling_percent);
        reply(text);
        snprintf(text, sizeof(text), "power.haptic_voices=%u", (unsigned)power.max_haptic_voices);
        reply(text);
        snprintf(text, sizeof(text), "store.loaded=%d", info.loaded ? 1 : 0);
        reply(text);
        snprintf(text, sizeof(text), "store.restored=%u", (unsigned)info.applied);
        reply(text);
        snprintf(text, sizeof(text), "store.slot=%d", (int)info.kv.newest);
        reply(text);
        snprintf(text, sizeof(text), "store.seq=%lu", (unsigned long)(info.kv.newest < 0 ? 0u : info.kv.seq[info.kv.newest]));
        reply(text);
        snprintf(text, sizeof(text), "store.saved_bytes=%u", (unsigned)info.saved_bytes);
        reply(text);
        snprintf(text, sizeof(text), "store.writes=%lu", (unsigned long)info.kv.writes);
        reply(text);
        snprintf(text, sizeof(text), "store.last_result=%s", kv_result_name(info.kv.last_result));
        reply(text);
        snprintf(text, sizeof(text), "store.pending=%d", info.pending ? 1 : 0);
        reply(text);
        snprintf(text, sizeof(text), "store.failures=%lu", (unsigned long)info.save_failures);
        reply(text);
        tiles_content_info_t content = tiles_content_get_info();
        snprintf(text, sizeof(text), "content.storage=%s",
                 !content.storage ? "none" : (content.newer_format ? "newer-format" : "ok"));
        reply(text);
        snprintf(text, sizeof(text), "content.scales=%u/%u", (unsigned)content.scales,
                 (unsigned)TILES_NOTE_MAP_NUM_CUSTOM_SCALES);
        reply(text);
        snprintf(text, sizeof(text), "content.records=%u", (unsigned)content.records);
        reply(text);
        snprintf(text, sizeof(text), "content.bytes=%u/%u", (unsigned)content.used_bytes,
                 (unsigned)content.capacity_bytes);
        reply(text);
        snprintf(text, sizeof(text), "content.writes=%lu", (unsigned long)content.kv.writes);
        reply(text);
        snprintf(text, sizeof(text), "content.last_result=%s", kv_result_name(content.kv.last_result));
        reply(text);
        tiles_usb_audio_info_t audio = tiles_usb_audio_get_info();
        snprintf(text, sizeof(text), "device.mode=%s", tiles_device_mode_is_standalone() ? "standalone" : "controller");
        reply(text);
        tiles_op_mode_nav_info(text, sizeof(text));
        reply(text);
        snprintf(text, sizeof(text), "audio.streaming=%d", audio.streaming ? 1 : 0);
        reply(text);
        snprintf(text, sizeof(text), "audio.packets=%lu", (unsigned long)audio.packets);
        reply(text);
        snprintf(text, sizeof(text), "audio.late_frames=%lu", (unsigned long)audio.late_frames);
        reply(text);
        snprintf(text, sizeof(text), "audio.underruns=%lu", (unsigned long)audio.underruns);
        reply(text);
        snprintf(text, sizeof(text), "audio.host=%s, %lu gaps, %lu-%lu frames ready", audio.host_on ? "playing" : "off",
                 (unsigned long)audio.host_gaps, (unsigned long)audio.host_low, (unsigned long)audio.host_high);
        reply(text);
        snprintf(text, sizeof(text), "audio.usb_gap_us=%lu", (unsigned long)audio.usb_gap_us);
        reply(text);
        snprintf(text, sizeof(text), "audio.fx=%s", audio.fx_lent ? "lent" : "on");
        reply(text);
        snprintf(text, sizeof(text), "audio.fx_cost=%lu", (unsigned long)audio.fx_cost);
        reply(text);
        tiles_midi_in_jacks_t jacks = tiles_midi_in_jacks();
        snprintf(text, sizeof(text), "midi.jacks=%lu to the computer, %lu from it, %lu dropped",
                 (unsigned long)jacks.to_computer, (unsigned long)jacks.from_computer, (unsigned long)jacks.dropped);
        reply(text);
        snprintf(text, sizeof(text), "audio.midi_drops=%lu", (unsigned long)audio.midi_drops);
        reply(text);
        snprintf(text, sizeof(text), "audio.voices=%u", (unsigned)audio.voices);
        reply(text);
        snprintf(text, sizeof(text), "audio.load_pct=%u", (unsigned)audio.load_pct);
        reply(text);
        snprintf(text, sizeof(text), "audio.load_peak_pct=%u", (unsigned)audio.load_peak_pct);
        reply(text);
        snprintf(text, sizeof(text), "audio.stack_free=%lu", (unsigned long)audio.stack_free);
        reply(text);
        snprintf(text, sizeof(text), "audio.help_stack_free=%lu", (unsigned long)audio.help_stack_free);
        reply(text);
        snprintf(text, sizeof(text), "stack0_free=%lu", (unsigned long)stack0_free());
        reply(text);
        snprintf(text, sizeof(text), "audio.cut=%lu", (unsigned long)tiles_audio_engine_cut_count());
        reply(text);
        snprintf(text, sizeof(text), "audio.resting=%lu", (unsigned long)audio.resting);
        reply(text);
        snprintf(text, sizeof(text), "audio.shed=%lu", (unsigned long)audio.shed);
        reply(text);
        uint32_t peak_milli = (uint32_t)(audio.master.peak * 1000.0f + 0.5f);
        snprintf(text, sizeof(text), "audio.mix_peak=%lu.%03lu", (unsigned long)(peak_milli / 1000u),
                 (unsigned long)(peak_milli % 1000u));
        reply(text);
        snprintf(text, sizeof(text), "audio.knee=%lu", (unsigned long)audio.master.knee);
        reply(text);
        snprintf(text, sizeof(text), "audio.clips=%lu", (unsigned long)audio.master.clips);
        reply(text);
        snprintf(text, sizeof(text), "audio.rescues=%lu", (unsigned long)audio.master.rescues);
        reply(text);
        snprintf(text, sizeof(text), "audio.drums=%u", (unsigned)audio.drum_voices);
        reply(text);
        snprintf(text, sizeof(text), "audio.drum_underruns=%lu", (unsigned long)audio.drum_underruns);
        reply(text);
        snprintf(text, sizeof(text), "audio.helped_pct=%u", (unsigned)(tiles_audio_engine_helped() * 100.0f));
        reply(text);
        snprintf(text, sizeof(text), "audio.cost=%u,%u,%u,%u", (unsigned)audio.cost[0], (unsigned)audio.cost[1],
                 (unsigned)audio.cost[2], (unsigned)audio.cost[3]);
        reply(text);
        if (tiles_usb_audio_started()) {
            snprintf(text, sizeof(text), "audio.patch=%s,%s,%s,%s", tiles_audio_engine_track_name(0),
                     tiles_audio_engine_track_name(1), tiles_audio_engine_track_name(2),
                     tiles_audio_engine_track_name(3));
            reply(text);
            char slots[48];
            tiles_audio_engine_wt_slots(slots, sizeof(slots));
            snprintf(text, sizeof(text), "audio.wt=%s", slots);
            reply(text);
            snprintf(text, sizeof(text), "audio.wt_build=%lu ms, step %lu us",
                     (unsigned long)tiles_audio_engine_wt_build_ms(), (unsigned long)tiles_audio_engine_wt_step_us());
            reply(text);
        }
        tiles_buttons_pca_health_t pca = tiles_buttons_pca_health();
        snprintf(text, sizeof(text), "pca.mode1=%02x,%02x", (unsigned)pca.mode1[0], (unsigned)pca.mode1[1]);
        reply(text);
        snprintf(text, sizeof(text), "pca.resets=%lu", (unsigned long)pca.resets);
        reply(text);
        snprintf(text, sizeof(text), "pca.read_fails=%lu", (unsigned long)pca.read_fails);
        reply(text);
        snprintf(text, sizeof(text), "flash.lockout_fails=%lu", (unsigned long)tiles_flash_lockout_fails());
        reply(text);
        tiles_loop_stats_t loop = tiles_loop_stats_get();
        snprintf(text, sizeof(text), "loop.avg_us=%lu", (unsigned long)loop.avg_us);
        reply(text);
        snprintf(text, sizeof(text), "loop.max_us=%lu", (unsigned long)loop.max_us);
        reply(text);
        snprintf(text, sizeof(text), "loop.max_ever_us=%lu", (unsigned long)loop.max_ever_us);
        reply(text);
        reply("loop.parts=" TILES_LOOP_PART_NAMES);
        for (uint32_t k = 0; k < 2u; k++) {
            const uint16_t *v = k == 0u ? loop.part_avg_us : loop.part_max_us;
            int at = snprintf(text, sizeof(text), "loop.part_%s_us=", k == 0u ? "avg" : "max");
            for (uint32_t p = 0; p < TILES_LOOP_PARTS && at > 0 && (size_t)at < sizeof(text); p++) {
                at += snprintf(text + at, sizeof(text) - (size_t)at, p == 0u ? "%u" : ",%u", (unsigned)v[p]);
            }
            reply(text);
        }
        tiles_hall_rest_info_t rest = tiles_hall_get_rest_info();
        snprintf(text, sizeof(text), "hall.rezeros=%lu", (unsigned long)rest.rezeros);
        reply(text);
        snprintf(text, sizeof(text), "hall.unconfirmed=%u", (unsigned)rest.unconfirmed);
        reply(text);
        snprintf(text, sizeof(text), "hall.reinits=%lu", (unsigned long)rest.reinits);
        reply(text);
        snprintf(text, sizeof(text), "hall.dead=%u", (unsigned)rest.dead);
        reply(text);
        tiles_touch_info_t touch = tiles_touch_get_info();
        snprintf(text, sizeof(text), "touch.recoveries=%lu", (unsigned long)touch.recoveries);
        reply(text);
        snprintf(text, sizeof(text), "touch.recharges=%lu", (unsigned long)touch.recharges);
        reply(text);
        snprintf(text, sizeof(text), "touch.fixed=%u", (unsigned)touch.fixed);
        reply(text);
        snprintf(text, sizeof(text), "touch.by_key=%lu", (unsigned long)touch.by_key);
        reply(text);
        snprintf(text, sizeof(text), "tune.changed=%u", (unsigned)tiles_tune_changed());
        reply(text);
        snprintf(text, sizeof(text), "boot.ms=%lu", (unsigned long)loop.boot_ms);
        reply(text);
        const tiles_fault_t *fault = tiles_fault_last();
        if (fault != NULL) {
            snprintf(text, sizeof(text), "fault=core%lu pc=%08lx lr=%08lx cfsr=%08lx hfsr=%08lx bfar=%08lx sp=%08lx",
                     (unsigned long)fault->core, (unsigned long)fault->pc, (unsigned long)fault->lr,
                     (unsigned long)fault->cfsr, (unsigned long)fault->hfsr, (unsigned long)fault->bfar,
                     (unsigned long)fault->sp);
            reply(text);
            snprintf(text, sizeof(text), "fault.callers=%08lx,%08lx,%08lx,%08lx", (unsigned long)fault->callers[0],
                     (unsigned long)fault->callers[1], (unsigned long)fault->callers[2],
                     (unsigned long)fault->callers[3]);
            reply(text);
            snprintf(text, sizeof(text), "fault.code=%08lx flash=%08lx psr=%08lx", (unsigned long)fault->code,
                     (unsigned long)fault->code_flash, (unsigned long)fault->psr);
            reply(text);
            snprintf(text, sizeof(text), "fault.message=%s", fault->message);
        } else {
            snprintf(text, sizeof(text), "fault=none");
        }
        reply(text);
        const tiles_fault_saved_t *saved = tiles_fault_saved();
        if (saved != NULL) {
            snprintf(text, sizeof(text), "fault.saved=%s image=%lu count=%lu", saved->firmware,
                     (unsigned long)saved->image_bytes, (unsigned long)saved->count);
            reply(text);
            snprintf(text, sizeof(text),
                     "fault.saved_at=core%lu pc=%08lx lr=%08lx cfsr=%08lx hfsr=%08lx bfar=%08lx sp=%08lx",
                     (unsigned long)saved->fault.core, (unsigned long)saved->fault.pc, (unsigned long)saved->fault.lr,
                     (unsigned long)saved->fault.cfsr, (unsigned long)saved->fault.hfsr,
                     (unsigned long)saved->fault.bfar, (unsigned long)saved->fault.sp);
            reply(text);
            snprintf(text, sizeof(text), "fault.saved_callers=%08lx,%08lx,%08lx,%08lx",
                     (unsigned long)saved->fault.callers[0], (unsigned long)saved->fault.callers[1],
                     (unsigned long)saved->fault.callers[2], (unsigned long)saved->fault.callers[3]);
            reply(text);
            snprintf(text, sizeof(text), "fault.saved_code=%08lx flash=%08lx psr=%08lx", (unsigned long)saved->fault.code,
                     (unsigned long)saved->fault.code_flash, (unsigned long)saved->fault.psr);
            reply(text);
            static const char k_prefix[] = "fault.saved_"; /* saved_doing, saved_power, saved_sound */
            memcpy(text, k_prefix, sizeof(k_prefix));
            for (uint8_t i = 0; tiles_fault_doing_text(&saved->doing, i, &text[sizeof(k_prefix) - 1u],
                                                       sizeof(text) - (sizeof(k_prefix) - 1u)); i++) {
                reply(text);
            }
            snprintf(text, sizeof(text), "fault.saved_message=%s", saved->fault.message);
        } else {
            snprintf(text, sizeof(text), "fault.saved=none");
        }
        reply(text);
        snprintf(text, sizeof(text), "boot.reset=%s (0x%08lx)", tiles_fault_reset_cause(),
                 (unsigned long)tiles_fault_reset_bits());
        reply(text);
        snprintf(text, sizeof(text), "uptime_s=%lu", (unsigned long)(to_ms_since_boot(get_absolute_time()) / 1000u));
        reply(text);
        snprintf(text, sizeof(text), "clk_khz=%lu", (unsigned long)tiles_chip_clk_khz());
        reply(text);
        snprintf(text, sizeof(text), "vreg_mv=%lu", (unsigned long)tiles_chip_vreg_mv());
        reply(text);
        snprintf(text, sizeof(text), "temp_c=%.1f", (double)tiles_chip_temp_c());
        reply(text);
        memcpy(text, "dips=", 5u);
        tiles_fault_dips_text((uint8_t)tiles_chip_dips(), &text[5], sizeof(text) - 5u);
        reply(text);
        snprintf(text, sizeof(text), "boot.hang=%s",
                 tiles_boot_stage_last_hang() != NULL ? tiles_boot_stage_last_hang() : "none");
        reply(text);
        snprintf(text, sizeof(text), "boot.sensors_ms=%lu", (unsigned long)rest.boot_ms);
        reply(text);
        tiles_op_mode_seq_store_info_t seq = tiles_op_mode_get_seq_store_info();
        snprintf(text, sizeof(text), "seq.storage=%s", seq.storage ? "ok" : "none");
        reply(text);
        snprintf(text, sizeof(text), "seq.saved_bytes=%u", (unsigned)seq.saved_bytes);
        reply(text);
        snprintf(text, sizeof(text), "seq.saves=%lu", (unsigned long)seq.saves);
        reply(text);
        snprintf(text, sizeof(text), "seq.pending=%d", seq.pending ? 1 : 0);
        reply(text);
        snprintf(text, sizeof(text), "seq.truncated=%d", seq.truncated ? 1 : 0);
        reply(text);
        {
            /* The groups the active mode overrides now (mode_overrides.h): "melodic:scale,lighting", "none". */
            int8_t m = tiles_ov_active();
            static const char *const k_groups[TILES_OV_GROUPS] = {"scale", "lighting", "expression"};
            int n = snprintf(text, sizeof(text), "overrides=%s", m >= 0 ? tiles_ov_mode_name((uint8_t)m) : "none");
            char sep = ':';
            for (uint8_t g = 0; m >= 0 && g < TILES_OV_GROUPS && n > 0 && n < (int)sizeof(text); g++) {
                if (tiles_ov_group_live(g)) {
                    n += snprintf(text + n, sizeof(text) - (size_t)n, "%c%s", sep, k_groups[g]);
                    sep = ',';
                }
            }
            reply(text);
        }
        tiles_drum_seq_store_info_t drums = tiles_drum_seq_get_store_info();
        snprintf(text, sizeof(text), "drums.storage=%s", drums.storage ? "ok" : "none");
        reply(text);
        snprintf(text, sizeof(text), "drums.saved_bytes=%u", (unsigned)drums.saved_bytes);
        reply(text);
        snprintf(text, sizeof(text), "drums.saves=%lu", (unsigned long)drums.saves);
        reply(text);
        snprintf(text, sizeof(text), "drums.pending=%d", drums.pending ? 1 : 0);
        reply(text);
        tiles_play_state_info_t play = tiles_play_state_get_info();
        snprintf(text, sizeof(text), "state.storage=%s", play.storage ? "ok" : "none");
        reply(text);
        if (play.have_saved) {
            snprintf(text, sizeof(text), "state.saved=mode:%u scale:%u octave:%d key:%d", (unsigned)play.mode,
                     (unsigned)play.scale, (int)play.octave, (int)play.key);
            reply(text);
        }
        snprintf(text, sizeof(text), "state.saves=%lu", (unsigned long)play.saves);
        reply(text);
        snprintf(text, sizeof(text), "state.pending=%d", play.pending ? 1 : 0);
        reply(text);
        reply_ok();
        return;
    }

    /* TOUCH: every pad's electrode: touched, filtered reading, baseline and
     * how far below the baseline it is (a touch needs touch.threshold);
     * key=1: a pressed key with no finger sensed. */
    if (strcmp(cmd, "TOUCH") == 0) {
        for (uint8_t pad = 1u; pad <= 24u; pad++) {
            uint16_t filtered = 0, baseline = 0;
            bool ok = tiles_touch_read_electrode(pad, &filtered, &baseline);
            const char *key = tiles_touch_key_pressed(pad) && !tiles_touch_is_sensed(pad) ? " key=1" : "";
            snprintf(text, sizeof(text), "pad=%u touched=%d filtered=%u baseline=%u delta=%d%s%s", (unsigned)pad,
                     tiles_touch_is_touched(pad) ? 1 : 0, (unsigned)filtered, (unsigned)baseline,
                     (int)baseline - (int)filtered, key, ok ? "" : " read=fail");
            reply(text);
        }
        reply_ok();
        return;
    }

    /* HAPTICS: per-pad counts (haptics.h) and the global state; HAPTICS
     * RESET clears the counts. */
    if (strcmp(cmd, "HAPTICS") == 0) {
        char *what = strtok(NULL, " ");
        if (what != NULL && strcmp(what, "RESET") == 0) {
            tiles_haptics_reset_stats();
            reply_ok();
            return;
        }
        snprintf(text, sizeof(text), "intensity=%.2f silenced=%d voices=%u", (double)tiles_haptics_get_intensity(),
                 tiles_haptics_is_silenced() ? 1 : 0, (unsigned)tiles_power_get_state().max_haptic_voices);
        reply(text);
        for (uint8_t pad = 1u; pad <= 24u; pad++) {
            tiles_haptics_pad_stats_t st = tiles_haptics_pad_stats(pad);
            snprintf(text, sizeof(text), "pad=%u asked=%u started=%u pulses=%u stops=%u cancelled=%u crowded=%u dropped=%u phase=%u drive=%.2f",
                     (unsigned)pad, (unsigned)st.asked, (unsigned)st.started, (unsigned)st.pulses, (unsigned)st.stops,
                     (unsigned)st.cancelled, (unsigned)st.crowded, (unsigned)st.dropped, (unsigned)st.phase,
                     (double)tiles_haptics_drive(pad));
            reply(text);
        }
        reply_ok();
        return;
    }

    /* Bench tests for measuring current (tools/README.md "Current tests"):
     *   TEST LEDS <0-100>         every LED white at that % of full scale
     *   TEST MOTORS <n> [duty%]   pads 1..n's motors (capped at the power
     *                             mode's voices) for 8 s; duty default 100
     *   TEST MOTOR <pad> [duty%]  one pad's motor for 1 s
     *   TEST AMP ON|AUTO          First Edition: the DAC and amp held on
     *                             in silence (noise tests), or with sound
     *   TEST OFF                  all off, normal rendering back */
    /* INPUT ENC TURN <n>, INPUT ENC DOWN|UP|CLICK, INPUT POT <0-1000>: the
     * encoder and the volume knob played from the computer (controls.h,
     * tools/controls/). */
    if (strcmp(cmd, "INPUT") == 0) {
        static const char *const k_names[TILES_CONTROL_COUNT] = {"ENC"};
        char *name = strtok(NULL, " ");
        char *action = strtok(NULL, " ");
        char *amount = strtok(NULL, " ");
        if (name != NULL && strcmp(name, "POT") == 0 && action != NULL) {
            char *end;
            long v = strtol(action, &end, 10);
            if (end == action || *end != '\0') {
                reply_err("usage-INPUT-POT-0-1000"); /* the old CLICK isn't a level */
                return;
            }
            tiles_controls_set_volume((float)(v < 0 ? 0 : v > 1000 ? 1000 : v) / 1000.0f);
            reply_ok();
            return;
        }
        int control = -1;
        for (int k = 0; name != NULL && k < (int)TILES_CONTROL_COUNT; k++) {
            control = strcmp(name, k_names[k]) == 0 ? k : control;
        }
        if (control < 0 || action == NULL) {
            reply_err("usage-INPUT-ENC-TURN-n|DOWN|UP|CLICK|POT-0-1000");
            return;
        }
        if (strcmp(action, "TURN") == 0 && amount != NULL) {
            long n = strtol(amount, NULL, 10);
            tiles_controls_turn((uint8_t)control, (int16_t)(n > 100 ? 100 : n < -100 ? -100 : n));
        } else if (strcmp(action, "DOWN") == 0 || strcmp(action, "UP") == 0) {
            tiles_controls_press((uint8_t)control, strcmp(action, "DOWN") == 0);
        } else if (strcmp(action, "CLICK") == 0) {
            tiles_controls_press((uint8_t)control, true);
            tiles_controls_press((uint8_t)control, false);
        } else {
            reply_err("usage-INPUT-ENC-TURN-n|DOWN|UP|CLICK|POT-0-1000");
            return;
        }
        reply_ok();
        return;
    }

    if (strcmp(cmd, "TEST") == 0) {
        char *what = strtok(NULL, " ");
        char *arg = strtok(NULL, " ");
        char *arg2 = strtok(NULL, " ");
        if (what != NULL && strcmp(what, "LEDS") == 0 && arg != NULL) {
            int percent = atoi(arg);
            if (percent < 0 || percent > 100) {
                reply_err("percent-0-100");
                return;
            }
            tiles_lighting_set_test_white((uint8_t)percent);
            reply_ok();
            return;
        }
        if (what != NULL && strcmp(what, "MOTORS") == 0 && arg != NULL) {
            int count = atoi(arg);
            int duty = arg2 != NULL ? atoi(arg2) : 100;
            if (count < 0 || count > 24 || duty < 0 || duty > 100) {
                reply_err("motors-0-24-duty-0-100");
                return;
            }
            uint8_t started = tiles_haptics_test_motors((uint8_t)count, (float)duty / 100.0f);
            snprintf(text, sizeof(text), "motors=%u", (unsigned)started);
            reply(text);
            reply_ok();
            return;
        }
        if (what != NULL && strcmp(what, "MOTOR") == 0 && arg != NULL) {
            int pad = atoi(arg);
            int duty = arg2 != NULL ? atoi(arg2) : 100;
            if (pad < 1 || pad > 24 || duty < 0 || duty > 100) {
                reply_err("pad-1-24-duty-0-100");
                return;
            }
            tiles_haptics_test_motor((uint8_t)pad, (float)duty / 100.0f);
            reply_ok();
            return;
        }
        /* TEST FEEL strike follow edge (0-100 each) | OFF: every sound felt so. */
        if (what != NULL && strcmp(what, "FEEL") == 0 && arg != NULL) {
            char *arg3 = strtok(NULL, " ");
            if (strcmp(arg, "OFF") == 0) {
                tiles_haptics_try_feel(NULL);
            } else if (arg2 != NULL && arg3 != NULL) {
                const int v[3] = {atoi(arg), atoi(arg2), atoi(arg3)};
                float f[3];
                for (uint8_t i = 0; i < 3u; i++) {
                    f[i] = (float)(v[i] < 0 ? 0 : v[i] > 100 ? 100 : v[i]) * 0.01f;
                }
                tiles_haptics_try_feel(&(tiles_feel_t){f[0], f[1], f[2]});
            } else {
                reply_err("usage-TEST-FEEL-strike-follow-edge-0-100|OFF");
                return;
            }
            reply_ok();
            return;
        }
        if (what != NULL && strcmp(what, "AMP") == 0 && arg != NULL) {
            tiles_i2s_out_force_on(strcmp(arg, "ON") == 0);
            reply_ok();
            return;
        }
        if (what != NULL && strcmp(what, "OFF") == 0) {
            tiles_haptics_test_stop();
            tiles_lighting_set_test_white(0u);
            tiles_i2s_out_force_on(false);
            reply_ok();
            return;
        }
        if (what != NULL && strcmp(what, "MODE") == 0 && arg != NULL) {
            /* Switch mode without the pads (loop-timing checks per mode). */
            if (tiles_op_mode_test_set_mode(arg)) {
                reply_ok();
            } else {
                reply_err("mode-melodic|duet|sequencer|bass|ableton|drums|volca|prism|bounce|ripples|sand|orbits|cradle|deck|arp");
            }
            return;
        }
        /* TEST DECK STEP|PLAY|STOP|STATE: the Deck's tapes without the pads. */
        if (what != NULL && strcmp(what, "DECK") == 0 && arg != NULL) {
            char *arg3 = strtok(NULL, " ");
            char *arg4 = strtok(NULL, " ");
            char *args[3] = {arg2, arg3, arg4};
            char state[256]; /* STATE outgrows a settings line */
            if (tiles_deck_mode_test(arg, args, state, sizeof(state))) {
                reply(state);
            } else {
                reply_err("usage-TEST-DECK-STEP-track-row-step|PLAY-track-row|REC-[track-row]|CLEAR-track-row|LEVEL-track-pct|HITS-n|NOTE-pitch-vel|STOP|METRONOME|TICKS|STATE");
            }
            return;
        }
        reply_err("usage-TEST-LEDS-n|MOTORS-n-[duty]|FEEL|MODE-name|DECK|OFF");
        return;
    }

    /* Saves any pending change now instead of waiting for the debounced,
     * pads-idle save. The write pauses the firmware for tens of ms. */
    /* FLASH CRC: the program read back uncached (diagnostics/chip.h). */
    if (strcmp(cmd, "FLASH") == 0) {
        char *what = strtok(NULL, " ");
        if (what == NULL || strcmp(what, "CRC") != 0) {
            reply_err("unknown-key");
            return;
        }
        uint32_t bytes;
        uint32_t crc = tiles_chip_image_crc(&bytes);
        snprintf(text, sizeof(text), "crc=%08lx bytes=%lu", (unsigned long)crc, (unsigned long)bytes);
        reply(text);
        return;
    }

    /* FAULT CLEAR: forgets the saved crash (INFO fault.saved). */
    if (strcmp(cmd, "FAULT") == 0) {
        char *what = strtok(NULL, " ");
        if (what == NULL || strcmp(what, "CLEAR") != 0) {
            reply_err("unknown-key");
        } else if (tiles_fault_clear()) {
            reply_ok();
        } else {
            reply_err("flash");
        }
        return;
    }

    if (strcmp(cmd, "SAVE") == 0) {
        tiles_kv_result_t r = tiles_settings_persist_save_now();
        if (r == TILES_KV_OK) {
            reply_ok();
        } else {
            snprintf(text, sizeof(text), "save-failed-%s", kv_result_name(r));
            reply_err(text);
        }
        return;
    }

    /* REBOOT BOOTSEL | APP: flush "OK" first. BOOTSEL enters the ROM
     * bootloader; APP warm-restarts as from power-on. Never return to the main
     * loop (it feeds the watchdog, which kept the reboot from firing). */
    if (strcmp(cmd, "REBOOT") == 0) {
        char *what = strtok(NULL, " ");
        bool bootsel = what != NULL && strcmp(what, "BOOTSEL") == 0;
        if (bootsel || (what != NULL && strcmp(what, "APP") == 0)) {
            reply_ok();
            uint32_t deadline_ms = to_ms_since_boot(get_absolute_time()) + 50u;
            while (to_ms_since_boot(get_absolute_time()) < deadline_ms) {
                tiles_usb_task();
                pump_out();
            }
            if (bootsel) {
                rom_reset_usb_boot_extra(-1, 0u, false); /* without its disk: usb_device.c */
            }
            watchdog_reboot(0, 0, 1u);
            while (true) {
                tight_loop_contents(); /* not fed: resets within 1 ms */
            }
        } else {
            reply_err(what == NULL ? "missing-key" : "unknown-key");
        }
        return;
    }

    char *key = strtok(NULL, " ");
    if (key == NULL) {
        reply_err("missing-key");
        return;
    }

    if (strcmp(cmd, "GET") == 0) {
        if (tiles_settings_get_text(key, text, sizeof(text))) {
            reply(text);
        } else {
            reply_err("unknown-key");
        }
        return;
    }

    if (strcmp(cmd, "SET") == 0) {
        char *value = strtok(NULL, " ");
        switch (tiles_settings_set_text(key, value)) {
        case TILES_SETTINGS_OK:
            reply_ok();
            break;
        case TILES_SETTINGS_UNKNOWN_KEY:
            reply_err("unknown-key");
            break;
        case TILES_SETTINGS_OUT_OF_RANGE:
            reply_err("out-of-range");
            break;
        case TILES_SETTINGS_BAD_VALUE:
        default:
            reply_err("bad-value");
            break;
        }
        return;
    }

    /* RESET <key> restores one default; RESET ALL restores all. Applied at
     * once and saved like SET. */
    if (strcmp(cmd, "RESET") == 0) {
        if (tiles_settings_reset(strcmp(key, "ALL") == 0 ? NULL : key)) {
            reply_ok();
        } else {
            reply_err("unknown-key");
        }
        return;
    }

    reply_err("unknown-command");
}

void tiles_usb_vendor_init(void) {
    paint_stack0();
    s_listing = LISTING_NONE;
    s_tag[0] = '\0';
    s_rx_len = 0u;
    s_out_len = 0u;
    s_out_sent = 0u;
}

void tiles_usb_vendor_scan(void) {
    if (!tud_vendor_mounted()) {
        s_out_len = 0u; /* host gone: drop the reply rather than hand it to the next host */
        s_out_sent = 0u;
        s_listing = LISTING_NONE;
        s_rx_len = 0u;
        if (s_raw_left > 0u) {
            if (s_raw_bank) {
                (void)tiles_fm_bank_finish();
            } else if (!s_raw_preset) {
                s_raw_wt ? tiles_wt_store_abort() : tiles_sample_store_abort();
            }
            s_raw_left = 0u;
            s_raw_bank = s_raw_preset = s_raw_wt = false; /* or the next upload would be taken for this one */
        }
        return;
    }
    pump_out();
    if (s_out_len == 0u && s_listing != LISTING_NONE) {
        fill_listing(); /* buffer drained: the listing's next rows */
        pump_out();
    }
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    if (s_out_len > 0u || s_listing != LISTING_NONE) {
        s_rx_idle_since_ms = now_ms; /* not reading: no partial-line timeout */
        if (s_raw_left > 0u) {
            s_raw_last_ms = now_ms;
        }
        return; /* still sending the previous reply: wait before the next command */
    }
    if (s_raw_left > 0u) {
        receive_raw(now_ms);
        return;
    }
    while (tud_vendor_available()) {
        uint8_t byte;
        if (tud_vendor_read(&byte, 1) == 0) {
            break;
        }
        s_rx_idle_since_ms = now_ms;
        if (byte == '\n' || byte == '\r') {
            if (s_rx_len > 0u) {
                s_rx_line[s_rx_len] = '\0';
                handle_line(s_rx_line);
                s_rx_len = 0u;
                pump_out();
                return; /* one command per scan; the rest waits in TinyUSB's FIFO */
            }
            continue;
        }
        if (s_rx_len < USB_VENDOR_LINE_MAX - 1u) {
            s_rx_line[s_rx_len++] = (char)byte;
        }
        /* Line longer than USB_VENDOR_LINE_MAX: drop bytes until the next
         * newline. No real command comes close, so it is malformed anyway. */
    }
    if (s_rx_len > 0u && now_ms - s_rx_idle_since_ms > USB_VENDOR_PARTIAL_LINE_MS) {
        s_rx_len = 0u;
    }
}
