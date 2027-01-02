/* Prism from the sensors to its notes (touch.c, hall.c, harmony.c), with
 * fingers the electrodes sense, miss or lose for a moment. The two sensor
 * chips and MIDI out are played here. See test/README.md. */
#include "buttons.h"
#include "expression.h"
#include "hall.h"
#include "haptics.h"
#include "harmony.h"
#include "harmony_core.h"
#include "lighting.h"
#include "midi_channels.h"
#include "midi_out.h"
#include "mpr121.h"
#include "note_map.h"
#include "pad_config.h"
#include "pedal.h"
#include "tca9548a.h"
#include "tmag5273.h"
#include "touch.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t g_now_ms = 1000u;

/* ---- The fingers and the chips ---- */
#define REST_Z 650
static int s_push[25];                      /* how far down each key is */
static bool s_on[25];                       /* a finger is on it */
static enum { WET, DRY, FLICKER } s_skin;   /* sensed; never; lost half the time */
static uint8_t s_mux, s_channel;
static int s_glitch_pad;                    /* one bad read of this pad */
static uint8_t s_charges;
static bool s_too_high;

static bool sensed(uint8_t pad) {
    return s_on[pad] && (s_skin == WET || (s_skin == FLICKER && rand() % 2));
}
bool tiles_mpr121_init(tiles_mpr121_t *d, i2c_inst_t *b, uint8_t a, uint8_t touch, uint8_t release) {
    assert(touch == 0u || release < touch);
    d->bus = b, d->addr = a, s_charges++;
    return true;
}
bool tiles_mpr121_charge_ok(tiles_mpr121_t *d, bool *failed) { (void)d, *failed = false; return !s_too_high; }
bool tiles_mpr121_running(tiles_mpr121_t *d) { (void)d; return true; }
bool tiles_mpr121_read_electrodes(tiles_mpr121_t *d, uint16_t f[12], uint16_t b[12]) { (void)d, (void)f, (void)b; return true; }
void tiles_mpr121_touched_start(tiles_mpr121_t *d) { (void)d; }
uint16_t tiles_mpr121_touched_finish(tiles_mpr121_t *d, bool *ok) {
    uint16_t mask = 0u;
    for (uint8_t pad = 1u; pad <= 24u; pad++) {
        const tiles_pad_config_t *c = board_pad_config(pad);
        mask |= c->touch.mpr121_i2c_addr == d->addr && sensed(pad) ? (uint16_t)(1u << c->touch.electrode) : 0u;
    }
    *ok = true;
    return mask;
}
void tiles_tca9548a_init(tiles_tca9548a_t *d, i2c_inst_t *b, uint8_t a) { d->bus = b, d->addr = a; }
bool tiles_tca9548a_disable_all(tiles_tca9548a_t *d) { (void)d; return true; }
bool tiles_tca9548a_select_channel(tiles_tca9548a_t *d, uint8_t channel) { s_mux = d->addr, s_channel = channel; return true; }
static int16_t open_z(void) {
    for (uint8_t pad = 1u; pad <= 24u; pad++) {
        const tiles_pad_config_t *c = board_pad_config(pad);
        if (c->hall.mux_i2c_addr == s_mux && c->hall.mux_channel == s_channel) {
            if (pad == s_glitch_pad) {
                s_glitch_pad = 0;
                return 2000;
            }
            return (int16_t)(REST_Z + s_push[pad] + rand() % 5 - 2);
        }
    }
    assert(!"no pad on that channel");
    return 0;
}
bool tiles_tmag5273_identify(i2c_inst_t *b, uint8_t a) { (void)b, (void)a; return true; }
bool tiles_tmag5273_init(tiles_tmag5273_t *d, i2c_inst_t *b, uint8_t a, uint8_t n) { d->bus = b, d->addr = a, (void)n; return true; }
bool tiles_tmag5273_set_averaging(const tiles_tmag5273_t *d, uint8_t n) { (void)d, (void)n; return true; }
bool tiles_tmag5273_config_ok(const tiles_tmag5273_t *d) { (void)d; return true; }
bool tiles_tmag5273_read_xyz(const tiles_tmag5273_t *d, tiles_tmag5273_sample_t *o) { (void)d, o->x = o->y = 0, o->z = open_z(); return true; }
bool tiles_tmag5273_read_z(const tiles_tmag5273_t *d, int16_t *z) { (void)d, *z = open_z(); return true; }
void tiles_tmag5273_read_z_start(const tiles_tmag5273_t *d) { (void)d; }
bool tiles_tmag5273_read_z_finish(const tiles_tmag5273_t *d, int16_t *z) { return tiles_tmag5273_read_z(d, z); }

/* ---- Notes out, and the rest of the instrument ---- */
static int s_sounding[128], s_events;
static void event(uint8_t channel, uint8_t note, int by) {
    assert(channel == TILES_MIDI_CH_CHORD);
    s_sounding[note] += by, s_events++;
    assert(s_sounding[note] == 0 || s_sounding[note] == 1);
}
void tiles_midi_note_on(uint8_t c, uint8_t n, uint8_t v) { assert(v > 0u), event(c, n, 1); }
void tiles_midi_note_off(uint8_t c, uint8_t n, uint8_t v) { (void)v, event(c, n, -1); }
void tiles_midi_send_channel_pressure(uint8_t c, uint8_t p) { (void)c, (void)p; }
void tiles_midi_send_pressure(uint8_t c, uint8_t p, uint8_t o) { (void)c, (void)p, (void)o; }
void tiles_midi_out_batch_begin(void) {}
void tiles_midi_out_batch_end(void) {}
void tiles_haptics_trigger_touch_pulse(uint8_t p) { (void)p; }
void tiles_haptics_trigger_kick(uint8_t p, uint8_t v) { (void)p, (void)v; }
void tiles_haptics_trigger_note(uint8_t pad, uint8_t v, uint8_t ch, uint8_t note) { (void)pad, (void)v, (void)ch, (void)note; }
void tiles_haptics_set_sustain_level(uint8_t p, uint8_t a) { (void)p, (void)a; }
void tiles_haptics_stop(uint8_t p) { (void)p; }
void tiles_lighting_set_pad_press(uint8_t p, float v) { (void)p, (void)v; }
uint32_t tiles_lighting_get_scheme_color(tiles_scheme_role_t r) { (void)r; return 0u; }
void tiles_lighting_set_standby_pad_rgb(uint8_t p, float r, float g, float b) { (void)p, (void)r, (void)g, (void)b; }
void tiles_lighting_set_standby_underglow_rgb(uint8_t i, float r, float g, float b) { (void)i, (void)r, (void)g, (void)b; }
void tiles_buttons_set_standby_led(uint8_t b, float v) { (void)b, (void)v; }
bool tiles_button_is_pressed(uint8_t b) { (void)b; return false; }
bool tiles_pedal_is_sustained(void) { return false; }
bool tiles_pedal_is_holding_notes(void) { return false; }
uint16_t tiles_expression_get_aftertouch_sensitivity(void) { return 1350u; }
void tiles_expression_pressure_start(uint8_t p, uint32_t t) { (void)p, (void)t; }
float tiles_expression_pressure_depth(uint8_t p, float d, uint32_t t) { (void)p, (void)t; return d; }
uint8_t tiles_expression_velocity_from_strike(uint32_t t, float d) { (void)t, (void)d; return 100u; }

/* ---- Playing ---- */
static void run(uint32_t ms) {
    while (ms-- > 0u) {
        g_now_ms++;
        tiles_touch_scan();
        tiles_hall_read_ahead();
        tiles_hall_scan();
        tiles_harmony_handle_input(g_now_ms);
    }
}
static void press(uint8_t pad) {
    s_on[pad] = true;
    for (int d = 0; d <= 700; d += 50) {
        s_push[pad] = d;
        run(1u);
    }
    run(45u); /* a dry key is found by the round-robin, one pad a pass */
}
static void lift(uint8_t pad) {
    for (int d = 700; d >= 0; d -= 100) {
        s_push[pad] = d;
        s_on[pad] = d > 0;
        run(1u);
    }
    run(40u);
}
static int sounding(void) {
    int n = 0;
    for (int i = 0; i < 128; i++) {
        n += s_sounding[i];
    }
    return n;
}
static uint8_t pad_at(uint8_t row_from_bottom, uint8_t col) { return (uint8_t)((3u - row_from_bottom) * 6u + col); }

/* What must sound: the bass, and every tone the chord asks for, or, past six
 * notes, every one but the root the bass has and then the fifth. */
static void check_chord(uint8_t root, uint8_t quality, uint8_t ext) {
    static const uint8_t THIRD[4] = {4u, 3u, 5u, 3u}, FIFTH[4] = {7u, 7u, 7u, 6u}, EXT[4] = {9u, 10u, 11u, 2u};
    int n = sounding(), want = 4;
    uint32_t pcs = 0u;
    for (int i = 0; i < 128; i++) {
        pcs |= s_sounding[i] ? 1u << (((unsigned)i + 12u - root) % 12u) : 0u;
    }
    assert(s_sounding[36u + root]);
    assert((pcs >> THIRD[quality]) & 1u);
    for (uint8_t e = 0; e < 4u; e++) {
        assert((((pcs >> EXT[e]) & 1u) != 0u) == (((ext >> e) & 1u) != 0u));
        want += (ext >> e) & 1u;
    }
    assert(want == 8 || ((pcs >> FIFTH[quality]) & 1u));
    assert(n == (want > 6 ? 6 : want));
}

static void every_chord(void) {
    for (uint8_t v = 0; v < 4u; v++) {
        press(pad_at(v, 4u)), lift(pad_at(v, 4u));
        for (uint8_t q = 0; q < 4u; q++) {
            for (uint8_t ext = 0; ext < 16u; ext++) {
                uint8_t root = (uint8_t)(rand() % 12), root_pad = pad_at(root / 3u, (uint8_t)(root % 3u + 1u));
                bool first = rand() % 2; /* the right hand before the root, or on the sounding chord */
                if (!first) {
                    press(root_pad);
                    check_chord(root, 0u, 0u);
                }
                press(pad_at(q, 5u));
                for (uint8_t e = 0; e < 4u; e++) {
                    if ((ext >> e) & 1u) {
                        press(pad_at(e, 6u));
                    }
                }
                if (first) {
                    press(root_pad);
                }
                check_chord(root, q, ext);
                /* Held still, nothing changes; the right hand lifting changes nothing. */
                int events = s_events;
                run(200u);
                lift(pad_at(q, 5u));
                for (uint8_t e = 0; e < 4u; e++) {
                    if ((ext >> e) & 1u) {
                        lift(pad_at(e, 6u));
                    }
                }
                assert(s_events == events);
                lift(root_pad);
                assert(sounding() == 0);
            }
        }
    }
}

static void test_dry_keys(void) {
    s_skin = DRY;
    uint32_t by_key = tiles_touch_get_info().by_key;
    s_glitch_pad = 8; /* one bad read is no press */
    run(200u);
    s_push[9] = 95; /* nor is a finger's weight, or a rest that moved the other way */
    s_push[10] = -400;
    run(2000u);
    assert(!tiles_touch_is_touched(8u) && !tiles_touch_is_touched(9u) && !tiles_touch_is_touched(10u));
    assert(tiles_touch_get_info().by_key == by_key && tiles_hall_get_depth(10u) < 20u);
    s_push[9] = s_push[10] = 0;
    run(2000u);
    /* A held key lasts; one no finger is ever sensed on is let go in the end. */
    s_push[8] = 800;
    run(60u);
    assert(tiles_touch_is_touched(8u) && !tiles_touch_is_sensed(8u));
    run(10000u);
    assert(tiles_touch_is_touched(8u) && tiles_hall_get_depth(8u) > 700u);
    run(6000u);
    assert(!tiles_touch_is_touched(8u) && tiles_hall_get_depth(8u) < 20u);
    s_push[8] = 0;
    run(2000u);
    s_push[8] = 800;
    run(60u);
    assert(tiles_touch_is_touched(8u)); /* and plays again */
    s_push[8] = 0;
    run(60u);
    assert(!tiles_touch_is_touched(8u) && !tiles_touch_is_held(8u));
}

/* The charge is found again when it no longer fits, never under a finger. */
static void test_charge(void) {
    s_skin = WET;
    s_charges = 0u;
    run(3000u);
    assert(s_charges == 0u);
    s_too_high = true;
    s_on[3] = true;
    run(3000u);
    assert(s_charges == 0u);
    s_on[3] = false;
    run(1100u);
    assert(s_charges == 2u && tiles_touch_get_info().recharges == 2u); /* one each */
    s_too_high = false;
    run(1100u);
    assert(tiles_tune_set("touch.threshold", "40") == TILES_TUNE_OK);
    run(1100u);
    assert(s_charges == 4u && tiles_touch_get_info().fixed == 0u);
}

int main(void) {
    srand(3);
    assert(tiles_touch_init() && tiles_hall_init());
    tiles_note_map_set_scale(TILES_SCALE_CHROMATIC);
    tiles_harmony_init();
    run(1000u);
    for (s_skin = WET; s_skin <= FLICKER; s_skin++) {
        every_chord();
    }
    test_dry_keys();
    test_charge();
    printf("test_prism: all checks passed\n");
    return 0;
}
