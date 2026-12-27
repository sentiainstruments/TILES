/* The Settings menu (services/expression_control.c) and undoing a set of
 * sounds (services/sound_menu.c), pressed and turned as a player would, over
 * the real note map and audio engine; the hardware is faked here. */

#include "audio_engine.h"
#include "board_layout.h"
#include "buttons.h"
#include "controls.h"
#include "deck.h"
#include "expression.h"
#include "expression_control.h"
#include "factory_slots.h"
#include "game_mode.h"
#include "hall.h"
#include "haptics.h"
#include "light_effects.h"
#include "lighting.h"
#include "menu_order.h"
#include "note_map.h"
#include "op_mode.h"
#include "sound_menu.h"
#include "standby.h"
#include "touch.h"
#include "usb_audio.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

uint32_t g_now_ms = 1000u;

/* ---- the unit ---- */
static bool s_key[7], s_touch[25];
static uint16_t s_depth[25];
static float s_frame[24][3], s_haptics, s_led_percent = 100.0f;
static bool s_standby_on, s_keys_standby_on, s_bend = true, s_mpe = true, s_other_menu;
static uint32_t s_clicks, s_bend_toggles;
static tiles_fx_t s_fx_now = TILES_FX_OFF;

bool tiles_button_is_pressed(uint8_t id) { return s_key[id]; }
bool tiles_touch_is_touched(uint8_t pad) { return s_touch[pad]; }
uint16_t tiles_hall_get_depth(uint8_t pad) { return s_depth[pad]; }
bool tiles_controls_shift(void) { return s_key[TILES_CIRCLE_BUTTON_ID]; }
void tiles_controls_shift_used(void) {}
void tiles_buttons_set_override_active(uint8_t id, bool on) { (void)id, (void)on; }
void tiles_buttons_set_override_led(uint8_t id, float level) { (void)id, (void)level; }
void tiles_buttons_set_standby_active(bool on) { s_keys_standby_on = on; }
void tiles_buttons_set_standby_led(uint8_t id, float level) { (void)id, (void)level; }
void tiles_haptics_set_intensity(float v) { s_haptics = v; }
void tiles_haptics_trigger_click(uint8_t pad, uint8_t v) { (void)pad, (void)v, s_clicks++; }
void tiles_haptics_trigger_touch_pulse(uint8_t pad) { (void)pad; }
void tiles_haptics_trigger_tick(uint8_t pad) { (void)pad; }
bool tiles_expression_is_mpe_enabled(void) { return s_mpe; }
void tiles_expression_set_mpe_enabled(bool on) { s_mpe = on; }
bool tiles_expression_is_pitch_bend_enabled(void) { return s_bend; }
void tiles_expression_toggle_pitch_bend(void) { s_bend = !s_bend, s_bend_toggles++; }
void tiles_expression_set_pitch_bend_sensitivity(float v) { (void)v; }
void tiles_expression_set_aftertouch_sensitivity(uint16_t v) { (void)v; }
bool tiles_game_mode_is_active(void) { return false; }
bool tiles_standby_is_active(void) { return false; }
bool tiles_standby_is_deep_sleep(void) { return false; }
bool tiles_op_mode_has_menu_open(void) { return s_other_menu || tiles_sound_menu_is_open(); }
bool tiles_op_mode_owns_pad_grid(void) { return tiles_op_mode_has_menu_open(); }
bool tiles_op_mode_handle_square_click(void) { return tiles_sound_menu_is_open(); }
void tiles_lighting_set_standby_active(bool on) { s_standby_on = on; }
void tiles_lighting_set_standby_frame(const float rgb[][3], uint8_t n) { (void)n, memcpy(s_frame, rgb, sizeof(s_frame)); }
void tiles_lighting_set_standby_underglow_rgb(uint8_t i, float r, float g, float b) { (void)i, (void)r, (void)g, (void)b; }
void tiles_lighting_melodic_rest_rgb(uint8_t pad, float rgb[3]) { (void)pad, rgb[0] = rgb[1] = rgb[2] = 0.1f; }
void tiles_lighting_set_look(tiles_look_param_t p, uint16_t v) { (void)p, s_led_percent = (float)v; }
uint16_t tiles_lighting_get_look(tiles_look_param_t p) { return (void)p, (uint16_t)s_led_percent; }
void tiles_fx_set(tiles_fx_t fx) { s_fx_now = fx; }
tiles_fx_t tiles_fx_get(void) { return s_fx_now; }
void tiles_fx_hit(uint8_t pad, uint8_t v, uint32_t now) { (void)pad, (void)v, (void)now; }
void tiles_fx_release(uint8_t pad, uint32_t now) { (void)pad, (void)now; }
void tiles_fx_step(uint32_t now) { (void)now; }
bool tiles_fx_pad_light(uint8_t pad, uint32_t now, float rgb[3]) { return (void)pad, (void)now, rgb[0] = rgb[1] = rgb[2] = 0.0f, false; }
bool tiles_fx_pressed_colour(uint8_t pad, float rgb[3]) { return (void)pad, (void)rgb, false; }

/* ---- the sound, switched at once ---- */
bool tiles_usb_audio_set_patch(uint8_t track, uint8_t slot, bool in_set) { return (void)in_set, tiles_audio_engine_set_patch(track, slot), true; }
bool tiles_usb_audio_set_fx(uint8_t track, uint8_t param, float v) { return tiles_audio_engine_set_fx(track, param, v), true; }
void tiles_usb_audio_midi(uint8_t a, uint8_t b, uint8_t c) { (void)a, (void)b, (void)c; }
static uint8_t s_drums;
static uint8_t s_mix[8], s_selected_drum;
void tiles_drum_kit_use(uint8_t i) { s_drums = i; }
void tiles_drum_kit_set_mix(uint8_t drum, uint8_t kit) { s_mix[drum] = kit; }
uint8_t tiles_drum_kit_mix(uint8_t drum) { return s_mix[drum]; }
void tiles_drum_kit_select(uint8_t drum) { s_selected_drum = drum; }
void tiles_deck_mode_selected_drum_rgb(float rgb[3]) { rgb[0] = rgb[1] = rgb[2] = 1.0f; }
uint8_t tiles_usb_audio_drum_instrument(void) { return s_drums; }
static uint8_t s_heard_drum = 0xFFu;
void tiles_usb_audio_drum_hit(uint8_t drum, uint8_t v) { (void)v, s_heard_drum = drum; }
void tiles_deck_mode_drums_rgb(uint8_t i, float rgb[3]) { (void)i, rgb[0] = rgb[1] = rgb[2] = 1.0f; }
void tiles_deck_mode_track_rgb(uint8_t t, float rgb[3]) { (void)t, rgb[0] = rgb[1] = rgb[2] = 1.0f; }
float tiles_deck_mode_song_key_led(bool plus) { return (void)plus, 0.0f; }
const uint8_t *tiles_menu_order_sounds(void) {
    static uint8_t order[TILES_PRESET_SLOTS];
    for (uint8_t i = 0; i < TILES_PRESET_SLOTS; i++) {
        order[i] = i;
    }
    return order;
}
uint8_t tiles_menu_order_sound_position(uint8_t slot) { return slot; }

/* ---- the player ---- */
static void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i += 2u, g_now_ms += 2u) {
        tiles_expression_control_scan();
        if (!tiles_expression_control_owns_pad_grid()) {
            tiles_sound_menu_scan(g_now_ms);
        }
    }
}
static void click(uint8_t key) {
    s_key[key] = true, run(60);
    s_key[key] = false, run(60);
}
static void press(uint8_t pad, uint16_t depth) {
    s_touch[pad] = true, run(20);
    s_depth[pad] = depth, run(60);
    s_depth[pad] = 0u, run(10);
    s_touch[pad] = false, run(20);
}
static void hold_square(void) {
    s_key[TILES_SQUARE_BUTTON_ID] = true, run(500);
    s_key[TILES_SQUARE_BUTTON_ID] = false, run(20);
}
static bool open(void) { return tiles_expression_control_owns_pad_grid(); }
static bool lit(uint8_t pad) { return s_frame[pad - 1u][0] + s_frame[pad - 1u][1] + s_frame[pad - 1u][2] > 0.0f; }

static void test_settings(void) {
    tiles_note_map_set_layout_enabled(true);
    tiles_expression_control_init();
    click(TILES_SQUARE_BUTTON_ID);
    assert(s_bend_toggles == 1u && !open());
    hold_square();
    assert(open() && s_standby_on && s_keys_standby_on && s_bend_toggles == 1u); /* its own release closes nothing */

    /* Feel: a touch does nothing, a press picks and the menu stays. */
    press(6, 100u);
    assert(fabsf(s_haptics - 0.72f) < 0.01f && s_clicks == 0u);
    press(6, 600u);
    assert(s_haptics == 1.0f && s_clicks == 1u && open());
    press(1, 600u);
    assert(s_haptics == 0.0f);
    /* The LED row shows its new level for a moment, then the menu in full. */
    press(21, 600u);
    assert(s_led_percent == 16.0f && tiles_expression_control_shows_led_level());
    run(1200);
    assert(!tiles_expression_control_shows_led_level());

    /* "+": Scale, Notes, Light, and round; the number on the top row. */
    s_key[TILES_PLUS_BUTTON_ID] = true, run(20);
    assert(tiles_expression_control_shows_scale() && lit(1) && lit(2) && !lit(3));
    s_key[TILES_PLUS_BUTTON_ID] = false, run(600);
    press(3, 600u);
    assert(tiles_note_map_get_scale() == tiles_note_map_scale_for_grid_slot(3) && open());

    click(TILES_PLUS_BUTTON_ID), run(600);
    assert(lit(7) && !lit(8)); /* seven note layouts */
    s_touch[4] = true, run(500);
    assert(tiles_note_map_get_layout() == TILES_LAYOUT_ROWS); /* a resting finger only shows it */
    s_touch[4] = false, run(20);
    press(9, 600u);
    assert(tiles_note_map_get_layout() == TILES_LAYOUT_ROWS); /* an empty pad */
    press(4, 600u);
    assert((int)tiles_note_map_get_layout() == 3 && open());

    click(TILES_PLUS_BUTTON_ID), run(600);
    s_touch[5] = true, run(500);
    assert((int)s_fx_now == 4); /* tried on */
    s_touch[5] = false, run(20);
    assert(s_fx_now == TILES_FX_OFF);
    s_touch[5] = true, run(500);
    s_depth[5] = 600u, run(20);
    s_touch[5] = false, s_depth[5] = 0u, run(20);
    assert((int)s_fx_now == 4 && open()); /* pressed: kept */
    /* A page turned with a finger resting undoes what it tried. */
    s_touch[8] = true, run(500);
    assert((int)s_fx_now == 7);
    click(TILES_PLUS_BUTTON_ID);
    s_touch[8] = false, run(20);
    assert((int)s_fx_now == 4 && !tiles_expression_control_shows_scale());

    /* Square closes; triangle too, and op_mode still sees its release as the
     * menu's. */
    click(TILES_SQUARE_BUTTON_ID);
    assert(!open() && !s_standby_on && !s_keys_standby_on && s_bend_toggles == 1u);
    hold_square();
    s_key[TILES_TRIANGLE_BUTTON_ID] = true, run(60);
    assert(open());
    s_key[TILES_TRIANGLE_BUTTON_ID] = false;
    tiles_expression_control_scan();
    assert(open());
    tiles_expression_control_scan();
    assert(!open());

    /* Shift + triangle inside: to the scales, then out. */
    hold_square();
    for (int i = 0; i < 2; i++) {
        s_key[TILES_CIRCLE_BUTTON_ID] = true, run(20);
        click(TILES_TRIANGLE_BUTTON_ID);
        s_key[TILES_CIRCLE_BUTTON_ID] = false, run(20);
        assert(i == 0 ? tiles_expression_control_shows_scale() : !open());
    }
    tiles_expression_control_open_scale();
    run(20);
    assert(tiles_expression_control_shows_scale());
    click(TILES_SQUARE_BUTTON_ID);
    assert(!open());

    /* Shift + square 2 s: MPE, in or out of the menu, which stays as it was. */
    for (int i = 0; i < 2; i++) {
        s_key[TILES_CIRCLE_BUTTON_ID] = s_key[TILES_SQUARE_BUTTON_ID] = true, run(2100);
        s_key[TILES_SQUARE_BUTTON_ID] = false, run(20);
        s_key[TILES_CIRCLE_BUTTON_ID] = false, run(20);
        assert(s_mpe == (i == 1) && open() == (i == 1));
        if (i == 0) {
            hold_square();
        }
    }
    click(TILES_SQUARE_BUTTON_ID);
    /* Square with "+" is nothing special; another menu keeps square. */
    float before = s_haptics;
    s_key[TILES_SQUARE_BUTTON_ID] = true, run(20);
    click(TILES_PLUS_BUTTON_ID);
    s_key[TILES_SQUARE_BUTTON_ID] = false, run(20);
    assert(s_haptics == before && !open());
    s_other_menu = true;
    hold_square();
    assert(!open());
    s_other_menu = false;
    /* Over the sounds: opens, and the sounds come back. */
    tiles_sound_menu_open(false, 0u);
    hold_square();
    assert(open());
    click(TILES_SQUARE_BUTTON_ID);
    assert(!open() && s_standby_on && tiles_sound_menu_is_open());
    tiles_sound_menu_close();
    printf("  settings: four pages, a press picks and stays, previews, every way in and out\n");
}

static void pick_set(uint8_t column) {
    s_key[TILES_CIRCLE_BUTTON_ID] = true;
    press(column, 600u);
    s_key[TILES_CIRCLE_BUTTON_ID] = false, run(1000);
}
static bool plays(const uint8_t slot[4]) {
    bool all = true;
    for (uint8_t t = 0; t < 4u; t++) {
        all = all && tiles_audio_engine_patch(t) == slot[t];
    }
    return all;
}

static void test_undo_set(void) {
    tiles_audio_engine_init(12u, 307u, NULL);
    const uint8_t own[4] = {slot_of("acid"), slot_of("glass"), slot_of("cello"), slot_of("fog")};
    for (uint8_t t = 0; t < 4u; t++) {
        tiles_audio_engine_set_patch(t, own[t]);
    }
    tiles_audio_engine_set_fx(2u, TILES_FX_TRACK_DELAY, 0.77f); /* changed by hand */
    assert(!tiles_sound_menu_undo_set(g_now_ms));
    tiles_sound_menu_open(false, 0u);
    run(20);
    pick_set(1u);
    assert(plays(g_factory_sets[0]));
    pick_set(3u); /* another, straight after */
    assert(plays(g_factory_sets[2]) && fabsf(tiles_audio_engine_fx(2u, TILES_FX_TRACK_DELAY) - 0.77f) > 0.01f);
    assert(tiles_sound_menu_undo_set(g_now_ms));
    run(1000);
    assert(plays(own) && fabsf(tiles_audio_engine_fx(2u, TILES_FX_TRACK_DELAY) - 0.77f) < 0.01f);
    assert(!tiles_sound_menu_undo_set(g_now_ms));
    /* A sound picked by hand after the set stays. */
    pick_set(1u);
    press(9, 600u);
    run(1000);
    uint8_t mine = tiles_audio_engine_patch(0u);
    assert(mine != g_factory_sets[0][0] && tiles_sound_menu_undo_set(g_now_ms));
    run(1000);
    assert(tiles_audio_engine_patch(0u) == mine && tiles_audio_engine_patch(3u) == own[3]);
    /* Something newer to undo: the set is kept. */
    pick_set(1u);
    tiles_sound_menu_forget_set();
    assert(!tiles_sound_menu_undo_set(g_now_ms));
    tiles_sound_menu_close();
    printf("  a set undone: the sounds before it with their effects, but not one picked since\n");
}

/* The effects: a column each; off is exactly off; the drums have all but the pump. */
static void test_effects(void) {
    tiles_audio_engine_init(12u, 307u, NULL);
    const uint8_t DRUMS = TILES_AUDIO_TRACK_DRUMS;
    for (uint8_t p = 0; p < TILES_FX_TRACK_PARAMS; p++) {
        assert(tiles_audio_engine_fx(DRUMS, p) == 0.0f);
    }
    for (uint8_t track = 0; track <= DRUMS; track += DRUMS) {
        tiles_sound_menu_open(true, track);
        run(20);
        float pump = tiles_audio_engine_fx(track, TILES_FX_TRACK_PUMP);
        press(board_pad_for_row_col(1u, 1u), 700u); /* reverb up */
        press(board_pad_for_row_col(1u, 5u), 700u); /* crush up, then its off pad, let go of from deep */
        assert(tiles_audio_engine_fx(track, TILES_FX_TRACK_REVERB) > 0.9f);
        assert(tiles_audio_engine_fx(track, TILES_FX_TRACK_CRUSH) > 0.9f);
        uint8_t off = board_pad_for_row_col(4u, 5u);
        press(off, 1500u);
        run(20);
        assert(tiles_audio_engine_fx(track, TILES_FX_TRACK_CRUSH) == 0.0f);
        press(board_pad_for_row_col(1u, 6u), 700u);
        assert((tiles_audio_engine_fx(track, TILES_FX_TRACK_PUMP) != pump) == (track != DRUMS));
        run(20);
        const float *dark = s_frame[board_pad_for_row_col(4u, 6u) - 1u], *lit = s_frame[board_pad_for_row_col(1u, 1u) - 1u];
        assert(lit[2] > 0.5f && (dark[0] + dark[2] > 0.0f) == (track != DRUMS));
        tiles_sound_menu_close();
    }
    printf("  effects: off is off; the drums have their own, all but the pump\n");
}

static float sum(uint8_t pad) { return s_frame[pad - 1u][0] + s_frame[pad - 1u][1] + s_frame[pad - 1u][2]; }

/* A drum's own effects: the kit's, dim, until a press sets one; the same press gives it back. */
static void test_drum_effects(void) {
    tiles_audio_engine_init(12u, 307u, NULL);
    const uint8_t DRUMS = TILES_AUDIO_TRACK_DRUMS;
    uint8_t under = board_pad_for_row_col(2u, 1u), full = board_pad_for_row_col(1u, 1u), third = board_pad_for_row_col(3u, 1u),
            off = board_pad_for_row_col(4u, 1u);
    tiles_audio_engine_set_fx(DRUMS, TILES_FX_TRACK_REVERB, 1.0f);
    s_touch[under] = true, s_depth[under] = 800u; /* still on the drum that opens it */
    tiles_sound_menu_open(true, DRUMS);
    tiles_sound_menu_set_drum(1u);
    run(60);
    s_touch[under] = false, s_depth[under] = 0u, run(20);
    assert(tiles_audio_engine_drum_fx(1u, 0u) == TILES_DRUM_FX_KIT);
    float dim = sum(full);
    press(third, 460u);
    uint8_t a = tiles_audio_engine_drum_fx(1u, 0u);
    assert(a > 60u && a < 75u && sum(full) == 0.0f && sum(third) > 2.0f * dim);
    assert(tiles_audio_engine_drum_fx(0u, 0u) == TILES_DRUM_FX_KIT && tiles_audio_engine_fx(DRUMS, TILES_FX_TRACK_REVERB) == 1.0f);
    press(third, 460u); /* again: the kit's */
    assert(tiles_audio_engine_drum_fx(1u, 0u) == TILES_DRUM_FX_KIT && sum(full) == dim);
    press(off, 900u); /* an off of its own, deep or not */
    assert(tiles_audio_engine_drum_fx(1u, 0u) == 1u && sum(full) == 0.0f && sum(off) > 1.0f);
    press(off, 600u);
    assert(tiles_audio_engine_drum_fx(1u, 0u) == TILES_DRUM_FX_KIT);
    press(full, 900u), press(board_pad_for_row_col(1u, 4u), 900u), press(board_pad_for_row_col(1u, 6u), 900u);
    assert(tiles_audio_engine_drum_fx(1u, 0u) == TILES_DRUM_FX_FULL && tiles_audio_engine_drum_fx(1u, 3u) == TILES_DRUM_FX_FULL);
    press(full, 900u);
    assert(tiles_audio_engine_drum_fx(1u, 0u) == TILES_DRUM_FX_KIT && tiles_audio_engine_drum_fx(1u, 3u) == TILES_DRUM_FX_FULL);
    /* Another track ends it; the whole kit's menu leaves its own be. */
    tiles_sound_menu_set_track(0u);
    tiles_sound_menu_set_track(DRUMS);
    press(off, 900u);
    assert(tiles_audio_engine_fx(DRUMS, TILES_FX_TRACK_REVERB) == 0.0f && tiles_audio_engine_drum_fx(1u, 3u) == TILES_DRUM_FX_FULL);
    tiles_sound_menu_close();
    printf("  a drum's own effects: set by a press, given back by the same press\n");
}

/* The mix: its drums light below the kits; one held and a kit pressed is where it comes from. */
static void test_mix(void) {
    uint8_t mix = TILES_DRUMS_MIX + 1u, third = board_pad_for_row_col(3u, 3u), last = board_pad_for_row_col(4u, 4u);
    s_drums = TILES_DRUMS_SAMPLER;
    tiles_sound_menu_open(false, TILES_AUDIO_TRACK_DRUMS);
    run(20);
    assert(!lit(third) && !lit(last) && lit(mix));
    press(mix, 600u);
    assert(s_drums == TILES_DRUMS_MIX && lit(third) && lit(last) && !lit(board_pad_for_row_col(3u, 5u)));
    s_touch[third] = true, s_depth[third] = 600u, run(40);
    assert(s_heard_drum == 2u && s_selected_drum == 2u && tiles_sound_menu_held_drum() == 2u);
    press(6u, 600u);
    assert(s_mix[2] == 5u && s_drums == TILES_DRUMS_MIX && s_heard_drum == 2u);
    press(mix, 600u); /* the mix isn't a kit to take from */
    assert(s_mix[2] == 5u);
    s_touch[third] = false, s_depth[third] = 0u, run(40);
    assert(tiles_sound_menu_held_drum() == TILES_SOUND_MENU_NO_DRUM && !tiles_sound_menu_take_confirm());
    press(last, 600u);
    assert(s_heard_drum == 7u && s_mix[7] == 0u);
    press(6u, 600u); /* a kit alone: all of it */
    assert(s_drums == 5u && s_mix[7] == 0u && !lit(third));
    tiles_sound_menu_close();
    printf("  the mix: a drum held and a kit pressed\n");
}

/* The encoder: the highlight moves with it, the sound follows once it rests. */
static void test_turn(void) {
    tiles_audio_engine_init(12u, 307u, NULL);
    tiles_audio_engine_set_patch(0u, 22u);
    tiles_sound_menu_open(false, 0u);
    run(20);
    tiles_sound_menu_turn(1, g_now_ms);
    assert(tiles_audio_engine_patch(0u) == 22u);
    tiles_sound_menu_turn(1, g_now_ms); /* onto the second page */
    run(200);
    assert(tiles_audio_engine_patch(0u) == 24u && s_frame[0][0] + s_frame[0][1] + s_frame[0][2] > 0.9f);
    tiles_sound_menu_turn(-3, g_now_ms);
    tiles_sound_menu_close(); /* left before it rested: the sound that showed */
    assert(tiles_audio_engine_patch(0u) == 21u);
    tiles_audio_engine_set_patch(0u, 0u);
    tiles_sound_menu_open(false, 0u);
    tiles_sound_menu_turn(-1, g_now_ms); /* round to the last */
    run(200);
    assert(tiles_audio_engine_patch(0u) == TILES_PRESET_FACTORY_SLOTS - 1u);
    tiles_sound_menu_open(true, 0u);
    tiles_sound_menu_turn(1, g_now_ms); /* the effects: op_mode.c's track */
    run(200);
    assert(tiles_audio_engine_patch(0u) == TILES_PRESET_FACTORY_SLOTS - 1u);
    tiles_sound_menu_close();
    printf("  the encoder scrolls the sounds, page after page\n");
}

/* A pad picks and plays, the menu open; pressed again, let go, it confirms. */
static void test_confirm(void) {
    tiles_audio_engine_init(12u, 307u, NULL);
    tiles_audio_engine_set_patch(0u, 3u);
    tiles_sound_menu_open(false, 0u);
    run(20);
    press(9, 600u);
    assert(tiles_audio_engine_patch(0u) == 8u && !tiles_sound_menu_take_confirm());
    s_touch[9] = true, run(500);
    assert(!tiles_sound_menu_take_confirm()); /* a touch is no press */
    s_depth[9] = 600u, run(500);
    assert(!tiles_sound_menu_take_confirm()); /* not while the finger is on it */
    s_depth[9] = 0u, s_touch[9] = false, run(20);
    assert(tiles_sound_menu_take_confirm() && !tiles_sound_menu_take_confirm());
    assert(tiles_audio_engine_patch(0u) == 8u);
    /* Turned to, then pressed: that one, though the turn hadn't settled. */
    tiles_sound_menu_turn(1, g_now_ms);
    s_touch[10] = true, s_depth[10] = 600u, run(10);
    s_touch[10] = false, s_depth[10] = 0u, run(10);
    assert(tiles_sound_menu_take_confirm());
    tiles_sound_menu_close();
    assert(tiles_audio_engine_patch(0u) == 9u);
    /* Another pressed before letting go: that's a pick. */
    tiles_sound_menu_open(false, 0u);
    run(20);
    s_touch[10] = true, s_depth[10] = 600u, run(40);
    press(1, 600u);
    s_touch[10] = false, s_depth[10] = 0u, run(40);
    assert(!tiles_sound_menu_take_confirm() && tiles_audio_engine_patch(0u) == 0u);
    tiles_sound_menu_close();
    /* The effects have nothing to confirm; the drums have their kits. */
    tiles_sound_menu_open(true, 0u);
    run(20);
    press(1, 600u), press(1, 600u);
    assert(!tiles_sound_menu_take_confirm());
    tiles_sound_menu_open(false, TILES_AUDIO_TRACK_DRUMS);
    run(20);
    press(2, 600u);
    assert(s_drums == TILES_DRUMS_MACHINE && !tiles_sound_menu_take_confirm());
    press(2, 600u);
    assert(tiles_sound_menu_take_confirm());
    /* A pad a kit, none past the last; the encoder goes round them. */
    press(TILES_DRUMS_COUNT, 600u);
    assert(s_drums == TILES_DRUMS_COUNT - 1u && !tiles_sound_menu_take_confirm());
    press(TILES_DRUMS_COUNT + 1u, 600u);
    assert(s_drums == TILES_DRUMS_COUNT - 1u && !tiles_sound_menu_take_confirm());
    tiles_sound_menu_turn(1, g_now_ms);
    assert(s_drums == TILES_DRUMS_SAMPLER);
    tiles_sound_menu_turn(-1, g_now_ms);
    assert(s_drums == TILES_DRUMS_COUNT - 1u);
    tiles_sound_menu_turn(-2, g_now_ms);
    assert(s_drums == TILES_DRUMS_COUNT - 3u);
    tiles_sound_menu_close();
    printf("  a sound pressed twice is the pick; every drum kit has its pad\n");
}

int main(void) {
    test_settings();
    test_undo_set();
    test_effects();
    test_drum_effects();
    test_mix();
    test_turn();
    test_confirm();
    printf("test_menus: ok\n");
    return 0;
}
