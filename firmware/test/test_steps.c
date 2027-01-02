/* A tape's steps, the drum sequencer and a take (services/deck.c):
 * pressed, held and turned as a player would, over the real tapes and note
 * map; the hardware is faked. */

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
#include "pixel_font.h"
#include "shift_light.h"
#include "sound_menu.h"
#include "storage_flash.h"
#include "touch.h"
#include "usb_audio.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t g_now_ms = 1000u;

static bool s_touch[25];
static uint16_t s_depth[25];
static uint32_t s_ons, s_drum_hits;
static int s_sounding; /* notes on, not off yet */
static uint8_t s_last_note, s_drum, s_last_drum, s_last_velocity;
static bool s_shift, s_plus, s_diamond, s_square;
static bool s_clock_on;
static uint32_t s_clicks, s_accents, s_kind[TILES_CLICK_COUNT];
static float s_frame[24][3];

bool tiles_button_is_pressed(uint8_t id) {
    return (s_plus && id == TILES_PLUS_BUTTON_ID) || (s_diamond && id == TILES_DIAMOND_BUTTON_ID) ||
           (s_square && id == TILES_SQUARE_BUTTON_ID);
}
bool tiles_touch_is_touched(uint8_t pad) { return s_touch[pad]; }
uint16_t tiles_hall_get_depth(uint8_t pad) { return s_depth[pad]; }
tiles_hall_sample_t tiles_hall_get_sample(uint8_t pad) { return (void)pad, (tiles_hall_sample_t){.sample_time_ms = g_now_ms, .valid = true}; }
bool tiles_controls_shift(void) { return s_shift; }
void tiles_controls_shift_used(void) {}
bool tiles_controls_take_metronome(void) { return false; }
void tiles_buttons_set_standby_led(uint8_t id, float level) { (void)id, (void)level; }
void tiles_haptics_trigger_touch_pulse(uint8_t pad) { (void)pad; }
void tiles_haptics_trigger_tick(uint8_t pad) { (void)pad; }
static uint32_t s_hit_clicks;
void tiles_haptics_trigger_click(uint8_t pad, uint8_t v) { (void)pad, (void)v, s_hit_clicks++; }
static uint8_t s_thumps[25]; /* how many on each pad */
void tiles_haptics_trigger_drum(uint8_t pad, uint8_t v, uint8_t drum) { (void)v, (void)drum, s_hit_clicks++, s_thumps[pad]++; }
static uint32_t s_over; /* a bit a pad */
void tiles_haptics_drum_over(uint8_t pad) { s_over |= 1u << (pad - 1u); }
void tiles_haptics_drum_replayed(uint8_t pad) { (void)pad; }
static uint32_t s_ticks, s_tick_accents, s_tick_fingers, s_tick_in;
static bool s_touch_clicks = true;
void tiles_haptics_touch_clicks(bool on) { s_touch_clicks = on; }
void tiles_haptics_beat(uint32_t pads, uint32_t in_ms, bool accent) {
    s_ticks++, s_tick_accents += accent ? 1u : 0u, s_tick_fingers = pads, s_tick_in = in_ms;
}
void tiles_lighting_set_standby_frame(const float rgb[][3], uint8_t n) { (void)n, memcpy(s_frame, rgb, sizeof(s_frame)); }
void tiles_lighting_set_standby_underglow_rgb(uint8_t i, float r, float g, float b) { (void)i, (void)r, (void)g, (void)b; }
void tiles_lighting_melodic_rest_rgb(uint8_t pad, float rgb[3]) { (void)pad, rgb[0] = rgb[1] = rgb[2] = 0.1f; }
uint32_t tiles_shift_light_rgb(void) { return 0u; }
float tiles_expression_apply_curve(uint8_t curve, float x) { return (void)curve, x; }
static tiles_tune_t s_tune = {.strike_depth = 300.0f, .key_up_depth = 100u, .drum_window_ms = 6u, .drum_rearm = 0.5f};
const tiles_tune_t *tiles_tune(void) { return &s_tune; }
uint8_t tiles_expression_drum_velocity(float peak) { return (uint8_t)(peak / 8.0f); }
float tiles_expression_drum_full_depth(void) { return 1000.0f; }
void tiles_drum_kit_select(uint8_t drum) { s_drum = drum; }
uint8_t tiles_drum_kit_selected(void) { return s_drum; }
void tiles_drum_kit_use(uint8_t instrument) { (void)instrument; }
static uint8_t s_step_velocity[8];
void tiles_drum_kit_set_mix(uint8_t drum, uint8_t kit) { (void)drum, (void)kit; }
uint8_t tiles_drum_kit_mix(uint8_t drum) { return (void)drum, 0u; }
void tiles_drum_kit_set_step_velocity(uint8_t drum, uint8_t v) { s_step_velocity[drum] = v; }
uint8_t tiles_drum_kit_step_velocity(uint8_t drum) { return s_step_velocity[drum] != 0u ? s_step_velocity[drum] : 100u; }
void tiles_audio_engine_set_drum_fx(uint8_t drum, uint8_t which, uint8_t v) { (void)drum, (void)which, (void)v; }
uint8_t tiles_audio_engine_drum_fx(uint8_t drum, uint8_t which) { return (void)drum, (void)which, 0u; }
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
bool tiles_midi_clock_is_running(void) { return s_clock_on; }
static uint32_t s_taps;
bool tiles_midi_clock_register_tap(uint32_t now) { return (void)now, s_taps++, false; }
static bool s_start_edge;
bool tiles_midi_clock_restart(void) { return s_clock_on = s_start_edge = true; }
void tiles_midi_note_on(uint8_t ch, uint8_t note, uint8_t v) { (void)ch, (void)v, s_ons++, s_sounding++, s_last_note = note; }
void tiles_midi_note_off(uint8_t ch, uint8_t note, uint8_t v) { (void)ch, (void)note, (void)v, s_sounding--; }
void tiles_midi_out_drums_begin(void) {}
void tiles_midi_out_drums_end(void) {}
void tiles_midi_out_parts_begin(void) {}
void tiles_midi_out_parts_end(void) {}
void tiles_usb_audio_click(tiles_click_t kind, bool accent) {
    s_clicks++, s_accents += accent ? 1u : 0u, s_kind[kind]++;
}
void tiles_usb_audio_drum_hit(uint8_t slot, uint8_t v) { s_last_drum = slot, s_last_velocity = v, s_drum_hits++; }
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
static void touch(uint8_t pad) { s_touch[pad] = true, run(20), s_touch[pad] = false, run(20); }
static bool blue(uint8_t pad) { return s_frame[pad - 1u][2] > 0.9f && s_frame[pad - 1u][0] < 0.1f; }
static float sum(uint8_t pad) { return s_frame[pad - 1u][0] + s_frame[pad - 1u][1] + s_frame[pad - 1u][2]; }

/* The drum sequencer: drums on columns 5-6, the selected one's steps on 1-4. */
static void test_drums(void) {
    uint8_t beat = tiles_deck_tape_of(TILES_DECK_DRUMS, 0u), n[4];
    uint32_t hits = s_drum_hits;
    tiles_deck_mode_show(TILES_DECK_SCREEN_HOME);
    tiles_deck_mode_select_track(TILES_DECK_DRUMS);
    tiles_deck_mode_show(TILES_DECK_SCREEN_DRUMS);
    run(20);
    assert(blue(5) && s_drum == 0u);

    /* A touch selects a drum and plays nothing; a step's touch turns it on for that drum. */
    touch(6);
    assert(s_drum == 1u && blue(6) && !blue(5) && s_drum_hits == hits);
    touch(7);
    assert(notes(beat, 4u, n) == 1u && n[0] == TILES_DRUM_FIRST_NOTE + 1u && sum(7) > 0.5f);
    touch(5);
    assert(s_drum == 0u && sum(7) < 0.2f); /* the kick has nothing there */
    touch(7);
    assert(notes(beat, 4u, n) == 2u);
    touch(7);
    assert(notes(beat, 4u, n) == 1u && n[0] == TILES_DRUM_FIRST_NOTE + 1u);

    /* A push plays it, once, harder louder, and a finger resting on it is the encoder's drum. */
    s_touch[11] = true, run(20);
    assert(s_drum == 2u && tiles_deck_mode_drum_held() && s_drum_hits == hits);
    s_depth[11] = 800u, run(200);
    assert(s_drum_hits == hits + 1u && s_last_drum == 2u && s_last_velocity == 100u);
    assert(s_hit_clicks == 1u); /* a motor that stops by itself: a held kick wouldn't link here */
    s_depth[11] = 200u, run(60), s_depth[11] = 880u, run(60); /* again, the finger never off it */
    assert(s_drum_hits == hits + 2u && s_last_velocity == 110u && s_hit_clicks == 2u);
    up(11);
    assert(!tiles_deck_mode_drum_held());
    hits++;

    /* A hit held while steps go in: they take its strength, and so do the drum's from then on. */
    uint8_t v = 0u;
    s_touch[11] = true, run(20), s_depth[11] = 960u, run(60);
    assert(s_last_velocity == 120u && s_drum_hits == hits + 2u);
    touch(1);
    assert(tiles_deck_step_notes(beat, 0u, n, 4u, &v) == 1u && v == 120u);
    up(11);
    touch(2);
    assert(tiles_deck_step_notes(beat, 1u, n, 4u, &v) == 1u && v == 120u);
    /* A softer one held: a step that's on takes it, and at it already it goes. */
    s_touch[11] = true, run(20), s_depth[11] = 640u, run(60);
    touch(1);
    assert(tiles_deck_step_notes(beat, 0u, n, 4u, &v) == 1u && v == 80u);
    touch(1);
    assert(!tiles_deck_step_on(beat, 0u));
    up(11);
    touch(2); /* without a hit held, a step only goes on and off */
    assert(!tiles_deck_step_on(beat, 1u));
    touch(5), touch(1);
    assert(tiles_deck_step_notes(beat, 0u, n, 4u, &v) == 1u && v == 100u); /* another drum has its own */
    touch(1), touch(11);
    hits += 2u;

    /* Shift: the drums' pads are the pages; one held 2 s goes on. */
    s_shift = true, run(20);
    touch(6);
    touch(1); /* no step */
    s_shift = false, run(20);
    assert(s_drum == 2u && s_drum_hits == hits + 1u && tiles_deck_tape(beat)->notes == 1u);
    touch(1); /* page 2's first */
    assert(notes(beat, 16u, n) == 1u && n[0] == TILES_DRUM_FIRST_NOTE + 2u && tiles_deck_tape(beat)->pages_on == 3u);
    s_shift = true, run(20);
    s_touch[11] = true, run(2100), s_touch[11] = false, run(20);
    s_shift = false, run(20);
    assert(tiles_deck_tape(beat)->pages_on == 7u && s_drum_hits == hits + 1u);

    /* A drum tape held on Home opens there, that finger doing nothing more;
     * the encoder's next track opens as steps too, but not from Play. */
    tiles_deck_mode_show(TILES_DECK_SCREEN_HOME);
    s_touch[11] = true, s_depth[11] = 700u, run(700);
    assert(tiles_deck_mode_screen() == TILES_DECK_SCREEN_DRUMS && s_drum_hits == hits + 1u);
    up(11);
    tiles_deck_mode_select_track(0u);
    assert(tiles_deck_mode_screen() == TILES_DECK_SCREEN_STEPS);
    tiles_deck_mode_show(TILES_DECK_SCREEN_HOME);
    tiles_deck_mode_select_track(TILES_DECK_DRUMS);
    tiles_deck_mode_show(TILES_DECK_SCREEN_DRUMS);
    tiles_deck_mode_select_track(0u);
    assert(tiles_deck_mode_screen() == TILES_DECK_SCREEN_DRUMS); /* op_mode.c's Play takes it from here */
}

/* ---- takes ---- */
static uint32_t s_pulses, s_song;
/* The clock runs on, a pulse a pass (a start's first pass is the song's first pulse). */
static void clock_run(uint32_t pulses) {
    for (uint32_t i = 0; i < pulses; i++) {
        bool start = s_start_edge;
        s_start_edge = false;
        s_song = start ? 0u : s_song + 1u;
        s_pulses++;
        tiles_deck_mode_advance((tiles_midi_clock_state_t){
            .running = true, .start_edge = start, .pulse_count = s_pulses, .song_pulse = s_song});
    }
}
static void clock_stop(void) {
    s_clock_on = s_start_edge = false;
    tiles_deck_mode_advance((tiles_midi_clock_state_t){.pulse_count = s_pulses});
    (void)tiles_deck_mode_take_idle();
}
static void keys(void) { tiles_deck_mode_keys(g_now_ms, TILES_DECK_KEYS_OFF); }
static void record(void) { s_shift = s_diamond = true, keys(), keys(), s_shift = s_diamond = false, keys(); }
static bool waiting(void) { bool w = false; return tiles_deck_mode_recording(&w) && w; }
static bool rolling(void) { bool w = false; return tiles_deck_mode_recording(&w) && !w; }

static void test_takes(void) {
    uint8_t row = 1u; /* selected by test_drums() */
    uint8_t tape = tiles_deck_tape_of(0u, row), n[4];
    tiles_deck_mode_show(TILES_DECK_SCREEN_HOME);
    tiles_deck_mode_select_track(0u);
    clock_stop();

    /* Diamond alone: no take. Shift + diamond: a bar of the count-in's clicks, the take on the
     * next with its own. */
    s_diamond = true, keys(), s_diamond = false, keys();
    assert(!waiting() && !rolling());
    s_clicks = s_accents = 0u;
    record();
    assert(waiting() && s_clock_on && tiles_deck_mode_take_show_request());
    clock_run(96);
    assert(waiting() && s_clicks == 4u && s_accents == 1u && s_kind[TILES_CLICK_COUNT_IN] == 4u);
    clock_run(1);
    assert(rolling() && tiles_deck_recording() == tape && s_clicks == 5u && s_accents == 2u && s_kind[TILES_CLICK_RECORD] == 1u);
    tiles_deck_mode_live_note(true, 0u, 60u, 100u);
    clock_run(12);
    tiles_deck_mode_live_note(false, 0u, 60u, 0u);
    clock_run(36);
    assert(s_clicks == 7u);

    /* The metronome's double click quiets this take only. */
    tiles_deck_mode_toggle_metronome();
    clock_run(24);
    assert(s_clicks == 7u);

    /* Again: it ends at the bar, and loops without a click. */
    record();
    clock_run(23);
    assert(!rolling() && tiles_deck_recording() == TILES_DECK_NONE && notes(tape, 0u, n) == 1u && n[0] == 60u);
    clock_run(96);
    assert(s_clicks == 7u && tiles_deck_mode_playing());

    /* While it plays: from the next bar, clicking again; again before that: called off. */
    clock_run(10);
    record();
    assert(waiting());
    record();
    assert(!waiting() && !rolling());
    record();
    clock_run(86);
    assert(waiting());
    clock_run(1);
    assert(rolling() && s_clicks == 7u + 4u && s_kind[TILES_CLICK_COUNT_IN] == 4u + 3u);
    assert(s_kind[TILES_CLICK_RECORD] == 3u + 1u && s_kind[TILES_CLICK_PLAY] == 0u);
    clock_stop();
    assert(!rolling());

    /* The metronome already running: its own click, the count-in's until the take, the take's
     * through it, and its own again from the bar the take closes on. */
    memset(s_kind, 0, sizeof(s_kind));
    tiles_deck_mode_toggle_metronome();
    (void)tiles_midi_clock_restart();
    clock_run(48);
    assert(s_kind[TILES_CLICK_PLAY] == 2u);
    record();
    clock_run(48);
    assert(waiting() && s_kind[TILES_CLICK_COUNT_IN] == 2u);
    clock_run(95);
    assert(rolling() && s_kind[TILES_CLICK_RECORD] == 4u && s_kind[TILES_CLICK_PLAY] == 2u);
    record();
    clock_run(2);
    assert(!rolling() && s_kind[TILES_CLICK_RECORD] == 4u && s_kind[TILES_CLICK_PLAY] == 3u);
    tiles_deck_mode_toggle_metronome();
    clock_stop();

    /* The last tape deleted while it plays: the clock may stop, once; not again as the metronome
     * runs alone. */
    record();
    clock_run(97);
    record();
    clock_run(100);
    assert(tiles_deck_mode_playing() && !tiles_deck_mode_take_idle());
    tiles_deck_delete_tape(tape);
    clock_run(1);
    assert(!tiles_deck_mode_playing() && tiles_deck_mode_take_idle());
    clock_stop();
    (void)tiles_midi_clock_restart();
    clock_run(200);
    assert(!tiles_deck_mode_take_idle());
    clock_stop();

    /* Hit just before the take: its first step, held as long as the key; any earlier isn't in it. */
    tiles_deck_clear_tape(tape);
    record();
    clock_run(90);
    tiles_deck_mode_live_note(true, 0u, 55u, 100u), tiles_deck_mode_live_note(false, 0u, 55u, 0u);
    clock_run(5);
    tiles_deck_mode_live_note(true, 0u, 57u, 100u);
    tiles_deck_mode_live_note(true, 0u, 59u, 100u), tiles_deck_mode_live_note(false, 0u, 59u, 0u);
    assert(waiting());
    clock_run(12);
    tiles_deck_mode_live_note(false, 0u, 57u, 0u);
    assert(rolling() && notes(tape, 0u, n) == 2u && n[0] + n[1] == 57u + 59u && tiles_deck_tape(tape)->notes == 2u);
    assert(tiles_deck_tape(tape)->pages_on == 1u);
    clock_stop();

    /* No count-in: at once. Two bars: the third. */
    tiles_deck_clear_tape(tape);
    tiles_deck_mode_set_count_in(0u);
    record();
    clock_run(1);
    assert(rolling());
    clock_stop();
    tiles_deck_clear_tape(tape);
    tiles_deck_mode_set_count_in(2u);
    record();
    clock_run(192);
    assert(waiting());
    clock_run(1);
    assert(rolling());

    /* A new signature waits until nothing plays; 3/4 then counts and records in threes. */
    tiles_deck_mode_set_count_in(1u);
    tiles_deck_mode_set_signature(1u);
    clock_run(1);
    assert(tiles_deck_mode_signature() == 1u && tiles_deck_page_steps() == 16u);
    clock_stop();
    tiles_deck_clear_tape(tape);
    clock_stop();
    assert(tiles_deck_page_steps() == 12u);
    s_clicks = s_accents = 0u;
    record();
    clock_run(72);
    assert(waiting() && s_clicks == 3u && s_accents == 1u);
    clock_run(1);
    assert(rolling() && s_accents == 2u);
    record();
    clock_run(72);
    assert(!rolling() && tiles_deck_tape(tape)->pages_on == 1u);
    clock_stop();

    /* The steps past its bar are dark and do nothing. */
    tiles_deck_mode_select_track(TILES_DECK_DRUMS);
    tiles_deck_mode_show(TILES_DECK_SCREEN_DRUMS);
    uint8_t beat = tiles_deck_tape_of(TILES_DECK_DRUMS, row);
    uint16_t before = tiles_deck_tape(beat)->notes;
    touch(19);
    assert(tiles_deck_tape(beat)->notes == before && sum(19) == 0.0f && sum(16) > 0.0f);
    tiles_deck_mode_select_track(1u);
    tiles_deck_mode_show(TILES_DECK_SCREEN_STEPS);
    press(19);
    assert(!picking());

    /* 6/8: eighths click, one accent a bar. Without the metronome only the count-in does. */
    clock_stop();
    tiles_deck_mode_set_signature(3u);
    tiles_deck_mode_set_record_metronome(false);
    s_clicks = s_accents = 0u;
    record();
    clock_run(72);
    assert(s_clicks == 6u && s_accents == 1u && tiles_deck_mode_since_beat(13u) == 1u);
    clock_run(24);
    assert(rolling() && s_clicks == 6u);
    clock_stop();
    tiles_deck_mode_set_record_metronome(true);
    tiles_deck_mode_set_signature(0u);

    /* The bench's metronome, as the double click. */
    char out[256], *none[3] = {NULL, NULL, NULL};
    assert(tiles_deck_mode_test("METRONOME", none, out, sizeof(out)) && strcmp(out, "OK on") == 0);
    assert(tiles_deck_mode_test("METRONOME", none, out, sizeof(out)) && strcmp(out, "OK off") == 0);

    /* The Clock screen's ticks: the beat on the pads, told ahead of it once
     * each, beat 1 the strong one. Switched on they start the clock. */
    clock_stop();
    tiles_deck_mode_show(TILES_DECK_SCREEN_CLOCK);
    s_ticks = s_tick_accents = s_clicks = 0u;
    down(5u, 900u), up(5u);
    assert(s_clock_on && !s_touch_clicks && s_clicks == 0u);
    for (uint32_t i = 0; i < 192u; i++) { /* two bars */
        uint32_t before = s_ticks;
        clock_run(1u);
        if (s_ticks != before && i > 0u) {
            uint32_t k = 0u;
            while (tiles_deck_mode_since_beat(s_song + k) != 0u) { k++; }
            uint32_t want = (uint32_t)((float)k * 500.0f / 24.0f);
            assert(s_tick_in == want && want >= 40u && want <= 71u);
        }
    }
    assert(s_ticks == 9u && s_tick_accents == 3u && s_clicks == 0u); /* the third bar's first told already */
    /* Stopped, with the ticks still on: no beat to feel, so a finger clicks. */
    clock_stop();
    assert(s_touch_clicks);
    s_clock_on = s_start_edge = true;
    clock_run(1u);
    assert(!s_touch_clicks);
    (void)tiles_deck_mode_take_idle();
    down(12u, 900u), up(12u); /* any of its four pads */
    assert(s_touch_clicks && tiles_deck_any_playing() && !tiles_deck_mode_take_idle()); /* a tape is still on the clock */
    s_ticks = 0u;
    clock_run(96u);
    assert(s_ticks == 0u);
    clock_stop();

    /* The drum tape: a finger resting on a pad feels its drum, on the drums' screen alone;
     * no other pad moves, and a finger that plays feels its own hits only. */
    uint8_t drums = tiles_deck_tape_of(TILES_DECK_DRUMS, 0u), both[2] = {TILES_DRUM_FIRST_NOTE, TILES_DRUM_FIRST_NOTE + 2u};
    uint8_t rests = tiles_drum_pad_for_voice(2u), other = tiles_drum_pad_for_voice(0u);
    for (uint8_t step = 0u; step < 16u; step++) {
        (void)tiles_deck_set_step(drums, step, both, 2u, 90u);
    }
    (void)tiles_deck_song_stop();
    s_clock_on = s_start_edge = true;
    clock_run(1u);
    for (uint32_t there = 0u; there < 2u; there++) {
        tiles_deck_mode_show(there ? TILES_DECK_SCREEN_DRUMS : TILES_DECK_SCREEN_MIX);
        s_touch[rests] = there != 0u;
        run(300);
        memset(s_thumps, 0, sizeof(s_thumps));
        uint32_t played = s_drum_hits;
        assert(tiles_deck_play_soon(drums)); /* from its top */
        for (uint32_t i = 0; i < 24u; i++) { clock_run(1u), run(20); }
        assert(s_drum_hits >= played + 6u && s_thumps[other] == 0u && (there ? s_thumps[rests] >= 3u : s_thumps[rests] == 0u));
    }
    s_touch[rests] = false, run(40);
    memset(s_thumps, 0, sizeof(s_thumps));
    for (uint32_t hit = 1u; hit <= 4u; hit++) { /* on, pushed and off within 120 ms, the tape going on */
        s_touch[rests] = true;
        for (uint32_t i = 0; i < 12u; i++) {
            s_depth[rests] = i >= 2u && i < 9u ? 900u : 0u;
            clock_run(i % 2u), run(10);
        }
        s_touch[rests] = true, s_over = 0u, run(10);
        assert(((s_over >> (rests - 1u)) & 1u) == 0u);
        s_touch[rests] = false;
        for (uint32_t i = 0; i < 6u; i++) { clock_run(1u), run(20); }
        assert(s_thumps[rests] == hit && s_thumps[other] == 0u && ((s_over >> (rests - 1u)) & 1u) != 0u);
    }
    (void)tiles_deck_song_stop();
    clock_stop();
    tiles_deck_mode_show(TILES_DECK_SCREEN_STEPS);

    /* Square joining diamond and shift is another combo: no take. */
    s_shift = s_plus = true, keys(); /* shift + "+" does nothing */
    assert(!waiting() && !rolling());
    s_shift = s_plus = false, keys();
    s_shift = s_diamond = true, keys();
    assert(waiting());
    s_square = true, keys();
    assert(!waiting() && !rolling());
    keys();
    assert(!waiting());
    s_shift = s_diamond = s_square = false, keys();
    clock_stop();
}

/* The Clock screen: five blocks, each its colour, what's on the brightest. */
static bool coloured(uint8_t pad, float r, float g, float b) {
    const float *f = s_frame[pad - 1u], at = f[0] > f[1] ? (f[0] > f[2] ? f[0] : f[2]) : f[1] > f[2] ? f[1] : f[2];
    return at > 0.0f && fabsf(f[0] - r * at) < 0.01f && fabsf(f[1] - g * at) < 0.01f && fabsf(f[2] - b * at) < 0.01f;
}
/* `upper` in green over columns 1-3, `lower` in white over 4-6. */
static bool spells(uint8_t upper, uint8_t lower) {
    for (uint8_t i = 0; i < 24u; i++) {
        uint8_t c = i % 6u;
        const tiles_glyph_t *g = tiles_pixel_font_digit(c < 3u ? upper : lower);
        bool lit = ((g->cols[c % 3u] >> (i / 6u)) & 1u) != 0u;
        if (lit ? !(c < 3u ? coloured((uint8_t)(i + 1u), 0.0f, 1.0f, 0.1f) : coloured((uint8_t)(i + 1u), 1.0f, 1.0f, 1.0f))
                : sum((uint8_t)(i + 1u)) != 0.0f) {
            return false;
        }
    }
    return true;
}
static void clock_arrive(void) {
    for (uint32_t odd = 0; odd < 2u; odd++) { /* the tempo goes by, whatever the ms it begins on */
        g_now_ms |= 1u, g_now_ms += odd;
        tiles_deck_mode_show(TILES_DECK_SCREEN_HOME);
        tiles_deck_mode_show(TILES_DECK_SCREEN_CLOCK);
        run(500u);
        assert(sum(13) == 0.0f || !coloured(13, 0.0f, 1.0f, 0.1f));
        run(2500u);
        assert(coloured(13, 0.0f, 1.0f, 0.1f));
    }
}
static void test_clock(void) {
    (void)tiles_deck_song_stop(); /* "-" */
    clock_stop();
    tiles_deck_mode_set_signature(0u), tiles_deck_mode_set_count_in(1u);
    clock_arrive();
    static const uint8_t k_top[3][4] = {{1, 2, 7, 8}, {3, 4, 9, 10}, {5, 6, 11, 12}};
    for (uint8_t k = 0; k < 4u; k++) {
        assert(coloured(k_top[0][k], 1.0f, 1.0f, 1.0f) && coloured(k_top[1][k], 0.0f, 0.35f, 1.0f) &&
               coloured(k_top[2][k], 1.0f, 0.0f, 1.0f));
    }
    static const uint8_t k_bar[8] = {13, 14, 15, 16, 19, 20, 21, 22}, k_in[4] = {17, 18, 23, 24};
    for (uint8_t k = 0; k < 7u; k++) {
        assert(coloured(k_bar[k], 0.0f, 1.0f, 0.1f) && (sum(k_bar[k]) > 0.3f) == (k < 4u));
    }
    assert(sum(k_bar[7]) == 0.0f);
    for (uint8_t k = 0; k < 4u; k++) {
        assert(coloured(k_in[k], 1.0f, 0.45f, 0.0f) && (sum(k_in[k]) > 0.5f) == (k < 1u));
    }

    /* Taps, on any of its pads, and a press just after arriving, while the tempo goes by. */
    s_taps = 0u;
    press(1), press(8), press(7);
    assert(s_taps == 3u);
    clock_arrive();
    tiles_deck_mode_show(TILES_DECK_SCREEN_HOME), tiles_deck_mode_show(TILES_DECK_SCREEN_CLOCK);
    run(300u);
    press(24);
    assert(tiles_deck_mode_count_in() == 4u && sum(24) > 0.5f && sum(18) > 0.5f);

    /* The count-in's bars; the lit one again: none. */
    press(18);
    assert(tiles_deck_mode_count_in() == 2u && sum(18) > 0.5f && sum(23) < 0.5f);
    press(18);
    assert(tiles_deck_mode_count_in() == 0u && sum(17) < 0.5f);
    press(17);
    assert(tiles_deck_mode_count_in() == 1u);

    /* The bar's last beat picks the signature, spelled out a moment; beats with none do nothing. */
    static const uint8_t k_sig[7] = {0xFF, 0xFF, 1, 0, 2, 3, 4};
    for (uint8_t k = 0; k < 7u; k++) {
        uint8_t was = tiles_deck_mode_signature();
        press(k_bar[k]);
        assert(tiles_deck_mode_signature() == (k_sig[k] == 0xFFu ? was : k_sig[k]));
        static const uint8_t k_lower[5] = {4u, 4u, 8u, 8u, 8u};
        assert(k < 2u || spells((uint8_t)(k + 1u), k_lower[k_sig[k]]));
        run(900u);
        for (uint8_t j = 0; k >= 2u && j < 7u; j++) {
            assert((sum(k_bar[j]) > 0.3f) == (j <= k));
        }
    }
    press(22), run(900u);
    assert(tiles_deck_mode_signature() == 4u); /* the dark pad */

    /* The click on starts the clock, and its beat walks along the bar: 7/8 here. */
    s_clicks = 0u;
    press(10);
    assert(s_clock_on && sum(3) > 0.8f && sum(10) > 0.8f && sum(5) < 0.5f);
    for (uint32_t beat = 0; beat < 14u; beat++, clock_run(12u)) {
        clock_run(beat == 0u ? 1u : 0u);
        run(2u);
        for (uint8_t j = 0; j < 7u; j++) {
            assert((sum(k_bar[j]) > 1.0f) == (j == beat % 7u));
        }
    }
    assert(s_clicks >= 14u && !tiles_deck_any_playing()); /* the beat alone: what "-" stopped stays so */
    (void)tiles_deck_mode_take_idle();
    press(3);
    assert(tiles_deck_mode_take_idle() && sum(3) < 0.5f);
    clock_stop();

    /* While a tape plays, a new signature blinks until it stops. */
    tiles_deck_mode_set_signature(0u);
    tiles_deck_mode_show(TILES_DECK_SCREEN_HOME);
    tiles_deck_mode_select_track(TILES_DECK_DRUMS);
    press(5);
    clock_run(97u);
    assert(tiles_deck_any_playing());
    clock_arrive();
    press(15), run(900u);
    float low = 9.0f, high = 0.0f;
    for (uint32_t i = 0; i < 400u; i++) {
        run(2u);
        low = sum(13) < low ? sum(13) : low, high = sum(13) > high ? sum(13) : high;
    }
    assert(tiles_deck_mode_signature() == 1u && low < 0.3f && high > 0.6f && sum(16) < 0.2f);
    clock_stop(), clock_stop(); /* in the pass after */
    run(900u);
    float steady = sum(13);
    run(300u);
    assert(sum(13) == steady);
    tiles_deck_mode_set_signature(0u);
    printf("  clock: five colours, taps, click, ticks, the bar's beats and the count-in\n");
}

/* The drums' page follows what plays, and holds still while it's edited. */
static unsigned page(void) {
    char out[256], *none[3] = {NULL, NULL, NULL};
    assert(tiles_deck_mode_test("STATE", none, out, sizeof(out)));
    return (unsigned)atoi(strstr(out, "page=") + 5);
}
static void test_follow(void) {
    clock_stop(); /* test_drums() left pages 1-3 on */
    tiles_deck_mode_show(TILES_DECK_SCREEN_HOME);
    tiles_deck_mode_select_track(TILES_DECK_DRUMS);
    press(5); /* the first row's drum tape: selects and plays it */
    tiles_deck_mode_show(TILES_DECK_SCREEN_DRUMS);
    clock_run(96u * 4u), run(20);
    uint8_t row = tiles_deck_playing(TILES_DECK_DRUMS);
    assert(row == 0u);
    unsigned seen = 0u;
    for (uint32_t bar = 0; bar < 3u; bar++, clock_run(96u), run(2)) {
        assert(page() == tiles_deck_head_step(TILES_DECK_DRUMS) / 16u + 1u);
        seen |= 1u << page();
    }
    assert(seen == 0xEu);
    unsigned here = page(); /* a step touched: it stays, then goes on */
    touch(1), touch(1);
    clock_run(96u), run(20);
    assert(page() == here && tiles_deck_head_step(TILES_DECK_DRUMS) / 16u + 1u != here);
    g_now_ms += 4000u, run(2);
    assert(page() == tiles_deck_head_step(TILES_DECK_DRUMS) / 16u + 1u);
}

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

    test_drums();
    test_takes();
    test_follow();
    test_clock();
    printf("test_steps: ok\n");
    return 0;
}
