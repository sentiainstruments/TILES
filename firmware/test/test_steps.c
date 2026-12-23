/* A tape's steps on the pads (services/deck.c): pressed, held and turned as
 * a player would, over the real tapes and note map; the hardware is faked. */

#include "board_layout.h"
#include "buttons.h"
#include "controls.h"
#include "deck.h"
#include "deck_core.h"
#include "drum_kit.h"
#include "drum_pattern.h"
#include "expression.h"
#include "flash_staging.h"
#include "hall.h"
#include "haptics.h"
#include "kv_store.h"
#include "lighting.h"
#include "midi_clock.h"
#include "midi_out.h"
#include "note_map.h"
#include "shift_light.h"
#include "sound_menu.h"
#include "storage_flash.h"
#include "touch.h"
#include "usb_audio.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

uint32_t g_now_ms = 1000u;

static bool s_touch[25];
static uint16_t s_depth[25];
static uint32_t s_ons, s_drum_hits;
static int s_sounding; /* notes on, not off yet */
static uint8_t s_last_note;

bool tiles_button_is_pressed(uint8_t id) { return (void)id, false; }
bool tiles_touch_is_touched(uint8_t pad) { return s_touch[pad]; }
uint16_t tiles_hall_get_depth(uint8_t pad) { return s_depth[pad]; }
bool tiles_controls_shift(void) { return false; }
void tiles_controls_shift_used(void) {}
bool tiles_controls_take_metronome(void) { return false; }
void tiles_buttons_set_standby_led(uint8_t id, float level) { (void)id, (void)level; }
void tiles_haptics_trigger_touch_pulse(uint8_t pad) { (void)pad; }
void tiles_lighting_set_standby_frame(const float rgb[][3], uint8_t n) { (void)rgb, (void)n; }
void tiles_lighting_set_standby_underglow_rgb(uint8_t i, float r, float g, float b) { (void)i, (void)r, (void)g, (void)b; }
void tiles_lighting_melodic_rest_rgb(uint8_t pad, float rgb[3]) { (void)pad, rgb[0] = rgb[1] = rgb[2] = 0.1f; }
uint32_t tiles_shift_light_rgb(void) { return 0u; }
float tiles_expression_apply_curve(uint8_t curve, float x) { return (void)curve, x; }
void tiles_drum_kit_select(uint8_t drum) { (void)drum; }
uint8_t tiles_drum_kit_selected(void) { return 0u; }
bool tiles_sound_menu_undo_set(uint32_t now) { return (void)now, false; }
void tiles_sound_menu_forget_set(void) {}

static uint8_t s_staging[4096];
uint8_t *tiles_flash_staging(void) { return s_staging; }
bool tiles_storage_deck_region_safe(void) { return false; }
const tiles_kv_ops_t *tiles_storage_deck_ops(uint8_t track) { return (void)track, NULL; }
void tiles_kv_init(tiles_kv_t *kv, const tiles_kv_ops_t *ops) { (void)kv, (void)ops; }
bool tiles_kv_read(tiles_kv_t *kv, uint8_t *out, uint16_t cap, uint16_t *len, uint16_t *version) {
    return (void)kv, (void)out, (void)cap, (void)len, (void)version, false;
}
tiles_kv_result_t tiles_kv_write(tiles_kv_t *kv, const uint8_t *p, uint16_t len, uint16_t version) {
    return (void)kv, (void)p, (void)len, (void)version, TILES_KV_OK;
}

float tiles_midi_clock_get_ms_per_beat(void) { return 500.0f; }
bool tiles_midi_clock_is_running(void) { return false; }
bool tiles_midi_clock_register_tap(uint32_t now) { return (void)now, false; }
bool tiles_midi_clock_restart(void) { return true; }
void tiles_midi_note_on(uint8_t ch, uint8_t note, uint8_t v) { (void)ch, (void)v, s_ons++, s_sounding++, s_last_note = note; }
void tiles_midi_note_off(uint8_t ch, uint8_t note, uint8_t v) { (void)ch, (void)note, (void)v, s_sounding--; }
void tiles_midi_out_drums_begin(void) {}
void tiles_midi_out_drums_end(void) {}
void tiles_midi_out_parts_begin(void) {}
void tiles_midi_out_parts_end(void) {}
void tiles_usb_audio_click(bool accent) { (void)accent; }
void tiles_usb_audio_drum_hit(uint8_t slot, uint8_t v) { (void)slot, (void)v, s_drum_hits++; }
uint8_t tiles_usb_audio_drum_instrument(void) { return 0u; }
bool tiles_usb_audio_is_quiet(void) { return true; }
bool tiles_usb_audio_set_level(uint8_t t, float level) { return (void)t, (void)level, true; }
void tiles_usb_audio_set_live_track(uint8_t t) { (void)t; }

/* ---- the player ---- */
static void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i += 2u, g_now_ms += 2u) {
        tiles_deck_mode_handle_input(g_now_ms);
        tiles_deck_mode_render(g_now_ms);
    }
}
static void down(uint8_t pad, uint16_t depth) { s_touch[pad] = true, run(20), s_depth[pad] = depth, run(30); }
static void up(uint8_t pad) { s_depth[pad] = 0u, run(10), s_touch[pad] = false, run(20); }
static void press(uint8_t pad) { down(pad, 700u), up(pad); }
static bool picking(void) { return tiles_deck_mode_step_held(); }
static uint8_t notes(uint8_t tape, uint8_t step, uint8_t out[4]) { return tiles_deck_step_notes(tape, step, out, 4u, NULL); }

int main(void) {
    tiles_note_map_init(false);
    tiles_deck_mode_init();
    uint8_t tape = tiles_deck_tape_of(1u, 0u), n[4];
    tiles_deck_mode_select_track(1u);
    tiles_deck_mode_show(TILES_DECK_SCREEN_STEPS);

    /* A touch does nothing; a press on an empty step opens the picker at once. */
    s_touch[1] = true, run(600);
    assert(!picking());
    s_touch[1] = false, run(20);
    down(1, 700u);
    assert(picking() && s_ons == 0u);
    up(1);
    assert(picking() && !tiles_deck_step_on(tape, 0u));

    /* There a touch or a light press picks nothing; one press does, heard, and goes back. */
    down(9, 300u), run(600), up(9);
    assert(picking() && s_ons == 0u);
    down(9, 700u);
    assert(s_ons == 1u && s_sounding == 1 && s_last_note == tiles_note_map_get_note(9));
    up(9);
    assert(!picking() && s_sounding == 0 && notes(tape, 0u, n) == 1u && n[0] == tiles_note_map_get_note(9));

    /* A finger wavering as it leaves presses nothing more. */
    press(2);
    down(3, 700u);
    s_depth[3] = 430u, run(10), s_depth[3] = 470u, run(10);
    assert(picking());
    up(3);
    assert(!picking() && notes(tape, 1u, n) == 1u && !tiles_deck_step_on(tape, 2u));

    /* Pressed together: a chord, once all are up. */
    press(3);
    down(9, 700u), down(11, 700u), up(9);
    assert(picking() && !tiles_deck_step_on(tape, 2u));
    up(11);
    assert(!picking() && notes(tape, 2u, n) == 2u && s_sounding == 0);

    /* A step with a note: held it opens (its note heard), turned it moves and sounds, its own pad goes back. */
    uint32_t before = s_ons;
    down(1, 700u);
    assert(!picking());
    run(400);
    assert(picking() && s_ons == before + 1u);
    up(1);
    tiles_deck_mode_turn_step(1);
    assert(notes(tape, 0u, n) == 1u && n[0] > tiles_note_map_get_note(9) && s_ons == before + 2u && s_last_note == n[0]);
    run(400);
    assert(s_sounding == 0 && picking());
    press(1);
    assert(!picking() && notes(tape, 0u, n) == 1u && n[0] > tiles_note_map_get_note(9));

    /* Tapped: off; and empty again, a press opens the picker. */
    press(1);
    assert(!picking() && !tiles_deck_step_on(tape, 0u));
    press(1);
    assert(picking());

    /* The setting off: picked just the same, in silence. */
    tiles_deck_mode_set_hear_pitch(false);
    before = s_ons;
    press(9);
    assert(!picking() && notes(tape, 0u, n) == 1u && s_ons == before);
    tiles_deck_mode_set_hear_pitch(true);

    /* The drums: the picker is their pads; anywhere else picks nothing. */
    tiles_deck_mode_select_track(TILES_DECK_DRUMS);
    uint8_t beat = tiles_deck_tape_of(TILES_DECK_DRUMS, 0u);
    press(1);
    press(2);
    assert(picking() && s_drum_hits == 0u);
    press(13);
    assert(!picking() && s_drum_hits == 1u && notes(beat, 0u, n) == 1u && n[0] == TILES_DRUM_FIRST_NOTE);
    printf("test_steps: ok\n");
    return 0;
}
