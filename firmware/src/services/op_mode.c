#include "op_mode.h"

#include "arp.h"
#include "board_layout.h"
#include "board_pins.h"
#include "buttons.h"
#include "cv_gate.h"
#include "debug_mode.h"
#include "audio_engine.h"
#include "controls.h"
#include "device_mode.h"
#include "drum_kit.h"
#include "mode_overrides.h"
#include "drum_seq.h"
#include "harmony.h"
#include "bounce.h"
#include "expression.h"
#include "expression_control.h"
#include "game_mode.h"
#include "hall.h"
#include "light_effects.h"
#include "log_store.h"
#include "strike_settle.h"
#include "haptics.h"
#include "lighting.h"
#include "midi_clock.h"
#include "midi_in.h"
#include "midi_channels.h"
#include "menu_order.h"
#include "midi_out.h"
#include "note_map.h"
#include "octave_control.h"
#include "physics.h"
#include "play_state.h"
#include "product_identity.h"
#include "seq_pattern.h"
#include "standby.h"
#include "sound_menu.h"
#include "show_link.h"
#include "deck.h"
#include "deck_core.h"
#include "storage_flash.h"
#include "flash_staging.h"
#include "touch.h"
#include "usb_audio.h"
#include "fx_memory.h"

#include "flash_map.h"

#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"

#include "pico/platform/sections.h"
#include "pico/time.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>

/* Modes, in the order they were added. */
/* SONG: removed (2026-11-23), its number kept so saved modes keep theirs;
 * SCENE_LAUNCH: Ableton mode. */
typedef enum {
    OP_MODE_MELODIC = 0,
    OP_MODE_CHORD,
    OP_MODE_SEQUENCER,
    OP_MODE_GUITAR,
    OP_MODE_SONG,
    OP_MODE_SCENE_LAUNCH,
    OP_MODE_DRUM,
    OP_MODE_HARMONY, /* Prism */
    OP_MODE_BOUNCE,  /* Bouncing notes */
    OP_MODE_RIPPLES, /* the physics modes (physics.h) */
    OP_MODE_SAND,
    OP_MODE_ORBITS,
    OP_MODE_CRADLE, /* Newton's cradle */
    OP_MODE_DECK,   /* standalone's home: the tape recorder (deck.h) */
    OP_MODE_SHOW_DESK, /* Show Control's desk (show_link.c) */
    OP_MODE_ARP, /* melodic's pads, arpeggiated (arp.h) */
} tiles_op_mode_t;

/* A physics mode's kind (physics.h), or TILES_PHYS_NONE. */
static int phys_kind_of(tiles_op_mode_t mode) {
    switch (mode) {
    case OP_MODE_RIPPLES:
        return TILES_PHYS_RIPPLES;
    case OP_MODE_SAND:
        return TILES_PHYS_SAND;
    case OP_MODE_ORBITS:
        return TILES_PHYS_ORBITS;
    case OP_MODE_CRADLE:
        return TILES_PHYS_CRADLE;
    default:
        return TILES_PHYS_NONE;
    }
}

static void mode_underglow(void); /* the active mode's colour on the underglow */
/* The Deck shown for a drum take: its drum pads, not its home (deck_keys()). */
static bool s_deck_keep_screen;

/* Lanes play on the Parts USB port, never the MPE zone. */
static void part_note_on(uint8_t channel, uint8_t note, uint8_t velocity) {
    tiles_midi_out_parts_begin();
    tiles_midi_note_on(channel, note, velocity);
    tiles_midi_out_parts_end();
}

static void part_note_off(uint8_t channel, uint8_t note, uint8_t release_velocity) {
    tiles_midi_out_parts_begin();
    tiles_midi_note_off(channel, note, release_velocity);
    tiles_midi_out_parts_end();
}


/* The mode menu (README, "Modes and keys"): its modes and colours here,
 * their pads menu_order's, which the companion app can rearrange. A mode's
 * underglow and resting pads are its menu colour. A new mode is a row here
 * and an item in menu_order.h. */
/* play_state's saved mode numbers past the drum mode: Volca (drum mode with
 * its flag) and Harmony. Fixed: they're in flash. */
#define OP_PLAY_STATE_VOLCA 7u
#define OP_PLAY_STATE_HARMONY 8u
#define OP_PLAY_STATE_HARMONY_OLD_B 9u /* 0.6.1's A/B test layout: opens Prism */
#define OP_PLAY_STATE_BOUNCE 10u
#define OP_PLAY_STATE_RIPPLES 11u
#define OP_PLAY_STATE_SAND 12u
#define OP_PLAY_STATE_ORBITS 13u
#define OP_PLAY_STATE_CRADLE 14u
#define OP_PLAY_STATE_DECK 15u
#define OP_PLAY_STATE_ARP 16u

/* Mode colours by family (README). The crash indicator's red pulses; the
 * Sequencer's is steady. */
#define OP_MENU_MELODIC_R 1.0f
#define OP_MENU_MELODIC_G 0.0f
#define OP_MENU_MELODIC_B 1.0f
#define OP_MENU_CHORD_R 1.0f
#define OP_MENU_CHORD_G 0.3f
#define OP_MENU_CHORD_B 0.55f
#define OP_MENU_SEQUENCER_R 1.0f
#define OP_MENU_SEQUENCER_G 0.06f
#define OP_MENU_SEQUENCER_B 0.0f
#define OP_MENU_GUITAR_R TILES_LIGHTING_BASS_R
#define OP_MENU_GUITAR_G TILES_LIGHTING_BASS_G
#define OP_MENU_GUITAR_B TILES_LIGHTING_BASS_B
#define OP_MENU_SCENE_LAUNCH_R 0.0f
#define OP_MENU_SCENE_LAUNCH_G 0.75f
#define OP_MENU_SCENE_LAUNCH_B 0.55f

/* Triangle LED while the mode menu is open (monochrome, so brightness
 * only). Off otherwise. */
#define OP_TRIANGLE_LED_MENU_LEVEL 1.0f

/* Diamond LED (Ableton transport): stopped = off, playing = on, record
 * armed = double blink + pause, recording = slow pulse (like circle's
 * deep-sleep pulse). */
#define OP_TRANSPORT_LED_STOPPED_LEVEL 0.0f
#define OP_TRANSPORT_LED_PLAYING_LEVEL 1.0f
/* Armed: on, gap, on, pause (860 ms cycle). Unmeasured. */
#define OP_TRANSPORT_ARMED_BLINK_ON_MS 120u
#define OP_TRANSPORT_ARMED_BLINK_GAP_MS 120u
#define OP_TRANSPORT_ARMED_PAUSE_MS 500u

/* Double-blink rhythm; also the menu's "playing in background" pad. */
static bool double_blink_on(uint32_t now_ms) {
    uint32_t cycle_ms = OP_TRANSPORT_ARMED_BLINK_ON_MS * 2u + OP_TRANSPORT_ARMED_BLINK_GAP_MS + OP_TRANSPORT_ARMED_PAUSE_MS;
    uint32_t t = now_ms % cycle_ms;
    return t < OP_TRANSPORT_ARMED_BLINK_ON_MS ||
           (t >= OP_TRANSPORT_ARMED_BLINK_ON_MS + OP_TRANSPORT_ARMED_BLINK_GAP_MS &&
            t < OP_TRANSPORT_ARMED_BLINK_ON_MS * 2u + OP_TRANSPORT_ARMED_BLINK_GAP_MS);
}

/* Between the two flashes (dark, so they read as two). */
static bool double_blink_gap(uint32_t now_ms) {
    uint32_t cycle_ms = OP_TRANSPORT_ARMED_BLINK_ON_MS * 2u + OP_TRANSPORT_ARMED_BLINK_GAP_MS + OP_TRANSPORT_ARMED_PAUSE_MS;
    uint32_t t = now_ms % cycle_ms;
    return t >= OP_TRANSPORT_ARMED_BLINK_ON_MS && t < OP_TRANSPORT_ARMED_BLINK_ON_MS + OP_TRANSPORT_ARMED_BLINK_GAP_MS;
}
/* Recording: the same breathing shape as standby's deep-sleep pulse,
 * duplicated (standby's constants are file-local). */
#define OP_TRANSPORT_RECORDING_PULSE_PERIOD_MS 3000.0f
#define OP_TRANSPORT_RECORDING_PULSE_MIN 0.03f
#define OP_TRANSPORT_RECORDING_PULSE_MAX 0.35f
/* "-"/"+" LEDs as a two-state start/stop indicator in sequencer mode. */
#define OP_TRANSPORT_LED_LEVEL 0.8f

/* Menu standard: the selected/active item is bright pulsing white;
 * available items a readable dim color; unavailable items off. Same shape
 * as Settings (expression_control.c), redefined per file. */
#define OP_MENU_SELECTED_PULSE_PERIOD_MS 900.0f
#define OP_MENU_SELECTED_PULSE_MIN 0.5f
#define OP_MENU_SELECTED_PULSE_MAX 1.0f
#define OP_MODE_PI 3.14159265358979323846f
/* Scale picker's "available" level (magenta). Raised from 0.35. */
#define OP_SCALE_AVAILABLE_LEVEL 0.5f

static float menu_selected_pulse_level(uint32_t now_ms) {
    float phase = (float)now_ms / OP_MENU_SELECTED_PULSE_PERIOD_MS;
    float raw = 0.5f + 0.5f * sinf(2.0f * OP_MODE_PI * phase);
    return OP_MENU_SELECTED_PULSE_MIN + (OP_MENU_SELECTED_PULSE_MAX - OP_MENU_SELECTED_PULSE_MIN) * raw;
}

/* Background-activity pulse, one period per beat; also the diamond LED. */
#define OP_BACKGROUND_PULSE_MIN 0.0f
#define OP_BACKGROUND_PULSE_MAX 1.0f

static float background_pattern_pulse_level(uint32_t now_ms) {
    float phase = (float)now_ms / tiles_midi_clock_get_ms_per_beat();
    float raw = 0.5f + 0.5f * sinf(2.0f * OP_MODE_PI * phase);
    return OP_BACKGROUND_PULSE_MIN + (OP_BACKGROUND_PULSE_MAX - OP_BACKGROUND_PULSE_MIN) * raw;
}

/* Menus select on a real press, more than half
 * travel (900 is roughly full scale on this hardware), not on touch. */
#define OP_MENU_SELECT_DEPTH_THRESHOLD 450.0f
/* Menu haptics use the self-ending touch pulse: trigger_kick()'s sustain
 * left pads buzzing. Only notes and sequencer steps use kick(). */

/* ---- Tap tempo (circle) + beat flash ------------------------------------
 * The flash follows the shared pulse count: external clock or tap tempo. */
#define OP_BEAT_FLASH_DURATION_MS 100u
#define OP_BEAT_FLASH_LEVEL 1.0f
/* 24 pulses per quarter note (MIDI spec): one flash per beat. */
#define OP_CLOCK_PULSES_PER_BEAT 24u

/* Survives a watchdog reset with the lane state: mode, playing lanes and
 * patterns. Live's transport isn't kept; the next diamond click resyncs.
 * No initializer on purpose: tiles_op_mode_init() sets defaults. */
static tiles_op_mode_t __uninitialized_ram(s_active_mode);
static bool s_menu_visible;
/* A mode was picked (press past the threshold) but the pad isn't released
 * yet. Leaving the menu and switching mode both wait for every pad to
 * lift, so the picking pad can't start a note in the new mode. */
static bool s_menu_pending;
static tiles_op_mode_t s_menu_pending_mode;
/* Drum mode's Volca routing (drum_seq.h): on in Volca mode. Kept across a
 * crash like s_active_mode; the pending pick carries it until release. */
static bool __uninitialized_ram(s_volca_mode);
static bool s_menu_pending_volca;

/* Triangle's LED sometimes lit after boot (likely a PCA9685 power-on
 * glitch, cause not found): the off write repeats this long. Workaround. */
#define OP_BOOT_RELIGHT_GUARD_MS 1000u
static uint32_t s_boot_relight_guard_until_ms;

static bool s_triangle_was_held;
/* Diamond was also down during this triangle press: part of the game-mode
 * 4-button combo, not a click. Checked on release. */
static bool s_triangle_press_had_conflict;
/* Circle was also held during this triangle press (shift: the scales).
 * Sticky once seen, since the two rarely release in the same tick. */
static bool s_triangle_press_was_shift;

static bool s_menu_prev_pad_touched[TILES_NUM_PADS];

static bool s_diamond_was_held;
static bool s_diamond_press_had_conflict; /* same as s_triangle_press_had_conflict, for diamond */

/* ---- Diamond: Ableton transport ---------------------------------------
 * Times the 2 s record hold. s_transport_* is our belief about Live's
 * transport (MIDI can't query it). */
static uint32_t s_diamond_press_start_ms;
static bool s_diamond_record_armed;
static bool s_transport_playing;
static bool s_transport_recording;
/* Circle was also held during this diamond press. In the sequencer:
 * circle+diamond = capture, diamond alone = pattern bank. Sticky, like
 * s_triangle_press_was_shift. */
static bool s_diamond_press_was_shift;

/* Tap presses register on the PRESS edge (timing matters), so
 * handle_circle_tap() checks the other combo buttons at that moment
 * instead of latching a conflict flag. */
static bool s_circle_was_held;
/* Beat flash state, computed every scan, drawn by render_sequencer(). */
static uint32_t s_last_beat_index = 0xFFFFFFFFu;
static uint32_t s_beat_flash_start_ms;

/* ---- Sequencer state ------------------------------------------------- */

/* 6 clocks per step = one sixteenth note (24 per quarter / 4). */
#define OP_SEQ_CLOCKS_PER_STEP 6u
/* Clock-triggered notes have no strike, so a fixed, unaccented velocity. */
#define OP_SEQ_VELOCITY 100u

#define OP_SEQ_DIM_RED_LEVEL 0.3f
/* Playhead on an UNARMED step: dim white, so the current step always
 * shows. */
#define OP_SEQ_CURSOR_LEVEL 0.15f
/* Playhead on an ARMED step: blue, whether or not it sounds this pass
 * (probability can skip it), so it never looks like an empty step. */
#define OP_SEQ_CURSOR_ARMED_R 0.0f
#define OP_SEQ_CURSOR_ARMED_G 0.3f
#define OP_SEQ_CURSOR_ARMED_B 1.0f

/* ---- Pattern bank: 4 lanes x 6 alternatives --------------------------------
 * All lanes play at once, each on its own channel; picking an alternative
 * swaps only that lane's pattern. */
#define OP_SEQ_MIN_LENGTH 1u
#define OP_SEQ_MAX_LENGTH OP_SEQ_NUM_STEPS
/* Magenta flash on the pads showing the new length after circle + "-"/"+". */
#define OP_SEQ_LENGTH_FLASH_DURATION_MS 400u

/* The pattern itself and its autosave form: services/seq_pattern.h. The
 * pattern bank's one-sector store below keeps its own packed layout
 * (tiles_pattern_flash_t). */
_Static_assert(OP_SEQ_NUM_STEPS == TILES_NUM_PADS, "one step per pad");

/* [lane][alternative], in the effects' memory (tiles_fx_memory_take(),
 * from tiles_op_mode_init()): standalone has no sequencer. */
static op_seq_pattern_t (*s_seq_pattern)[OP_SEQ_ALTS_PER_LANE];
/* Saved to flash; not the same as having content. */
static bool s_pattern_slot_saved[OP_SEQ_NUM_LANES][OP_SEQ_ALTS_PER_LANE];
/* Which alternative (0..5) each lane is PLAYING, independent of which lane
 * is being viewed (s_seq_edit_lane). */
/* Survives a crash reboot (see s_active_mode). */
static uint8_t __uninitialized_ram(s_seq_active_alt)[OP_SEQ_NUM_LANES];
/* Which lane the step view shows and edits; the others keep playing.
 * active_pattern() resolves through this. */
static uint8_t s_seq_edit_lane;
/* One fixed channel per lane (services/midi_channels.h,
 * TILES_MIDI_CH_SEQ_LANE_0.._3), never shared. */
static uint8_t s_seq_lane_channel[OP_SEQ_NUM_LANES];
/* See OP_SEQ_LENGTH_FLASH_DURATION_MS. 0 at boot can flash for at most one
 * frame. */
static uint32_t s_seq_length_flash_ms;

/* ---- Per-lane playback state ---------------------------------------------
 * Indexed by lane. s_seq_edit_lane is only about what is shown; see
 * active_pattern() vs. pattern_for_lane(). */
/* Per-lane run gate inside seq_advance_clock(); midi_clock runs while any
 * lane does. Only the tempo is global. */
/* Survives a crash reboot (see s_active_mode). tiles_op_mode_init() also
 * restarts the clock for restored running lanes. */
static bool __uninitialized_ram(s_seq_lane_running)[OP_SEQ_NUM_LANES];
static uint8_t s_seq_current_step[OP_SEQ_NUM_LANES]; /* 0..23 */
/* A lane started a step since the last autosave (its moment to save). */
static bool s_seq_step_entered;
static bool s_seq_note_sounding[OP_SEQ_NUM_LANES];
static uint8_t s_seq_sounding_pad[OP_SEQ_NUM_LANES]; /* 1..24, valid iff s_seq_note_sounding[lane] */
static uint8_t s_seq_sounding_channel[OP_SEQ_NUM_LANES];
/* The step's fired notes, [0..s_seq_sounding_note_count[lane]-1]. */
static uint8_t s_seq_sounding_notes[OP_SEQ_NUM_LANES][OP_SEQ_MAX_NOTES_PER_STEP];
static uint8_t s_seq_sounding_note_count[OP_SEQ_NUM_LANES];
/* This lane's note kicked a haptic (only the viewed lane does). Captured at
 * fire time, so ending the note undoes exactly what starting it did. */
static bool s_seq_sounding_haptics[OP_SEQ_NUM_LANES];
static uint32_t s_seq_step_started_at_pulse[OP_SEQ_NUM_LANES];
static bool s_seq_prev_pad_touched[TILES_NUM_PADS];
/* Quantized (re)start: a manual start waits for the next beat.
 * s_seq_pending_restart: restart from step 0, or resume where it stopped. */
static bool s_seq_pending_start[OP_SEQ_NUM_LANES];
static bool s_seq_pending_restart[OP_SEQ_NUM_LANES];

/* Ratchet state for the CURRENT step, reset on each new step:
 * s_seq_ratchet_remaining counts extra hits still owed after the first. */
static uint8_t s_seq_ratchet_remaining[OP_SEQ_NUM_LANES];
static uint32_t s_seq_ratchet_interval_pulses[OP_SEQ_NUM_LANES];
static uint32_t s_seq_next_ratchet_pulse[OP_SEQ_NUM_LANES];

/* ---- Per-step editing: pitch, ratchet ------------------------------------
 * Hold a step: pitch edit, open until a pad is tapped. Circle, then a step:
 * ratchet, a live dial on depth. Triangle + circle cancels. A tap toggles
 * armed on release, so holding an armed step to edit doesn't disarm it. */
typedef enum {
    OP_SEQ_EDIT_NONE = 0,
    OP_SEQ_EDIT_PITCH,
    OP_SEQ_EDIT_RATCHET,
} op_seq_edit_mode_t;

#define OP_SEQ_PITCH_ASSIGN_HOLD_MS 350u

static uint32_t s_seq_step_touch_started_ms[TILES_NUM_PADS]; /* 0 = not timing a hold */
static op_seq_edit_mode_t s_seq_edit_mode;
static uint8_t s_seq_edit_step;         /* 0..23, valid iff s_seq_edit_mode != OP_SEQ_EDIT_NONE */
static bool s_pitch_edit_prev_pad_touched[TILES_NUM_PADS]; /* only used in OP_SEQ_EDIT_PITCH */
/* Pitch edit sets ONE note (a tapped pad commits it and closes). Two
 * multi-note versions were tried and rejected on hardware. Steps still
 * hold up to 4 notes, for chords recorded by capture. */
/* Below this depth (the tail of a lift) the ratchet dial stops writing, so
 * lifting doesn't drag the value down. First guess. */
#define OP_SEQ_EDIT_RELEASE_GUARD_DEPTH 60u


/* ---- Transport + length ("-"/"+", sequencer only) -------------------------
 * Plain press = transport, on release; circle held first = length -1/+1. */
static bool s_minus_was_held;
static bool s_plus_was_held;
static bool s_minus_used_as_combo;
static bool s_plus_used_as_combo;

/* ---- Chord mode (columns 1-2) -------------------------------------------
 * The 8 chord-strip pads play chords here; columns 3-6 go through
 * expression.c. State is per pad (several can be held). */
/* Chord mode's fixed channel (services/midi_channels.h), outside the live
 * MPE range, so a melody note can never take it. */
#define OP_CHORD_CHANNEL TILES_MIDI_CH_CHORD
static bool s_chord_pad_touched[TILES_NUM_PADS];
static bool s_chord_pad_sounding[TILES_NUM_PADS];

/* ---- Chord voicing: one fixed shape, velocity from strike speed --------
 * Bass + root + fifth + open third + seventh, always; strike speed sets
 * loudness only. Quality follows the scale (note_map). */

/* Bass voice: the root one more octave down, below the chord register. */
#define OP_CHORD_BASS_EXTRA_OCTAVE_SEMITONES 12
/* The seventh is the fifth voice. Captured steps keep 4 notes (the flash
 * format's limit), dropping the seventh. */
#define OP_CHORD_NUM_VOICES 5u /* bass + root + fifth + open third + seventh */

static uint8_t s_chord_pad_notes[TILES_NUM_PADS][OP_CHORD_NUM_VOICES];
/* Velocity of this pad's last strike, so capture records the dynamics
 * actually played. Set only in chord_pad_strike(). */
static uint8_t s_chord_pad_last_velocity[TILES_NUM_PADS];
/* Strike tracking per chord pad (touch start, peak depth), enough to feed
 * the melodic velocity curve; see handle_chord_pad_taps(). */
static uint32_t s_chord_pad_touch_start_ms[TILES_NUM_PADS];
static float s_chord_pad_peak_depth[TILES_NUM_PADS];
static bool s_chord_pad_awaiting_strike[TILES_NUM_PADS];
/* The strike's follow-through (strike_settle.h), as on melodic pads. */
static bool s_chord_pad_crossed[TILES_NUM_PADS];
static uint32_t s_chord_pad_crossed_ms[TILES_NUM_PADS];
static uint32_t s_chord_pad_sample_ms[TILES_NUM_PADS];
static tiles_strike_settle_t s_chord_pad_settle[TILES_NUM_PADS];

static uint8_t clamp_midi_note(int note) {
    if (note < 0) {
        return 0u;
    }
    if (note > 127) {
        return 127u;
    }
    return (uint8_t)note;
}

/* The fixed 5-voice shape. */
static void build_chord_voicing(const uint8_t raw[TILES_NOTE_MAP_CHORD_NUM_NOTES],
                                 uint8_t out_notes[OP_CHORD_NUM_VOICES]) {
    uint8_t root = raw[0];
    uint8_t third = raw[1];
    uint8_t fifth = raw[2];
    uint8_t seventh = raw[3];

    uint8_t bass = clamp_midi_note((int)root - OP_CHORD_BASS_EXTRA_OCTAVE_SEMITONES);
    uint8_t open_third = clamp_midi_note((int)third + 12);

    out_notes[0] = bass;
    out_notes[1] = root;
    out_notes[2] = fifth;
    out_notes[3] = open_third;
    out_notes[4] = seventh;
}

static void chord_pad_note_off(uint8_t pad) {
    if (!s_chord_pad_sounding[pad - 1u]) {
        return;
    }
    for (uint8_t i = 0; i < OP_CHORD_NUM_VOICES; i++) {
        tiles_midi_note_off(OP_CHORD_CHANNEL, s_chord_pad_notes[pad - 1u][i], 0u); /* chord ends on touch release: release velocity 0 */
        tiles_cv_gate_note_off(s_chord_pad_notes[pad - 1u][i]);
    }
    tiles_haptics_stop(pad);
    tiles_fx_release(pad, to_ms_since_boot(get_absolute_time()));
    s_chord_pad_sounding[pad - 1u] = false;
}

/* Strikes `pad` at `velocity` once a strike has been measured. */
/* Chord-strip aftertouch, as in Prism: channel pressure from the deepest
 * held pad, scaled by Feel's pressure; each pad's buzz follows its press. */
static uint8_t s_chord_last_pressure;

/* Over 127: past a full press (midi_out.h). */
static uint8_t chord_pressure_from(uint32_t depth) {
    uint32_t full = tiles_expression_get_aftertouch_sensitivity();
    if (full == 0u) {
        return 0u;
    }
    uint32_t scaled = depth * 127u / full;
    return (uint8_t)(scaled > 254u ? 254u : scaled);
}

static bool any_chord_pad_sounding(void) {
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        if (s_chord_pad_sounding[i]) {
            return true;
        }
    }
    return false;
}

static void chord_pads_pressure(void) {
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    uint8_t pressure = 0u;
    uint8_t out = 0u;
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        if (!s_chord_pad_sounding[pad - 1u]) {
            continue;
        }
        uint32_t depth = tiles_hall_get_depth(pad);
        uint8_t own = chord_pressure_from(depth);
        uint8_t own_out = chord_pressure_from((uint32_t)tiles_expression_pressure_depth(pad, (float)depth, now_ms));
        tiles_haptics_set_sustain_level(pad, own);
        pressure = own > pressure ? own : pressure;
        out = own_out > out ? own_out : out;
    }
    s_chord_last_pressure = pressure;
    tiles_midi_send_pressure(OP_CHORD_CHANNEL, pressure, out);
}

static void chord_pad_strike(uint8_t pad, uint8_t velocity) {
    chord_pad_note_off(pad);
    if (!any_chord_pad_sounding() && s_chord_last_pressure != 0u) {
        s_chord_last_pressure = 0u;
        tiles_midi_send_channel_pressure(OP_CHORD_CHANNEL, 0u);
    }
    uint8_t raw[TILES_NOTE_MAP_CHORD_NUM_NOTES];
    tiles_note_map_get_chord_notes(pad, raw);
    build_chord_voicing(raw, s_chord_pad_notes[pad - 1u]);
    s_chord_pad_last_velocity[pad - 1u] = velocity;
    tiles_midi_out_batch_begin(); /* the whole chord in one USB transfer */
    for (uint8_t i = 0; i < OP_CHORD_NUM_VOICES; i++) {
        tiles_midi_note_on(OP_CHORD_CHANNEL, s_chord_pad_notes[pad - 1u][i], velocity);
        tiles_cv_gate_note_on(s_chord_pad_notes[pad - 1u][i], velocity);
    }
    tiles_midi_out_batch_end();
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    tiles_expression_pressure_start(pad, now_ms);
    tiles_fx_hit(pad, velocity, now_ms);
    tiles_haptics_trigger_note(pad, velocity, OP_CHORD_CHANNEL, s_chord_pad_notes[pad - 1u][0]);
    s_chord_pad_sounding[pad - 1u] = true;
}

/* Releases every sounding chord pad and clears in-flight strikes. Called
 * when chord mode stops being the active mode. */
static void chord_end_all_notes(void) {
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        chord_pad_note_off(pad);
        s_chord_pad_awaiting_strike[pad - 1u] = false;
    }
}

/* Strike detection as on melodic pads, waiting for the follow-through so
 * velocity sees the full depth (at the crossing, chords came out soft). */
static void chord_pad_commit(uint8_t pad) {
    uint8_t i = (uint8_t)(pad - 1u);
    uint8_t velocity = tiles_expression_velocity_from_strike(s_chord_pad_crossed_ms[i] - s_chord_pad_touch_start_ms[i],
                                                             s_chord_pad_peak_depth[i]);
    chord_pad_strike(pad, velocity);
    s_chord_pad_awaiting_strike[i] = false;
}

static void handle_chord_pad_taps(uint32_t now_ms) {
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        if (!tiles_note_map_is_chord_region_pad(pad)) {
            continue;
        }
        uint8_t i = (uint8_t)(pad - 1u);
        bool touched = tiles_touch_is_held(pad);
        float depth = (float)tiles_hall_get_depth(pad);
        uint32_t sample_ms = tiles_hall_get_sample(pad).sample_time_ms;
        if (touched && !s_chord_pad_touched[i]) {
            s_chord_pad_touch_start_ms[i] = now_ms;
            s_chord_pad_peak_depth[i] = depth;
            s_chord_pad_awaiting_strike[i] = true;
            s_chord_pad_crossed[i] = depth >= TILES_EXPRESSION_MIN_STRIKE_DEPTH_DELTA;
            s_chord_pad_crossed_ms[i] = now_ms;
            s_chord_pad_sample_ms[i] = sample_ms;
            if (s_chord_pad_crossed[i]) {
                tiles_strike_settle_begin(&s_chord_pad_settle[i], depth, now_ms);
            }
        } else if (touched && s_chord_pad_awaiting_strike[i]) {
            if (depth > s_chord_pad_peak_depth[i]) {
                s_chord_pad_peak_depth[i] = depth;
            }
            if (!s_chord_pad_crossed[i] && s_chord_pad_peak_depth[i] >= TILES_EXPRESSION_MIN_STRIKE_DEPTH_DELTA) {
                s_chord_pad_crossed[i] = true;
                s_chord_pad_crossed_ms[i] = now_ms;
                tiles_strike_settle_begin(&s_chord_pad_settle[i], s_chord_pad_peak_depth[i], now_ms);
            } else if (s_chord_pad_crossed[i] && sample_ms != s_chord_pad_sample_ms[i]) {
                tiles_strike_settle_sample(&s_chord_pad_settle[i], depth, sample_ms);
            }
            s_chord_pad_sample_ms[i] = sample_ms;
            if (s_chord_pad_crossed[i] && tiles_strike_settle_ready(&s_chord_pad_settle[i], s_chord_pad_peak_depth[i],
                                                                     TILES_EXPRESSION_FULL_STRIKE_DEPTH, now_ms)) {
                chord_pad_commit(pad);
            }
        } else if (!touched && s_chord_pad_touched[i]) {
            if (s_chord_pad_awaiting_strike[i] && s_chord_pad_crossed[i]) {
                chord_pad_commit(pad); /* a quick tap: what it reached */
            }
            chord_pad_note_off(pad);
            s_chord_pad_awaiting_strike[i] = false;
        }
        s_chord_pad_touched[i] = touched;
    }
}

/* While another feature has the pads (Settings, transpose): chords
 * keep sounding until their pad lifts; no new ones (a strike in progress is
 * dropped). */
static void chord_pads_track_releases(void) {
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        if (!tiles_note_map_is_chord_region_pad(pad)) {
            continue;
        }
        uint8_t i = (uint8_t)(pad - 1u);
        bool touched = tiles_touch_is_held(pad);
        if (!touched && s_chord_pad_touched[i]) {
            chord_pad_note_off(pad);
        }
        s_chord_pad_awaiting_strike[i] = false;
        s_chord_pad_touched[i] = touched;
    }
}

static bool other_feature_owns_input(void) {
    return tiles_game_mode_is_active() || tiles_expression_control_owns_pad_grid() ||
           tiles_octave_control_is_transpose_active() || tiles_standby_is_active() || tiles_standby_is_deep_sleep();
}

/* The pattern being VIEWED/edited (step view, edits, pattern bank,
 * capture, length). Playback uses pattern_for_lane() instead, so changing
 * the view never interferes with what each lane plays. */
static op_seq_pattern_t *active_pattern(void) {
    return &s_seq_pattern[s_seq_edit_lane][s_seq_active_alt[s_seq_edit_lane]];
}

/* The pattern a lane is PLAYING (playback engine only). Same as
 * active_pattern() when lane == s_seq_edit_lane. */
static op_seq_pattern_t *pattern_for_lane(uint8_t lane) {
    return &s_seq_pattern[lane][s_seq_active_alt[lane]];
}

/* A 16-step pattern is a 4x4 block; other lengths run pad = step + 1. The
 * only place that decides, so lighting and touches agree. */
static bool seq_uses_4x4_layout(const op_seq_pattern_t *pat) {
    return pat->length == 16u;
}

/* Pad (1..24) showing `step` in `pat`'s layout. */
static uint8_t seq_pad_for_step(const op_seq_pattern_t *pat, uint8_t step) {
    /* step < 16: generic loops walk all 24 steps even in the 4x4 layout, and
     * steps 16-23 would compute row 5, an invalid pad number. */
    if (seq_uses_4x4_layout(pat) && step < 16u) {
        uint8_t row = (uint8_t)(step / 4u);
        uint8_t col = (uint8_t)(step % 4u);
        return board_pad_for_row_col((uint8_t)(row + 1u), (uint8_t)(col + 1u));
    }
    return (uint8_t)(step + 1u);
}

/* Step that `pad` represents in `pat`'s layout. False only in the 4x4
 * layout, for the two dark right-hand columns. Pads beyond the length
 * still map to a step (drawn dark). */
static bool seq_step_for_pad(const op_seq_pattern_t *pat, uint8_t pad, uint8_t *out_step) {
    if (seq_uses_4x4_layout(pat)) {
        uint8_t idx = (uint8_t)(pad - 1u);
        uint8_t row = (uint8_t)(idx / 6u);
        uint8_t col = (uint8_t)(idx % 6u);
        if (col >= 4u) {
            return false;
        }
        *out_step = (uint8_t)(row * 4u + col);
        return true;
    }
    *out_step = (uint8_t)(pad - 1u);
    return true;
}

static void edit_enter(uint8_t step); /* defined below; used for hold detection */
static void edit_enter_ratchet(uint8_t step); /* defined below; used for circle + touch */

/* True if `lane` is what the grid shows (sequencer mode, viewed lane). */
static bool other_feature_owns_input(void);

static bool seq_lane_haptics_visible(uint8_t lane) {
    return s_active_mode == OP_MODE_SEQUENCER && lane == s_seq_edit_lane && !other_feature_owns_input();
}

/* Ends the note using the channel and notes captured at note-on, so it's
 * correct even if the pattern bank switched the lane's pattern meanwhile. */
static void seq_end_current_note(uint8_t lane) {
    if (!s_seq_note_sounding[lane]) {
        return;
    }
    /* One Note-Off per note fired for the step. */
    for (uint8_t i = 0; i < s_seq_sounding_note_count[lane]; i++) {
        part_note_off(s_seq_sounding_channel[lane], s_seq_sounding_notes[lane][i], 0u); /* clock-fired: release velocity 0 */
        tiles_cv_gate_note_off(s_seq_sounding_notes[lane][i]);
    }
    /* Stop the haptic only if this note started one. One kick/stop per step,
     * even for a chord. */
    if (s_seq_sounding_haptics[lane]) {
        tiles_haptics_stop(s_seq_sounding_pad[lane]);
    }
    s_seq_note_sounding[lane] = false;
    s_seq_sounding_note_count[lane] = 0u;
}

/* Fires one hit of `step` on `lane`: the first hit (seq_enter_step()) and
 * any ratchet hits (seq_advance_clock()) share it. Probability and the
 * current step are seq_enter_step()'s job. */
static void seq_fire_note(uint8_t lane, uint8_t step) {
    seq_end_current_note(lane);
    op_seq_pattern_t *pat = pattern_for_lane(lane);
    /* This lane's own layout, for the haptic pad (only felt for the viewed
     * lane) and for the fallback pitch of a step with no stored note. */
    uint8_t pad = seq_pad_for_step(pat, step);
    /* Quantized to the current scale as it plays; storage never changes. A
     * step with no stored note resolves from its pad. */
    uint8_t channel = s_seq_lane_channel[lane];
    /* Fire every note stored for the step (count clamped against corrupt
     * flash data); otherwise one live-resolved note. */
    uint8_t count;
    if (pat->step_pitch_override[step]) {
        count = pat->step_note_count[step];
        if (count > OP_SEQ_MAX_NOTES_PER_STEP) {
            count = OP_SEQ_MAX_NOTES_PER_STEP;
        }
        for (uint8_t i = 0; i < count; i++) {
            uint8_t note = tiles_note_map_quantize_to_scale(pat->step_notes[step][i]);
            part_note_on(channel, note, OP_SEQ_VELOCITY);
            tiles_cv_gate_note_on(note, OP_SEQ_VELOCITY);
            s_seq_sounding_notes[lane][i] = note;
        }
    } else {
        uint8_t note = tiles_note_map_get_note(pad);
        part_note_on(channel, note, OP_SEQ_VELOCITY);
        tiles_cv_gate_note_on(note, OP_SEQ_VELOCITY);
        s_seq_sounding_notes[lane][0] = note;
        count = 1u;
    }
    /* Haptics only for the lane on screen; the MIDI always plays. One kick
     * per step. */
    s_seq_sounding_haptics[lane] = seq_lane_haptics_visible(lane);
    if (s_seq_sounding_haptics[lane]) {
        tiles_haptics_trigger_kick(pad, OP_SEQ_VELOCITY);
        tiles_fx_playback_hit(pad, OP_SEQ_VELOCITY, to_ms_since_boot(get_absolute_time()));
    }
    s_seq_note_sounding[lane] = true;
    s_seq_sounding_pad[lane] = pad;
    s_seq_sounding_channel[lane] = channel;
    s_seq_sounding_note_count[lane] = count;
}

/* Rolls the step's probability once per occurrence; if it fires, arms its
 * ratchet hits. */
static void seq_enter_step(uint8_t lane, uint8_t step) {
    s_seq_step_entered = true; /* the autosave's moment while playing */
    seq_end_current_note(lane);
    s_seq_current_step[lane] = step;
    s_seq_ratchet_remaining[lane] = 0u;
    op_seq_pattern_t *pat = pattern_for_lane(lane);
    if (!pat->step_armed[step]) {
        return;
    }
    if (pat->probability_enabled && (uint32_t)(rand() % 100) >= pat->step_probability_percent[step]) {
        /* Skipped this time: the cursor moves, nothing sounds. */
        return;
    }
    uint8_t ratchet_total = pat->step_ratchet_count[step];
    if (ratchet_total < 1u) {
        ratchet_total = 1u;
    }
    seq_fire_note(lane, step);
    if (ratchet_total > 1u) {
        s_seq_ratchet_remaining[lane] = (uint8_t)(ratchet_total - 1u);
        s_seq_ratchet_interval_pulses[lane] = OP_SEQ_CLOCKS_PER_STEP / ratchet_total;
        if (s_seq_ratchet_interval_pulses[lane] < 1u) {
            s_seq_ratchet_interval_pulses[lane] = 1u;
        }
        s_seq_next_ratchet_pulse[lane] = s_seq_step_started_at_pulse[lane] + s_seq_ratchet_interval_pulses[lane];
    }
}

/* A clock Start: the step the lane would be on had it played from the
 * song's top (step 1 on a Start's downbeat; further in after a DAW's
 * Song Position Pointer). */
static void seq_reset(uint8_t lane, tiles_midi_clock_state_t clock) {
    uint8_t length = pattern_for_lane(lane)->length;
    if (length < 1u) {
        length = 1u;
    }
    s_seq_step_started_at_pulse[lane] = clock.pulse_count - clock.song_pulse % OP_SEQ_CLOCKS_PER_STEP;
    s_seq_pending_start[lane] = false;
    seq_enter_step(lane, (uint8_t)((clock.song_pulse / OP_SEQ_CLOCKS_PER_STEP) % length));
}

/* Called on (re)entering sequencer mode. Never clears patterns (only boot
 * does). Arms a quantized start so entering mid-phrase lands on the beat. */
static void seq_start(void) {
    /* The sequencer keeps running in the background, so only reset the viewed
     * lane's transport if that lane is stopped; otherwise just glancing back
     * at the sequencer would restart it. */
    if (!s_seq_lane_running[s_seq_edit_lane]) {
        s_seq_current_step[s_seq_edit_lane] = 0u;
        s_seq_note_sounding[s_seq_edit_lane] = false;
        s_seq_step_started_at_pulse[s_seq_edit_lane] = 0u;
        s_seq_pending_start[s_seq_edit_lane] = true;
        s_seq_pending_restart[s_seq_edit_lane] = true; /* fresh entry starts from step 0 */
    }
    s_seq_edit_mode = OP_SEQ_EDIT_NONE;
    /* seq_pad_for_step(), not i + 1 (these arrays are step-indexed). */
    op_seq_pattern_t *layout_pat = active_pattern();
    for (uint8_t step = 0; step < OP_SEQ_NUM_STEPS; step++) {
        s_seq_prev_pad_touched[step] = tiles_touch_is_touched(seq_pad_for_step(layout_pat, step));
        s_seq_step_touch_started_ms[step] = 0u;
    }
}

/* Tap = toggle armed (on release); hold past OP_SEQ_PITCH_ASSIGN_HOLD_MS
 * = per-step edit; touch with circle already held = ratchet edit. */
static void seq_handle_step_taps(uint32_t now_ms) {
    op_seq_pattern_t *pat = active_pattern();
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        uint8_t step;
        /* In the 4x4 layout the two right-hand columns aren't steps: skip them. */
        if (!seq_step_for_pad(pat, pad, &step)) {
            continue;
        }
        bool touched = tiles_touch_is_touched(pad);
        bool was_touched = s_seq_prev_pad_touched[step];
        if (touched && !was_touched) {
            if (tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID)) {
                edit_enter_ratchet(step);
                return; /* grid ownership changed under this loop: stop */
            }
            s_seq_step_touch_started_ms[step] = now_ms;
        } else if (touched) {
            if (s_seq_step_touch_started_ms[step] != 0u &&
                (now_ms - s_seq_step_touch_started_ms[step]) >= OP_SEQ_PITCH_ASSIGN_HOLD_MS) {
                edit_enter(step);
                return; /* grid ownership changed under this loop: stop */
            }
        } else {
            /* Released: a real tap commits the arm toggle here, not on press. A
             * started time of 0 means this loop never tracked the touch (e.g. the pad
             * that just committed a pitch edit), so it doesn't toggle anything. */
            if (s_seq_step_touch_started_ms[step] != 0u) {
                pat->step_armed[step] = !pat->step_armed[step];
                /* Only give a step a note the first time it's ever armed. A step toggled
                 * off and back on keeps the pitch it had (hold the step to change it). */
                if (pat->step_armed[step] && !pat->step_pitch_override[step]) {
                    /* Freeze the note at arm time (pitch override on), so later octave or
                     * key changes elsewhere don't move programmed steps. Playback still fits
                     * it to the current scale (seq_fire_note()). */
                    /* One note: a tap is a toggle; chords come from capture. */
                    pat->step_notes[step][0] = tiles_note_map_get_note(pad);
                    pat->step_note_count[step] = 1u;
                    pat->step_pitch_override[step] = true;
                }
            }
            s_seq_step_touch_started_ms[step] = 0u;
        }
        s_seq_prev_pad_touched[step] = touched;
    }
}

/* Phase lock (op_mode.h, setting seq.lock). */
static bool s_seq_lock;

/* Takes a clock snapshot (reading the state clears start_edge), shared by
 * every lane in a pass. */
static void seq_advance_clock(uint8_t lane, tiles_midi_clock_state_t clock) {
    /* Stopped lanes first, before start_edge: a stopped lane must not fire
     * step 0 because another lane (or an external Start) started. Starting it
     * later with "+" arms its pending start. */
    if (!s_seq_lane_running[lane]) {
        seq_end_current_note(lane);
        return;
    }

    if (clock.start_edge) {
        seq_reset(lane, clock);
        return;
    }

    if (!clock.running) {
        /* The shared tempo stopped (e.g. external Stop): silence this lane but
         * keep its running flag, so it resumes with the tempo, like a slaved
         * hardware sequencer remembering which tracks were on. */
        seq_end_current_note(lane);
        return;
    }

    if (s_seq_pending_start[lane] && s_seq_lock) {
        /* Locked: on the next step boundary (or just past it), on the step it
         * would be on had it played from the song's top. */
        uint32_t phase = clock.song_pulse % OP_SEQ_CLOCKS_PER_STEP;
        if (phase > 1u) {
            return;
        }
        uint8_t length = pattern_for_lane(lane)->length;
        s_seq_pending_start[lane] = false;
        s_seq_step_started_at_pulse[lane] = clock.pulse_count - phase;
        seq_enter_step(lane, (uint8_t)((clock.song_pulse / OP_SEQ_CLOCKS_PER_STEP) % (length < 1u ? 1u : length)));
        return;
    }

    if (s_seq_pending_start[lane]) {
        /* A pending start snaps to the nearest beat: in the first half, start now
         * on the grid of the beat just passed; past halfway, wait for the next. */
        uint32_t phase_in_beat = clock.pulse_count % OP_CLOCK_PULSES_PER_BEAT;
        if (phase_in_beat * 2u >= OP_CLOCK_PULSES_PER_BEAT) {
            return;
        }
        s_seq_pending_start[lane] = false;
        uint32_t steps_in = phase_in_beat / OP_SEQ_CLOCKS_PER_STEP;
        uint8_t first = s_seq_pending_restart[lane] ? 0u : s_seq_current_step[lane];
        uint8_t length = pattern_for_lane(lane)->length;
        s_seq_step_started_at_pulse[lane] = clock.pulse_count - phase_in_beat + steps_in * OP_SEQ_CLOCKS_PER_STEP;
        seq_enter_step(lane, (uint8_t)((first + steps_in) % length));
        return;
    }

    /* Fire ratchet hits due within the current step BEFORE the step-boundary
     * check, so a hit at the edge isn't skipped. Bounded loop. */
    uint32_t ratchet_guard = 0u;
    while (s_seq_ratchet_remaining[lane] > 0u && clock.pulse_count >= s_seq_next_ratchet_pulse[lane] &&
           ratchet_guard < OP_SEQ_MAX_RATCHET) {
        seq_fire_note(lane, s_seq_current_step[lane]);
        s_seq_ratchet_remaining[lane]--;
        s_seq_next_ratchet_pulse[lane] += s_seq_ratchet_interval_pulses[lane];
        ratchet_guard++;
    }

    uint32_t elapsed = clock.pulse_count - s_seq_step_started_at_pulse[lane];
    if (elapsed < OP_SEQ_CLOCKS_PER_STEP) {
        return;
    }
    /* Handles several steps' worth of pulses between scans. */
    uint32_t steps_to_advance = elapsed / OP_SEQ_CLOCKS_PER_STEP;
    s_seq_step_started_at_pulse[lane] += steps_to_advance * OP_SEQ_CLOCKS_PER_STEP;
    uint8_t length = pattern_for_lane(lane)->length;
    uint8_t new_step = (uint8_t)((s_seq_current_step[lane] + steps_to_advance) % length);
    if (s_seq_lock) {
        /* The song's step, so a length or pattern change can't shift it. */
        uint32_t song_step =
            (s_seq_step_started_at_pulse[lane] - (clock.pulse_count - clock.song_pulse)) / OP_SEQ_CLOCKS_PER_STEP;
        new_step = (uint8_t)(song_step % length);
    }
    seq_enter_step(lane, new_step);
}

static void render_sequencer(float beat_flash_level, bool transport_running) {
    op_seq_pattern_t *pat = active_pattern();
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    bool length_flashing = (now_ms - s_seq_length_flash_ms) < OP_SEQ_LENGTH_FLASH_DURATION_MS;
    for (uint8_t row = TILES_GRID_MIN_ROW + 1u; row <= TILES_GRID_MAX_ROW; row++) {
        for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
            uint8_t pad = board_pad_for_row_col(row, col);
            uint8_t step;
            /* 4x4 layout: the two right-hand columns are dark, not steps. */
            if (!seq_step_for_pad(pat, pad, &step)) {
                tiles_lighting_set_standby_pad_rgb(pad, 0.0f, 0.0f, 0.0f);
                continue;
            }
            bool is_current = (step == s_seq_current_step[s_seq_edit_lane]);
            if (length_flashing) {
                /* Length-change flash replaces the normal step colors briefly. */
                if (step < pat->length) {
                    tiles_lighting_set_standby_pad_rgb(pad, OP_MENU_MELODIC_R, OP_MENU_MELODIC_G, OP_MENU_MELODIC_B);
                } else {
                    tiles_lighting_set_standby_pad_rgb(pad, 0.0f, 0.0f, 0.0f);
                }
                continue;
            }
            if (step >= pat->length) {
                /* Outside the loop length: off. */
                tiles_lighting_set_standby_pad_rgb(pad, 0.0f, 0.0f, 0.0f);
            } else if (is_current && pat->step_armed[step]) {
                /* Playhead on an armed step: blue, sounding or not (see
                 * OP_SEQ_CURSOR_ARMED_*). */
                tiles_lighting_set_standby_pad_rgb(pad, OP_SEQ_CURSOR_ARMED_R, OP_SEQ_CURSOR_ARMED_G, OP_SEQ_CURSOR_ARMED_B);
            } else if (is_current) {
                /* Playhead on an unarmed step (or paused / waiting to start): dim white. */
                tiles_lighting_set_standby_pad_rgb(pad, OP_SEQ_CURSOR_LEVEL, OP_SEQ_CURSOR_LEVEL, OP_SEQ_CURSOR_LEVEL);
            } else if (!pat->step_armed[step]) {
                tiles_lighting_set_standby_pad_rgb(pad, 0.0f, 0.0f, 0.0f); /* empty: dark */
            } else {
                /* Armed steps are the mode's scarlet, dim, tinted toward amber if
                 * probability may skip them (only while probability_enabled) and toward
                 * blue if they ratchet. */
                float green = OP_MENU_SEQUENCER_G * OP_SEQ_DIM_RED_LEVEL;
                float blue = OP_MENU_SEQUENCER_B * OP_SEQ_DIM_RED_LEVEL;
                if (pat->probability_enabled && pat->step_probability_percent[step] < 100u) {
                    green += OP_SEQ_DIM_RED_LEVEL * (float)(100u - pat->step_probability_percent[step]) / 100.0f;
                }
                if (pat->step_ratchet_count[step] > 1u) {
                    blue += OP_SEQ_DIM_RED_LEVEL * (float)(pat->step_ratchet_count[step] - 1u) / (float)(OP_SEQ_MAX_RATCHET - 1u);
                }
                tiles_lighting_set_standby_pad_rgb(pad, OP_MENU_SEQUENCER_R * OP_SEQ_DIM_RED_LEVEL, green, blue);
            }
        }
    }
    for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
        float level = 0.0f;
        if (col == TILES_TRIANGLE_BUTTON_COL) {
            continue; /* render_triangle()'s */
        }
        if (col == TILES_CIRCLE_BUTTON_COL) {
            /* circle flashes on the beat */
            level = beat_flash_level;
        } else if (col == TILES_MINUS_BUTTON_COL || col == TILES_PLUS_BUTTON_COL) {
            /* "+": solid while the lane plays, pulsing while only the clock runs. "-"
             * (stopped): solid at step 0, pulsing when paused mid-pattern. */
            bool lane_running = s_seq_lane_running[s_seq_edit_lane];
            if (col == TILES_MINUS_BUTTON_COL) {
                if (!lane_running) {
                    if (s_seq_current_step[s_seq_edit_lane] == 0u) {
                        level = OP_TRANSPORT_LED_LEVEL;
                    } else {
                        float phase = (float)now_ms / OP_TRANSPORT_RECORDING_PULSE_PERIOD_MS;
                        float raw = 0.5f + 0.5f * sinf(2.0f * OP_MODE_PI * phase);
                        level = OP_TRANSPORT_RECORDING_PULSE_MIN +
                                (OP_TRANSPORT_RECORDING_PULSE_MAX - OP_TRANSPORT_RECORDING_PULSE_MIN) * raw;
                    }
                }
            } else {
                if (transport_running && lane_running) {
                    level = OP_TRANSPORT_LED_LEVEL;
                } else if (transport_running && !lane_running) {
                    level = background_pattern_pulse_level(now_ms);
                }
            }
        }
        tiles_buttons_set_standby_led(board_button_for_col(col), level);
    }
    mode_underglow();
}

/* ---- Per-step editing ------------------------------------------------------
 * Opening an edit silences the lane's note; playback keeps advancing. */
static void edit_enter(uint8_t step) {
    seq_end_current_note(s_seq_edit_lane);
    s_seq_edit_mode = OP_SEQ_EDIT_PITCH;
    s_seq_edit_step = step;
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        s_pitch_edit_prev_pad_touched[i] = tiles_touch_is_touched((uint8_t)(i + 1u));
    }
}

/* Ratchet's own entry (circle held, then touch the step): no hold wait. */
static void edit_enter_ratchet(uint8_t step) {
    seq_end_current_note(s_seq_edit_lane);
    s_seq_edit_mode = OP_SEQ_EDIT_RATCHET;
    s_seq_edit_step = step;
}

static void edit_exit(void) {
    s_seq_edit_mode = OP_SEQ_EDIT_NONE;
    /* Resync step-tap tracking so a pad still touched when the edit closes
     * isn't read as a new tap. The arrays are indexed by STEP, hence
     * seq_pad_for_step() (correct in the 4x4 layout too). */
    op_seq_pattern_t *layout_pat = active_pattern();
    for (uint8_t step = 0; step < OP_SEQ_NUM_STEPS; step++) {
        s_seq_prev_pad_touched[step] = tiles_touch_is_touched(seq_pad_for_step(layout_pat, step));
        s_seq_step_touch_started_ms[step] = 0u;
    }
}

static uint8_t ratchet_count_from_depth(uint16_t depth) {
    float fraction = (float)depth / 900.0f;
    if (fraction < 0.0f) {
        fraction = 0.0f;
    }
    if (fraction > 1.0f) {
        fraction = 1.0f;
    }
    uint8_t count = (uint8_t)(1u + (uint32_t)(fraction * (float)(OP_SEQ_MAX_RATCHET - 1u) + 0.5f));
    if (count > OP_SEQ_MAX_RATCHET) {
        count = OP_SEQ_MAX_RATCHET;
    }
    return count;
}

/* Pitch: the first pad touched becomes the step's note and closes the edit.
 * Ratchet: the held pad's depth, kept at release. */
static void handle_edit_mode(uint32_t now_ms) {
    /* The pad the step shows on (seq_pad_for_step(), 4x4-aware), so release
     * is detected on the right sensor. */
    uint8_t edit_pad = seq_pad_for_step(active_pattern(), s_seq_edit_step);
    bool edit_pad_touched = tiles_touch_is_touched(edit_pad);

    if (s_seq_edit_mode == OP_SEQ_EDIT_PITCH) {
        for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
            bool touched = tiles_touch_is_touched(pad);
            bool was_touched = s_pitch_edit_prev_pad_touched[pad - 1u];
            if (touched && !was_touched) {
                /* The first pad touched commits its note as the step's only note. */
                op_seq_pattern_t *pat = active_pattern();
                pat->step_notes[s_seq_edit_step][0] = tiles_note_map_get_note(pad);
                pat->step_note_count[s_seq_edit_step] = 1u;
                pat->step_pitch_override[s_seq_edit_step] = true;
                tiles_haptics_trigger_touch_pulse(pad);
                edit_exit();
                return; /* grid ownership changed under this loop: stop */
            }
            s_pitch_edit_prev_pad_touched[pad - 1u] = touched;
        }
        return;
    }

    if (s_seq_edit_mode == OP_SEQ_EDIT_RATCHET) {
        if (!edit_pad_touched) {
            edit_exit();
            return;
        }
        uint16_t depth = tiles_hall_get_depth(edit_pad);
        if (depth >= OP_SEQ_EDIT_RELEASE_GUARD_DEPTH) {
            active_pattern()->step_ratchet_count[s_seq_edit_step] = ratchet_count_from_depth(depth);
        }
        return;
    }
}

/* The step view's "-"/"+" LED logic (see render_sequencer()), for the
 * edit views; duplicated because render_sequencer() also draws the beat
 * flash in the same loop. */
static void render_transport_toggle_leds(uint32_t now_ms, bool transport_running) {
    for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
        float level = 0.0f;
        if (col == TILES_MINUS_BUTTON_COL) {
            bool lane_running = s_seq_lane_running[s_seq_edit_lane];
            if (!lane_running) {
                if (s_seq_current_step[s_seq_edit_lane] == 0u) {
                    level = OP_TRANSPORT_LED_LEVEL;
                } else {
                    float phase = (float)now_ms / OP_TRANSPORT_RECORDING_PULSE_PERIOD_MS;
                    float raw = 0.5f + 0.5f * sinf(2.0f * OP_MODE_PI * phase);
                    level = OP_TRANSPORT_RECORDING_PULSE_MIN +
                            (OP_TRANSPORT_RECORDING_PULSE_MAX - OP_TRANSPORT_RECORDING_PULSE_MIN) * raw;
                }
            }
        } else if (col == TILES_PLUS_BUTTON_COL) {
            bool lane_running = s_seq_lane_running[s_seq_edit_lane];
            if (transport_running && lane_running) {
                level = OP_TRANSPORT_LED_LEVEL;
            } else if (transport_running && !lane_running) {
                level = background_pattern_pulse_level(now_ms);
            }
        }
        tiles_buttons_set_standby_led(board_button_for_col(col), level);
    }
}

/* Pitch-pick view: melodic idle coloring (root magenta, naturals white,
 * sharps off) so it reads like playing melodic mode; the step's current
 * note(s) pulse white. */
static void render_pitch_edit(uint32_t now_ms, bool transport_running) {
    float pulse = menu_selected_pulse_level(now_ms);
    op_seq_pattern_t *pat = active_pattern();
    /* Highlights every note stored on the step; a step with none previews its
     * live fallback note. */
    uint8_t cluster_count = pat->step_pitch_override[s_seq_edit_step] ? pat->step_note_count[s_seq_edit_step] : 1u;
    uint8_t fallback_note = tiles_note_map_get_note(seq_pad_for_step(pat, s_seq_edit_step));

    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        uint8_t note = tiles_note_map_get_note(pad);
        bool in_cluster = false;
        if (pat->step_pitch_override[s_seq_edit_step]) {
            for (uint8_t i = 0; i < cluster_count; i++) {
                if (pat->step_notes[s_seq_edit_step][i] == note) {
                    in_cluster = true;
                    break;
                }
            }
        } else {
            in_cluster = (note == fallback_note);
        }
        if (in_cluster) {
            tiles_lighting_set_standby_pad_rgb(pad, pulse, pulse, pulse);
        } else if (tiles_note_map_is_root_pad(pad)) {
            tiles_lighting_set_standby_pad_rgb(pad, OP_MENU_MELODIC_R * OP_SCALE_AVAILABLE_LEVEL,
                                                OP_MENU_MELODIC_G * OP_SCALE_AVAILABLE_LEVEL,
                                                OP_MENU_MELODIC_B * OP_SCALE_AVAILABLE_LEVEL);
        } else if (tiles_note_map_is_natural_pad(pad)) {
            tiles_lighting_set_standby_pad_rgb(pad, OP_SCALE_AVAILABLE_LEVEL, OP_SCALE_AVAILABLE_LEVEL, OP_SCALE_AVAILABLE_LEVEL);
        } else {
            tiles_lighting_set_standby_pad_rgb(pad, 0.0f, 0.0f, 0.0f);
        }
    }
    render_transport_toggle_leds(now_ms, transport_running);
    mode_underglow();
}

/* A meter across all 24 pads: the lit count follows the live value. */
static void render_value_meter(uint32_t now_ms, uint8_t lit_count, float r, float g, float b, bool transport_running) {
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        if (pad <= lit_count) {
            tiles_lighting_set_standby_pad_rgb(pad, r, g, b);
        } else {
            tiles_lighting_set_standby_pad_rgb(pad, 0.0f, 0.0f, 0.0f);
        }
    }
    render_transport_toggle_leds(now_ms, transport_running);
    mode_underglow();
}

static void render_edit_mode(uint32_t now_ms, bool transport_running) {
    switch (s_seq_edit_mode) {
    case OP_SEQ_EDIT_PITCH: {
        render_pitch_edit(now_ms, transport_running);
        break;
    }
    case OP_SEQ_EDIT_RATCHET: {
        uint8_t count = active_pattern()->step_ratchet_count[s_seq_edit_step];
        uint8_t lit = (uint8_t)((uint32_t)count * TILES_NUM_PADS / OP_SEQ_MAX_RATCHET);
        render_value_meter(now_ms, lit, 0.0f, 0.4f, 1.0f, transport_running); /* blue */
        break;
    }
    default:
        break;
    }
}

/* Modes that draw the whole grid: sequencer, Ableton and the rest below.
 * The single place that decides. */
static bool mode_owns_standby_grid(tiles_op_mode_t mode) {
    /* Ableton mode's grid is all launch pads, drum mode's steps and drums;
     * no live-play exception. */
    return mode == OP_MODE_SEQUENCER || mode == OP_MODE_SCENE_LAUNCH || mode == OP_MODE_DRUM || mode == OP_MODE_HARMONY ||
           mode == OP_MODE_BOUNCE || mode == OP_MODE_DECK || mode == OP_MODE_SHOW_DESK ||
           phys_kind_of(mode) != TILES_PHYS_NONE;
}

/* ---- Mode menu ------------------------------------------------------------ */

static void menu_enter(void) {
    tiles_sound_menu_close();
    if (s_active_mode == OP_MODE_HARMONY) {
        tiles_harmony_leave(); /* the menu takes the grid: end the held chord */
    }
    s_menu_visible = true;
    /* Defensive: never inherit a stale pending selection (a forced close
     * elsewhere could leave one set and block every later pick). */
    s_menu_pending = false;
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        s_menu_prev_pad_touched[i] = tiles_touch_is_touched((uint8_t)(i + 1u));
    }
    tiles_lighting_set_standby_active(true);
    tiles_buttons_set_standby_active(true);
}

static void menu_exit(void) {
    s_menu_visible = false;
    if (!mode_owns_standby_grid(s_active_mode)) {
        tiles_lighting_set_standby_active(false);
        tiles_buttons_set_standby_active(false);
    }
    /* Triangle's LED has a permanent override, so buttons.c's refresh skips
     * it and nothing turns it off after cancelling the menu; do it here. The
     * menu is closed back to the current mode, where triangle is off. */
    tiles_buttons_set_override_led(TILES_TRIANGLE_BUTTON_ID, 0.0f);
}

typedef struct {
    uint8_t item; /* tiles_menu_item_t: its place is menu_order's; EMPTY: not on the menu */
    tiles_op_mode_t mode;
    bool volca;   /* drum mode's Volca routing (drum_seq.h) */
    int8_t entry; /* tiles_op_mode_menu_entry_t, or -1: always on (melodic) */
    float r, g, b;
} menu_slot_t;

#define NOT_ON_MENU TILES_MENU_ORDER_EMPTY
static const menu_slot_t MENU_SLOTS[] = {
    {TILES_MENU_ITEM_MELODIC, OP_MODE_MELODIC, false, -1, OP_MENU_MELODIC_R, OP_MENU_MELODIC_G, OP_MENU_MELODIC_B},
    {TILES_MENU_ITEM_DUET, OP_MODE_CHORD, false, TILES_MENU_DUET, OP_MENU_CHORD_R, OP_MENU_CHORD_G, OP_MENU_CHORD_B},
    {TILES_MENU_ITEM_BASS, OP_MODE_GUITAR, false, TILES_MENU_BASS, OP_MENU_GUITAR_R, OP_MENU_GUITAR_G, OP_MENU_GUITAR_B},
    {NOT_ON_MENU, OP_MODE_DECK, false, -1, TILES_DECK_COLOR_R, TILES_DECK_COLOR_G, TILES_DECK_COLOR_B},
    {TILES_MENU_ITEM_SEQUENCER, OP_MODE_SEQUENCER, false, TILES_MENU_SEQUENCER, OP_MENU_SEQUENCER_R,
     OP_MENU_SEQUENCER_G, OP_MENU_SEQUENCER_B},
    {TILES_MENU_ITEM_DRUMS, OP_MODE_DRUM, false, TILES_MENU_DRUMS, TILES_DRUM_SEQ_COLOR_R, TILES_DRUM_SEQ_COLOR_G,
     TILES_DRUM_SEQ_COLOR_B},
    {TILES_MENU_ITEM_PRISM, OP_MODE_HARMONY, false, TILES_MENU_PRISM, TILES_HARMONY_COLOR_R, TILES_HARMONY_COLOR_G,
     TILES_HARMONY_COLOR_B},
    {TILES_MENU_ITEM_ABLETON, OP_MODE_SCENE_LAUNCH, false, TILES_MENU_ABLETON, OP_MENU_SCENE_LAUNCH_R,
     OP_MENU_SCENE_LAUNCH_G, OP_MENU_SCENE_LAUNCH_B},
    {TILES_MENU_ITEM_VOLCA, OP_MODE_DRUM, true, TILES_MENU_VOLCA, TILES_VOLCA_COLOR_R, TILES_VOLCA_COLOR_G,
     TILES_VOLCA_COLOR_B},
    {TILES_MENU_ITEM_BOUNCE, OP_MODE_BOUNCE, false, TILES_MENU_BOUNCE, TILES_BOUNCE_COLOR_R, TILES_BOUNCE_COLOR_G,
     TILES_BOUNCE_COLOR_B},
    {TILES_MENU_ITEM_CRADLE, OP_MODE_CRADLE, false, TILES_MENU_CRADLE, TILES_CRADLE_COLOR_R, TILES_CRADLE_COLOR_G,
     TILES_CRADLE_COLOR_B},
    {TILES_MENU_ITEM_SAND, OP_MODE_SAND, false, TILES_MENU_SAND, TILES_SAND_COLOR_R, TILES_SAND_COLOR_G,
     TILES_SAND_COLOR_B},
    {TILES_MENU_ITEM_RIPPLES, OP_MODE_RIPPLES, false, TILES_MENU_RIPPLES, TILES_RIPPLES_COLOR_R,
     TILES_RIPPLES_COLOR_G, TILES_RIPPLES_COLOR_B},
    {TILES_MENU_ITEM_ORBITS, OP_MODE_ORBITS, false, TILES_MENU_ORBITS, TILES_ORBITS_COLOR_R, TILES_ORBITS_COLOR_G,
     TILES_ORBITS_COLOR_B},
    {TILES_MENU_ITEM_ARP, OP_MODE_ARP, false, -1, TILES_ARP_COLOR_R, TILES_ARP_COLOR_G, TILES_ARP_COLOR_B},
    {TILES_MENU_ITEM_SHOW, OP_MODE_SHOW_DESK, false, -1, 0.6f, 0.25f, 1.0f}, /* violet */
};
#define MENU_SLOT_COUNT (sizeof(MENU_SLOTS) / sizeof(MENU_SLOTS[0]))
/* The drum track's own menu in standalone, from pad 1 on: the drum sequencer. */
static const menu_slot_t DRUM_SLOTS[] = {
    {NOT_ON_MENU, OP_MODE_DECK, false, -1, TILES_DRUM_SEQ_COLOR_R, TILES_DRUM_SEQ_COLOR_G, TILES_DRUM_SEQ_COLOR_B},
};
#define DRUM_SLOT_COUNT (sizeof(DRUM_SLOTS) / sizeof(DRUM_SLOTS[0]))

static bool drum_menu(void) {
    return tiles_device_mode_is_standalone() && tiles_deck_mode_track() == TILES_DECK_DRUMS;
}

/* Which entries are on the menu (settings modes.*, the companion app's
 * toggles). All on at boot; the saved settings follow. */
static bool s_menu_entry_enabled[TILES_MENU_ENTRY_COUNT];

/* Standalone has the Deck; the sequencer, drums, Volca and Ableton are
 * controller mode's (the Deck does their jobs). */
static bool slot_in_device_mode(const menu_slot_t *slot) {
    bool standalone = tiles_device_mode_is_standalone();
    switch (slot->mode) {
    case OP_MODE_DECK:
        return drum_menu(); /* Home is triangle's click, not a menu pick (standalone-recorder.md) */
    case OP_MODE_SEQUENCER:
    case OP_MODE_DRUM:
    case OP_MODE_SCENE_LAUNCH:
    case OP_MODE_SHOW_DESK:
        return !standalone;
    default:
        return true;
    }
}

static bool slot_enabled(const menu_slot_t *slot) {
    return slot_in_device_mode(slot) && (slot->entry < 0 || s_menu_entry_enabled[slot->entry]);
}

/* The mode on a menu pad, by the menu's order (menu_order.h), if this
 * device mode has it. */
static const menu_slot_t *slot_at(uint8_t row, uint8_t col) {
    if (drum_menu()) {
        uint8_t i = (uint8_t)(board_pad_for_row_col(row, col) - 1u);
        return i < DRUM_SLOT_COUNT ? &DRUM_SLOTS[i] : NULL;
    }
    uint8_t item = tiles_menu_order_modes()[board_pad_for_row_col(row, col) - 1u];
    for (size_t i = 0; item != NOT_ON_MENU && i < MENU_SLOT_COUNT; i++) {
        if (MENU_SLOTS[i].item == item && slot_in_device_mode(&MENU_SLOTS[i])) {
            return &MENU_SLOTS[i];
        }
    }
    return NULL;
}

/* The slot of a mode (with drum mode's Volca flag). */
static const menu_slot_t *slot_for(tiles_op_mode_t mode, bool volca) {
    for (size_t i = 0; i < MENU_SLOT_COUNT; i++) {
        if (MENU_SLOTS[i].mode == mode && (mode != OP_MODE_DRUM || MENU_SLOTS[i].volca == volca)) {
            return &MENU_SLOTS[i];
        }
    }
    return NULL;
}

/* A mode's underglow: its menu colour, except melodic's, which is the
 * device mode's (controller or standalone). */
static void slot_underglow(const menu_slot_t *slot, float *r, float *g, float *b) {
    if (slot == NULL) {
        *r = *g = *b = 1.0f;
    } else if (slot->mode == OP_MODE_MELODIC) {
        tiles_device_mode_color(tiles_device_mode(), r, g, b);
    } else {
        *r = slot->r;
        *g = slot->g;
        *b = slot->b;
    }
}

/* The active mode's colour on the underglow, for the sequencer's views; the
 * others' is glow_rgb()'s. */
static void mode_underglow(void) {
    float r, g, b;
    slot_underglow(slot_for(s_active_mode, s_volca_mode), &r, &g, &b);
    for (uint8_t i = 0; i < TILES_NUM_UNDERGLOW_ANCHORS; i++) {
        tiles_lighting_set_standby_underglow_rgb(i, r, g, b);
    }
}

/* The drum track's sequencer shows (or would, without the menu). */
static bool drums_shown(void) {
    return s_active_mode == OP_MODE_DECK && tiles_deck_mode_screen() == TILES_DECK_SCREEN_DRUMS;
}

/* The slot pulsing as current: the pending pick, else the active mode. */
static bool slot_is_current(const menu_slot_t *slot) {
    tiles_op_mode_t mode = s_menu_pending ? s_menu_pending_mode : s_active_mode;
    bool volca = s_menu_pending ? s_menu_pending_volca : s_volca_mode;
    if (slot->mode == OP_MODE_DECK) {
        return s_menu_pending ? mode == OP_MODE_DECK : drums_shown();
    }
    return slot == slot_for(mode, volca);
}

static bool any_lane_running(void);

/* A mode whose playback is running with the clock (in the background,
 * since the menu is open): sequencer lanes, the drum player
 * (Drums or Volca, whichever routing it plays) or Bouncing notes. */
static bool slot_is_playing(const menu_slot_t *slot) {
    if (!tiles_midi_clock_is_running()) {
        return false;
    }
    switch (slot->mode) {
    case OP_MODE_SEQUENCER: {
        for (uint8_t lane = 0u; lane < OP_SEQ_NUM_LANES; lane++) {
            if (s_seq_lane_running[lane]) {
                return true;
            }
        }
        return false;
    }
    case OP_MODE_DRUM:
        return tiles_drum_seq_is_running() && tiles_drum_seq_is_volca() == slot->volca;
    case OP_MODE_BOUNCE:
        return tiles_bounce_mode_is_running();
    default:
        return false;
    }
}

/* Physics modes have no transport of their own (Orbits aside): one plays
 * in the background while something in it moves. */
static bool slot_is_moving(const menu_slot_t *slot) {
    int kind = phys_kind_of(slot->mode);
    return kind != TILES_PHYS_NONE && tiles_physics_is_playing((tiles_phys_kind_t)kind);
}

/* The current mode pulses white; a mode playing in the background blinks
 * twice and pauses in its colour (the diamond's record-armed rhythm); the
 * rest sit at the available level. */
#define OP_MENU_PLAYING_GAP_LEVEL 0.15f
static void render_menu(uint32_t now_ms) {
    float pulse = menu_selected_pulse_level(now_ms);
    for (uint8_t row = TILES_GRID_MIN_ROW + 1u; row <= TILES_GRID_MAX_ROW; row++) {
        for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
            float r = 0.0f, g = 0.0f, b = 0.0f;
            const menu_slot_t *slot = slot_at(row, col);
            if (slot != NULL && slot_is_current(slot)) {
                r = g = b = pulse;
            } else if (slot != NULL && slot_enabled(slot)) {
                float level = OP_SCALE_AVAILABLE_LEVEL;
                if (slot_is_playing(slot) || slot_is_moving(slot)) {
                    level = double_blink_on(now_ms)    ? 1.0f
                            : double_blink_gap(now_ms) ? OP_MENU_PLAYING_GAP_LEVEL
                                                       : OP_SCALE_AVAILABLE_LEVEL;
                }
                r = slot->r * level;
                g = slot->g * level;
                b = slot->b * level;
            }
            tiles_lighting_set_standby_pad_rgb(board_pad_for_row_col(row, col), r, g, b);
        }
    }
    for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
        float level = (col == TILES_TRIANGLE_BUTTON_COL) ? OP_TRIANGLE_LED_MENU_LEVEL : 0.0f;
        tiles_buttons_set_standby_led(board_button_for_col(col), level);
    }
    for (uint8_t i = 0; i < TILES_NUM_UNDERGLOW_ANCHORS; i++) {
        tiles_lighting_set_standby_underglow_rgb(i, 0.0f, 0.0f, 0.0f);
    }
}

/* ---- Pattern persistence (flash) -------------------------------------------
 * All 24 patterns fit one 4 KB sector (storage/flash_map.h); a magic number
 * and version reject erased flash and old layouts. Code runs from flash, so
 * erase and program run with interrupts off; a save pauses tens of ms. */
#define TILES_PATTERN_STORE_MAGIC 0x454c4954u /* "TILE" */
/* Bumped per layout change; a mismatch loads as nothing saved. */
#define TILES_PATTERN_STORE_VERSION 3u
#define TILES_PATTERN_FLASH_OFFSET TILES_FLASH_PATTERN_OFFSET /* storage/flash_map.h */

/* On-flash layout of one pattern: armed and pitch flags as 32-bit masks,
 * unused note slots 0xFF (so no count). pack/unpack convert. */
typedef struct {
    uint32_t step_armed_mask;
    uint32_t step_pitch_override_mask;
    uint8_t step_notes[OP_SEQ_NUM_STEPS][OP_SEQ_MAX_NOTES_PER_STEP]; /* 0xFF = unused */
    uint8_t step_probability_percent[OP_SEQ_NUM_STEPS];
    uint8_t step_ratchet_count[OP_SEQ_NUM_STEPS];
    uint8_t probability_enabled; /* 0 or 1 */
    uint8_t length;
} tiles_pattern_flash_t;

static void pack_pattern_to_flash(const op_seq_pattern_t *pat, tiles_pattern_flash_t *out) {
    out->step_armed_mask = 0u;
    out->step_pitch_override_mask = 0u;
    for (uint8_t i = 0; i < OP_SEQ_NUM_STEPS; i++) {
        if (pat->step_armed[i]) {
            out->step_armed_mask |= (uint32_t)1u << i;
        }
        if (pat->step_pitch_override[i]) {
            out->step_pitch_override_mask |= (uint32_t)1u << i;
        }
        uint8_t count = pat->step_note_count[i];
        for (uint8_t j = 0; j < OP_SEQ_MAX_NOTES_PER_STEP; j++) {
            out->step_notes[i][j] = (j < count) ? pat->step_notes[i][j] : 0xFFu;
        }
        out->step_probability_percent[i] = pat->step_probability_percent[i];
        out->step_ratchet_count[i] = pat->step_ratchet_count[i];
    }
    out->probability_enabled = pat->probability_enabled;
    out->length = pat->length;
}

/* Clamped: a save cut off by the power leaves 0xFF, a pattern 255 steps long. */
static void unpack_pattern_from_flash(const tiles_pattern_flash_t *in, op_seq_pattern_t *pat) {
    for (uint8_t i = 0; i < OP_SEQ_NUM_STEPS; i++) {
        pat->step_armed[i] = (in->step_armed_mask & ((uint32_t)1u << i)) != 0u;
        pat->step_pitch_override[i] = (in->step_pitch_override_mask & ((uint32_t)1u << i)) != 0u;
        uint8_t count = 0u;
        for (uint8_t j = 0; j < OP_SEQ_MAX_NOTES_PER_STEP; j++) {
            uint8_t note = in->step_notes[i][j];
            if (note <= 127u) {
                pat->step_notes[i][count] = note;
                count++;
            }
        }
        pat->step_note_count[i] = count;
        uint8_t chance = in->step_probability_percent[i], hits = in->step_ratchet_count[i];
        pat->step_probability_percent[i] = chance <= 100u ? chance : 100u;
        pat->step_ratchet_count[i] = hits >= 1u && hits <= OP_SEQ_MAX_RATCHET ? hits : 1u;
    }
    pat->probability_enabled = in->probability_enabled == 1u;
    pat->length = in->length >= 1u && in->length <= OP_SEQ_NUM_STEPS ? in->length : OP_SEQ_NUM_STEPS;
}

typedef struct {
    uint32_t magic;
    uint32_t version;
    /* One bit per [lane][alt] slot (24 of 32 used), packed to save header
     * space in the sector; s_pattern_slot_saved stays a plain array at
     * runtime (see pattern_store_pack/_unpack_slot_saved()). */
    uint32_t slot_saved_mask;
    tiles_pattern_flash_t pattern[OP_SEQ_NUM_LANES][OP_SEQ_ALTS_PER_LANE];
} tiles_pattern_store_t;

/* Must fit one flash sector. A compile error beats a silent memcpy past
 * the write buffer, which happened once while building this. */
_Static_assert(sizeof(tiles_pattern_store_t) <= FLASH_SECTOR_SIZE, "tiles_pattern_store_t no longer fits in one flash sector");

static uint32_t pattern_store_pack_slot_saved(void) {
    uint32_t mask = 0u;
    for (uint8_t lane = 0; lane < OP_SEQ_NUM_LANES; lane++) {
        for (uint8_t alt = 0; alt < OP_SEQ_ALTS_PER_LANE; alt++) {
            if (s_pattern_slot_saved[lane][alt]) {
                mask |= (uint32_t)1u << (lane * OP_SEQ_ALTS_PER_LANE + alt);
            }
        }
    }
    return mask;
}

static void pattern_store_unpack_slot_saved(uint32_t mask) {
    for (uint8_t lane = 0; lane < OP_SEQ_NUM_LANES; lane++) {
        for (uint8_t alt = 0; alt < OP_SEQ_ALTS_PER_LANE; alt++) {
            s_pattern_slot_saved[lane][alt] = (mask & ((uint32_t)1u << (lane * OP_SEQ_ALTS_PER_LANE + alt))) != 0u;
        }
    }
}

/* Rewrites the whole store from RAM every time: flash erases whole sectors
 * anyway, and RAM is the complete picture. */
static void pattern_store_write_all(void) {
    uint8_t *buf = tiles_flash_staging(); /* storage/flash_staging.h */
    memset(buf, 0, FLASH_SECTOR_SIZE);
    tiles_pattern_store_t *store = (tiles_pattern_store_t *)buf;
    store->magic = TILES_PATTERN_STORE_MAGIC;
    store->version = TILES_PATTERN_STORE_VERSION;
    store->slot_saved_mask = pattern_store_pack_slot_saved();
    for (uint8_t lane = 0; lane < OP_SEQ_NUM_LANES; lane++) {
        for (uint8_t alt = 0; alt < OP_SEQ_ALTS_PER_LANE; alt++) {
            pack_pattern_to_flash(&s_seq_pattern[lane][alt], &store->pattern[lane][alt]);
        }
    }

    watchdog_update();
    uint32_t prev_interrupts;
    if (!tiles_flash_write_begin(&prev_interrupts)) {
        return;
    }
    flash_range_erase(TILES_PATTERN_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(TILES_PATTERN_FLASH_OFFSET, buf, FLASH_SECTOR_SIZE);
    tiles_flash_write_end(prev_interrupts);
    watchdog_update();
}

/* Save/delete confirmation: the saved (green) or deleted (red) cell and
 * the underglow blink twice (see render_pattern_bank()). */
static bool s_pattern_flash_active;
static bool s_pattern_flash_is_delete; /* false = green (saved), true = red (deleted) */
static uint32_t s_pattern_flash_start_ms;
static uint8_t s_pattern_flash_pad; /* 1..24, the cell just saved/deleted */

/* Flash writes wait for the clock to stop and the pads to be free
 * (store_service()): an erase stalls everything, playback included, for
 * tens of ms. The confirmation shows at once; RAM already holds the change. */
static bool s_pattern_store_pending;

static void pattern_store_save_slot(uint8_t lane, uint8_t alt) {
    s_pattern_slot_saved[lane][alt] = true;
    s_pattern_store_pending = true;
    printf("[op_mode] saved lane %u pattern %u to flash\n", (unsigned)lane, (unsigned)alt);
    s_pattern_flash_active = true;
    s_pattern_flash_is_delete = false;
    s_pattern_flash_start_ms = to_ms_since_boot(get_absolute_time());
    s_pattern_flash_pad =
        board_pad_for_row_col((uint8_t)(lane + TILES_GRID_MIN_ROW + 1u), (uint8_t)(alt + TILES_GRID_MIN_COL));
}

static void pattern_store_clear_slot(uint8_t lane, uint8_t alt) {
    tiles_seq_pattern_reset(&s_seq_pattern[lane][alt]);
    s_pattern_slot_saved[lane][alt] = false;
    s_pattern_store_pending = true;
    printf("[op_mode] cleared lane %u pattern %u\n", (unsigned)lane, (unsigned)alt);
    s_pattern_flash_active = true;
    s_pattern_flash_is_delete = true;
    s_pattern_flash_start_ms = to_ms_since_boot(get_absolute_time());
    s_pattern_flash_pad =
        board_pad_for_row_col((uint8_t)(lane + TILES_GRID_MIN_ROW + 1u), (uint8_t)(alt + TILES_GRID_MIN_COL));
}

/* Called once from tiles_op_mode_init(), after the defaults loop: only
 * overwrites slots the flash marks as saved. A plain memory-mapped read. */
static void pattern_store_load_all(void) {
    const tiles_pattern_store_t *store = (const tiles_pattern_store_t *)(XIP_BASE + TILES_PATTERN_FLASH_OFFSET);
    if (store->magic != TILES_PATTERN_STORE_MAGIC || store->version != TILES_PATTERN_STORE_VERSION) {
        return; /* never saved on this board, or a different layout version */
    }
    pattern_store_unpack_slot_saved(store->slot_saved_mask);
    for (uint8_t lane = 0; lane < OP_SEQ_NUM_LANES; lane++) {
        for (uint8_t alt = 0; alt < OP_SEQ_ALTS_PER_LANE; alt++) {
            if (s_pattern_slot_saved[lane][alt]) {
                unpack_pattern_from_flash(&store->pattern[lane][alt], &s_seq_pattern[lane][alt]);
            }
        }
    }
    printf("[op_mode] loaded saved patterns from flash\n");
}

/* ---- Sequencer autosave ----------------------------------------------------
 * Lanes save as seq_pattern.h blobs in a two-sector log; the newest wins at
 * boot over the pattern bank. A changed fingerprint saves after
 * SEQ_SAVE_QUIET_MS with no touch; while playing, only right after a step
 * and only into erased flash (an erase waits for the clock to stop). */
#define SEQ_CHECK_MS 250u
#define SEQ_SAVE_QUIET_MS 2000u
#define SEQ_SAVE_RETRY_MS 30000u
static tiles_log_t s_seq_log;
static bool s_seq_storage;
static bool s_seq_dirty;
static uint32_t s_seq_fingerprint;
static uint32_t s_seq_changed_ms;
static uint32_t s_seq_next_check_ms;
static uint32_t s_seq_retry_after_ms;
static uint32_t s_seq_saves;
static uint16_t s_seq_saved_bytes;
static uint16_t s_seq_saving_len; /* the record going out */
static bool s_seq_saving_truncated;
static uint32_t s_seq_page_ms; /* when its last page went out */
static bool s_seq_truncated;
static uint8_t *s_seq_blob; /* TILES_LOG_MAX_PAYLOAD bytes, beside the patterns */

static uint32_t seq_fingerprint_now(void) {
    return tiles_seq_fingerprint(s_seq_pattern, s_seq_active_alt, s_seq_edit_lane);
}

/* After the pattern bank's store loaded. On a fresh boot the newest
 * autosave replaces it, and with it which pattern each lane plays and the
 * viewed lane; after a crash those two stay as RAM kept them. */
static void seq_autosave_init(bool crash_recovered) {
    const tiles_kv_ops_t *ops = tiles_storage_seq_region_safe() ? tiles_storage_seq_ops() : NULL;
    s_seq_storage = ops != NULL;
    s_seq_dirty = false;
    tiles_log_init(&s_seq_log, ops);
    uint16_t len = 0u, version = 0u;
    if (s_seq_storage && tiles_log_read(&s_seq_log, s_seq_blob, TILES_LOG_MAX_PAYLOAD, &len, &version)) {
        uint8_t playing[OP_SEQ_NUM_LANES], viewed = 0u;
        if (tiles_seq_decode(s_seq_pattern, playing, &viewed, s_seq_blob, len, version) && !crash_recovered) {
            memcpy(s_seq_active_alt, playing, sizeof(playing));
            s_seq_edit_lane = viewed;
        }
        s_seq_saved_bytes = len;
    } else if (s_seq_storage) {
        s_seq_dirty = true; /* first boot with the autosave: keep what the bank loaded */
        s_seq_changed_ms = 0u;
    }
    s_seq_fingerprint = seq_fingerprint_now();
}

/* What a page-at-a-time save reports when it ends. */
static void seq_save_result(tiles_log_result_t r, uint32_t now_ms) {
    if (r == TILES_LOG_PENDING) {
        return;
    }
    if (r != TILES_LOG_OK) {
        s_seq_dirty = true;
        s_seq_retry_after_ms = (now_ms + SEQ_SAVE_RETRY_MS) | 1u;
        return;
    }
    if (s_seq_saving_truncated && !s_seq_truncated) {
        printf("[op_mode] sequencer autosave full: kept %u bytes\n", (unsigned)s_seq_saving_len);
    }
    s_seq_truncated = s_seq_saving_truncated;
    s_seq_retry_after_ms = 0u;
    s_seq_saves++;
    s_seq_saved_bytes = s_seq_saving_len;
}

/* playing: the clock runs or TILES's own sound rings, so no erase. */
static void seq_autosave_service(uint32_t now_ms, bool playing, bool pads_touched) {
    bool step_entered = s_seq_step_entered;
    s_seq_step_entered = false;
    if (!s_seq_storage) {
        return;
    }
    if ((int32_t)(now_ms - s_seq_next_check_ms) >= 0) {
        s_seq_next_check_ms = now_ms + SEQ_CHECK_MS;
        uint32_t f = seq_fingerprint_now();
        if (f != s_seq_fingerprint) {
            s_seq_fingerprint = f;
            s_seq_dirty = true;
            s_seq_changed_ms = now_ms;
        }
    }
    /* A record goes out a page at a time (under a millisecond each). */
    if (s_seq_log.pending) {
        if (now_ms - s_seq_page_ms >= TILES_LOG_PAGE_GAP_MS) {
            s_seq_page_ms = now_ms;
            seq_save_result(tiles_log_append_step(&s_seq_log), now_ms);
        }
        return;
    }
    if (!s_seq_dirty) {
        /* Stopped, silent and idle: erase the spare sector now, so saves
         * while playing never need to. */
        if (!playing && !pads_touched && s_seq_log.have_newest && !s_seq_log.blank[1u - s_seq_log.newest_slot]) {
            (void)tiles_log_prepare(&s_seq_log);
        }
        return;
    }
    if (now_ms - s_seq_changed_ms < SEQ_SAVE_QUIET_MS || pads_touched ||
        (s_seq_retry_after_ms != 0u && (int32_t)(now_ms - s_seq_retry_after_ms) < 0)) {
        return;
    }
    if (playing && any_lane_running() && !step_entered) {
        return; /* playing: right after a step starts */
    }
    s_seq_saving_truncated = false;
    s_seq_saving_len = tiles_seq_encode(s_seq_pattern, s_seq_active_alt, s_seq_edit_lane, s_seq_blob,
                                        TILES_LOG_MAX_PAYLOAD, &s_seq_saving_truncated);
    s_seq_dirty = false; /* a change from here on marks it again */
    s_seq_page_ms = now_ms;
    tiles_log_result_t r =
        tiles_log_append_start(&s_seq_log, s_seq_blob, s_seq_saving_len, TILES_SEQ_BLOB_VERSION, !playing);
    if (r == TILES_LOG_ERR_NEEDS_ERASE) {
        s_seq_dirty = true;
        return; /* saved once the clock stops and the sound is silent */
    }
    seq_save_result(r, now_ms);
}

tiles_op_mode_seq_store_info_t tiles_op_mode_get_seq_store_info(void) {
    tiles_op_mode_seq_store_info_t info = {s_seq_storage, s_seq_dirty, s_seq_truncated, s_seq_saved_bytes, s_seq_saves};
    return info;
}

/* ---- Pattern bank (diamond, sequencer only) --------------------------------
 * Row = lane, column = alternative. A press makes it that lane's playing
 * pattern and the viewed lane. */
#define OP_PATTERN_BANK_FLASH_MS 300u
/* Lane colours in the sequencer's warm family, steady so the red selection
 * stands out. Unmeasured. */
#define OP_SEQ_LANE_0_R OP_SCALE_AVAILABLE_LEVEL
#define OP_SEQ_LANE_0_G (OP_SCALE_AVAILABLE_LEVEL * 0.12f)
#define OP_SEQ_LANE_0_B 0.0f
#define OP_SEQ_LANE_1_R OP_SCALE_AVAILABLE_LEVEL
#define OP_SEQ_LANE_1_G (OP_SCALE_AVAILABLE_LEVEL * 0.35f)
#define OP_SEQ_LANE_1_B 0.0f
#define OP_SEQ_LANE_2_R OP_SCALE_AVAILABLE_LEVEL
#define OP_SEQ_LANE_2_G (OP_SCALE_AVAILABLE_LEVEL * 0.62f)
#define OP_SEQ_LANE_2_B 0.0f
#define OP_SEQ_LANE_3_R OP_SCALE_AVAILABLE_LEVEL
#define OP_SEQ_LANE_3_G 0.0f
#define OP_SEQ_LANE_3_B (OP_SCALE_AVAILABLE_LEVEL * 0.3f)

static bool s_pattern_bank_visible;
static bool s_pattern_bank_prev_pad_touched[TILES_NUM_PADS];
/* Save/delete tracking. Whether circle was down is recorded at touch-down
 * (like every modifier here), so letting go of circle mid-hold can't turn
 * a save/delete into a plain select. */
static bool s_pattern_bank_touch_started_with_shift[TILES_NUM_PADS];
static uint32_t s_pattern_bank_touch_started_ms[TILES_NUM_PADS];
static bool s_pattern_bank_delete_fired[TILES_NUM_PADS];
/* Circle + hold a cell this long = delete. */
#define OP_PATTERN_DELETE_HOLD_MS 3000u

static void pattern_bank_exit(void);

static void lane_color(uint8_t lane, float *r, float *g, float *b) {
    switch (lane) {
    case 0u:
        *r = OP_SEQ_LANE_0_R;
        *g = OP_SEQ_LANE_0_G;
        *b = OP_SEQ_LANE_0_B;
        break;
    case 1u:
        *r = OP_SEQ_LANE_1_R;
        *g = OP_SEQ_LANE_1_G;
        *b = OP_SEQ_LANE_1_B;
        break;
    case 2u:
        *r = OP_SEQ_LANE_2_R;
        *g = OP_SEQ_LANE_2_G;
        *b = OP_SEQ_LANE_2_B;
        break;
    default:
        *r = OP_SEQ_LANE_3_R;
        *g = OP_SEQ_LANE_3_G;
        *b = OP_SEQ_LANE_3_B;
        break;
    }
}

static bool pattern_has_content(const op_seq_pattern_t *pat) {
    for (uint8_t i = 0; i < OP_SEQ_NUM_STEPS; i++) {
        if (pat->step_armed[i]) {
            return true;
        }
    }
    return false;
}

/* Cell colours: the viewed lane's pick flashes red, another playing lane's
 * pick white; content dim; else off. */
/* Save/delete confirmation: exactly two on/off blinks, then back to
 * normal. */
#define OP_PATTERN_FLASH_BLINK_MS 150u
#define OP_PATTERN_FLASH_COUNT 2u
#define OP_PATTERN_FLASH_TOTAL_MS (OP_PATTERN_FLASH_BLINK_MS * 2u * OP_PATTERN_FLASH_COUNT)

/* Save/delete confirmation colour for lighting.c (ranked above debug's
 * pulse). Read-only; render_pattern_bank() clears it. */
bool tiles_op_mode_pattern_flash_underglow_color(float *out_r, float *out_g, float *out_b) {
    if (!s_pattern_flash_active) {
        return false;
    }
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    uint32_t elapsed = now_ms - s_pattern_flash_start_ms;
    if (elapsed >= OP_PATTERN_FLASH_TOTAL_MS) {
        return false;
    }
    float level = ((elapsed / OP_PATTERN_FLASH_BLINK_MS) % 2u) == 0u ? 1.0f : 0.0f;
    if (s_pattern_flash_is_delete) {
        *out_r = level;
        *out_g = 0.0f;
    } else {
        *out_r = 0.0f;
        *out_g = level;
    }
    *out_b = 0.0f;
    return true;
}

static void render_pattern_bank(uint32_t now_ms) {
    bool flash_on = ((now_ms / OP_PATTERN_BANK_FLASH_MS) % 2u) == 0u;

    /* Fresh timestamp, not the scan's `now_ms`: that was taken BEFORE the
     * flash write in this scan, so now_ms - start underflowed and expired the
     * confirmation before it was ever drawn. */
    bool save_flash_showing = false;
    bool save_flash_on = false;
    if (s_pattern_flash_active) {
        uint32_t flash_now_ms = to_ms_since_boot(get_absolute_time());
        uint32_t elapsed = flash_now_ms - s_pattern_flash_start_ms;
        if (elapsed >= OP_PATTERN_FLASH_TOTAL_MS) {
            s_pattern_flash_active = false;
        } else {
            save_flash_showing = true;
            save_flash_on = ((elapsed / OP_PATTERN_FLASH_BLINK_MS) % 2u) == 0u;
        }
    }
    /* Log when the confirmation starts showing (rising edge only). */
    static bool s_debug_last_save_flash_showing = false;
    if (save_flash_showing && !s_debug_last_save_flash_showing) {
        printf("[op_mode] pattern flash showing: pad=%u is_delete=%u\n", (unsigned)s_pattern_flash_pad,
               (unsigned)s_pattern_flash_is_delete);
    }
    s_debug_last_save_flash_showing = save_flash_showing;

    for (uint8_t row = TILES_GRID_MIN_ROW + 1u; row <= TILES_GRID_MAX_ROW; row++) {
        uint8_t lane = (uint8_t)(row - (TILES_GRID_MIN_ROW + 1u));
        float lr, lg, lb;
        lane_color(lane, &lr, &lg, &lb);
        for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
            uint8_t alt = (uint8_t)(col - TILES_GRID_MIN_COL);
            uint8_t pad = board_pad_for_row_col(row, col);
            bool is_active = (alt == s_seq_active_alt[lane]);
            if (save_flash_showing && pad == s_pattern_flash_pad) {
                /* The confirmation overrides the cell's normal color. */
                float level = save_flash_on ? 1.0f : 0.0f;
                if (s_pattern_flash_is_delete) {
                    tiles_lighting_set_standby_pad_rgb(pad, level, 0.0f, 0.0f);
                } else {
                    tiles_lighting_set_standby_pad_rgb(pad, 0.0f, level, 0.0f);
                }
            } else if (is_active && lane == s_seq_edit_lane) {
                float level = flash_on ? 1.0f : 0.0f;
                tiles_lighting_set_standby_pad_rgb(pad, level, 0.0f, 0.0f);
            } else if (is_active && s_seq_lane_running[lane]) {
                float level = flash_on ? 1.0f : 0.0f;
                tiles_lighting_set_standby_pad_rgb(pad, level, level, level);
            } else if (pattern_has_content(&s_seq_pattern[lane][alt])) {
                tiles_lighting_set_standby_pad_rgb(pad, lr, lg, lb);
            } else {
                tiles_lighting_set_standby_pad_rgb(pad, 0.0f, 0.0f, 0.0f);
            }
        }
    }
    for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
        /* Diamond lit (the button that opened the bank). */
        float level = (col == TILES_DIAMOND_BUTTON_COL) ? OP_TRIANGLE_LED_MENU_LEVEL : 0.0f;
        tiles_buttons_set_standby_led(board_button_for_col(col), level);
    }
    /* Idle underglow only; lighting.c draws the confirmation colours. */
    if (!save_flash_showing) {
        mode_underglow();
    }
}

/* Past half selects. With circle down first, a quick touch saves and a hold
 * past OP_PATTERN_DELETE_HOLD_MS deletes. */
static void handle_pattern_bank_taps(uint32_t now_ms) {
    bool circle_held = tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID);
    for (uint8_t row = TILES_GRID_MIN_ROW + 1u; row <= TILES_GRID_MAX_ROW; row++) {
        uint8_t lane = (uint8_t)(row - (TILES_GRID_MIN_ROW + 1u));
        for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
            uint8_t alt = (uint8_t)(col - TILES_GRID_MIN_COL);
            uint8_t pad = board_pad_for_row_col(row, col);
            bool touched = tiles_touch_is_touched(pad);
            bool was_touched = s_pattern_bank_prev_pad_touched[pad - 1u];
            if (touched && !was_touched) {
                tiles_haptics_trigger_touch_pulse(pad);
                s_pattern_bank_touch_started_with_shift[pad - 1u] = circle_held;
                s_pattern_bank_touch_started_ms[pad - 1u] = now_ms;
                s_pattern_bank_delete_fired[pad - 1u] = false;
            }
            if (s_pattern_bank_touch_started_with_shift[pad - 1u]) {
                if (touched) {
                    uint32_t held_ms = now_ms - s_pattern_bank_touch_started_ms[pad - 1u];
                    if (held_ms >= OP_PATTERN_DELETE_HOLD_MS && !s_pattern_bank_delete_fired[pad - 1u]) {
                        pattern_store_clear_slot(lane, alt);
                        s_pattern_bank_delete_fired[pad - 1u] = true;
                    }
                } else if (was_touched && !s_pattern_bank_delete_fired[pad - 1u]) {
                    pattern_store_save_slot(lane, alt);
                }
                s_pattern_bank_prev_pad_touched[pad - 1u] = touched;
                continue;
            }
            if (touched && (float)tiles_hall_get_depth(pad) > OP_MENU_SELECT_DEPTH_THRESHOLD) {
                if (alt != s_seq_active_alt[lane]) {
                    seq_end_current_note(lane);
                    /* drop pending ratchet hits from the old pattern */
                    s_seq_ratchet_remaining[lane] = 0u;
                    s_seq_active_alt[lane] = alt;
                    /* Reset the playhead for the new pattern: a stopped lane never runs
                     * seq_advance_clock()'s normalization, so a later "+" would resume the
                     * new pattern at the old one's step. */
                    s_seq_current_step[lane] = 0u;
                    /* Quantize the switch to the next beat via the pending-start path (no
                     * extra get_state() call, which would eat start_edge). Inert while the
                     * lane is stopped. */
                    s_seq_pending_start[lane] = true;
                    s_seq_pending_restart[lane] = true;
                    printf("[op_mode] lane %u pattern -> %u\n", (unsigned)lane, (unsigned)alt);
                }
                s_seq_edit_lane = lane;
                pattern_bank_exit();
                return; /* grid ownership changed under this loop: stop */
            }
            s_pattern_bank_prev_pad_touched[pad - 1u] = touched;
        }
    }
}

static void pattern_bank_enter(void) {
    /* Close an open per-step edit first (it can sit open untouched);
     * otherwise it would reappear when the bank closes. */
    if (s_seq_edit_mode != OP_SEQ_EDIT_NONE) {
        edit_exit();
    }
    /* Silence the viewed lane's note while the bank is open; the other lanes
     * keep playing. */
    seq_end_current_note(s_seq_edit_lane);
    s_pattern_bank_visible = true;
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        s_pattern_bank_prev_pad_touched[i] = tiles_touch_is_touched((uint8_t)(i + 1u));
        /* Defensive reset of save/delete tracking. */
        s_pattern_bank_touch_started_with_shift[i] = false;
        s_pattern_bank_delete_fired[i] = false;
    }
}

static void pattern_bank_exit(void) {
    s_pattern_bank_visible = false;
    /* Resync step-tap tracking (step-indexed, 4x4-aware), so the finger that
     * picked a pattern isn't read as a step tap on it. */
    op_seq_pattern_t *layout_pat = active_pattern();
    for (uint8_t step = 0; step < OP_SEQ_NUM_STEPS; step++) {
        s_seq_prev_pad_touched[step] = tiles_touch_is_touched(seq_pad_for_step(layout_pat, step));
        s_seq_step_touch_started_ms[step] = 0u;
    }
    /* Keep standby claimed (the step view draws through it). Turn triangle's
     * override LED off explicitly (buttons.c doesn't repaint it). */
    tiles_buttons_set_override_led(TILES_TRIANGLE_BUTTON_ID, 0.0f);
}

/* Forward declarations for set_active_mode()'s safety checks; defined
 * with capture mode below. */
static bool s_seq_capture_mode_active;
static void seq_capture_mode_exit(void);
static void scene_send_stop_all(void); /* used by handle_diamond_transport() */
static void scene_send_track_offset(uint8_t offset); /* used by handle_transport_and_length() */
static void scene_launch_enter(void); /* used by set_active_mode() */
static void scene_launch_leave(void); /* used by set_active_mode() */

/* Live opened an empty clip to record: switch to melodic once every pad is
 * up, so the clicking finger plays no note. */
static bool s_scene_pending_melodic;

/* Recording a Live clip from melodic mode until circle + diamond ends it;
 * meanwhile circle + diamond belongs to Ableton. */
static bool s_ableton_capture_active;
static void scene_end_capture(void); /* used by handle_diamond_transport() */

/* Ableton mode's track window, declared early for set_active_mode() and
 * handle_transport_and_length(): column c (OP_SCENE_TRACK_COL_MIN..MAX)
 * shows track s_scene_track_offset + c - OP_SCENE_TRACK_COL_MIN. */
#define OP_SCENE_MAX_TRACKS 64u
#define OP_SCENE_TRACK_COL_MIN 1u
#define OP_SCENE_TRACK_COL_MAX 5u
static uint8_t s_scene_track_offset;

/* Drum mode's routing: Drum Rack on channel 10, or Volca (drum_seq.h). */
static void set_volca(bool volca) {
    s_volca_mode = volca;
    tiles_drum_seq_set_volca(volca);
}

static void sound_menu_close(void); /* with the diamond, below */

/* A mode's place in the per-mode overrides (mode_overrides.h); the drum
 * mode's Volca variant shares the drums'. */
static int8_t ov_mode_of(tiles_op_mode_t mode) {
    switch (mode) {
    case OP_MODE_MELODIC:
    case OP_MODE_ARP:
        return 0;
    case OP_MODE_CHORD:
        return 1;
    case OP_MODE_GUITAR:
        return 2;
    case OP_MODE_HARMONY:
        return 3;
    case OP_MODE_BOUNCE:
        return 4;
    case OP_MODE_RIPPLES:
        return 5;
    case OP_MODE_SAND:
        return 6;
    case OP_MODE_ORBITS:
        return 7;
    case OP_MODE_CRADLE:
        return 8;
    case OP_MODE_SEQUENCER:
        return 9;
    case OP_MODE_DRUM:
        return 10;
    case OP_MODE_DECK:
        return 11;
    default:
        return TILES_OV_NONE;
    }
}

/* ---- Navigation (standalone; standalone-recorder.md, "Controls and
 * navigation") ----------------------------------------------------------
 * Triangle's click goes Home, and from Home to the selected track's layout;
 * held it opens the layout menu. Diamond's click opens the sounds, held the
 * effects. The encoder picks the track on every
 * screen (on Sound the sound, on Clock the tempo; a step's or a held
 * drum's pitch), and its click confirms the pick;
 * shift + the encoder browses Play, Home, Mix, Sound, Effects and Clock (a
 * preview each detent, landing when shift lets go). */
enum { NAV_PLAY = 0, NAV_HOME, NAV_MIX, NAV_SOUND, NAV_EFFECTS, NAV_CLOCK, NAV_SCREENS };
#define NAV_NONE (-1)
_Static_assert(NAV_SCREENS == TILES_GRID_MAX_COL, "a screen a column on the preview");
#define NAV_SWEEP_COL_MS 30u   /* the sweep's front, a column at a time (first guess) */
#define NAV_SWEEP_FADE_MS 150u /* behind it, down to the card */
#define NAV_CARD_DIM 0.1f      /* a card's other columns */
#define KEY_HOLD_MS 400u       /* triangle or diamond held, not clicked */
#define TRACKS 5u              /* the synth tracks 1-4, the drums */
#define TRACK_CARD_MS 450u     /* the track's card after a turn (first guess) */

static tiles_op_mode_t s_track_layout[5] = {OP_MODE_MELODIC, OP_MODE_MELODIC, OP_MODE_MELODIC, OP_MODE_MELODIC,
                                            OP_MODE_DECK};
static int s_nav_pending = NAV_NONE; /* the screen letting go of shift lands on */
static int s_nav_from;               /* the card the sweep leaves */
static bool s_nav_forward;
static uint32_t s_nav_turn_ms;
static bool s_track_card;
static uint32_t s_track_card_ms;
static bool s_triangle_held_fired;
static uint32_t s_triangle_down_ms;
static bool s_diamond_held_fired;

static bool is_layout(tiles_op_mode_t mode) {
    return mode == OP_MODE_MELODIC || mode == OP_MODE_CHORD || mode == OP_MODE_GUITAR || mode == OP_MODE_HARMONY ||
           mode == OP_MODE_BOUNCE || mode == OP_MODE_RIPPLES || mode == OP_MODE_SAND || mode == OP_MODE_ORBITS ||
           mode == OP_MODE_CRADLE || mode == OP_MODE_ARP;
}

static void nav_remember_layout(tiles_op_mode_t mode) {
    uint8_t t = tiles_deck_mode_track();
    if (tiles_device_mode_is_standalone() && is_layout(mode) && t < 4u) {
        s_track_layout[t] = mode;
    }
}

static void sound_menu_open(bool effects); /* below */
static void sound_menu_close(void);
static void nav_idle(void);
static void set_active_mode(tiles_op_mode_t mode);

static int nav_screen_now(void) {
    if (tiles_sound_menu_is_open()) {
        return tiles_sound_menu_is_effects() ? NAV_EFFECTS : NAV_SOUND;
    }
    if (s_active_mode == OP_MODE_DECK) {
        uint8_t sc = tiles_deck_mode_screen();
        return sc == TILES_DECK_SCREEN_MIX     ? NAV_MIX
               : sc == TILES_DECK_SCREEN_CLOCK ? NAV_CLOCK
               : sc == TILES_DECK_SCREEN_DRUMS ? NAV_PLAY /* the drum track's layout */
                                               : NAV_HOME;
    }
    return NAV_PLAY;
}

/* The underglow under a mode: in standalone's layouts the selected track's
 * colour, red while a take records it (blinking until it starts); in
 * controller mode, the mode's own. True: a layout's. */
static bool glow_rgb(tiles_op_mode_t mode, float rgb[3]) {
    if (!tiles_device_mode_is_standalone() || !is_layout(mode)) {
        slot_underglow(slot_for(mode, s_volca_mode), &rgb[0], &rgb[1], &rgb[2]);
        return false;
    }
    bool blink;
    if (tiles_deck_mode_recording(&blink)) {
        rgb[0] = !blink || (to_ms_since_boot(get_absolute_time()) / 200u) % 2u ? 1.0f : 0.1f;
        rgb[1] = rgb[2] = 0.0f;
    } else {
        tiles_deck_mode_track_rgb(tiles_deck_mode_track(), rgb);
    }
    return true;
}

/* The same outside standby: melodic, Duet and bass guitar (and what comes
 * back when a menu closes over them). */
static void set_mode_glow(void) {
    float rgb[3];
    (void)glow_rgb(s_active_mode, rgb);
    tiles_lighting_set_mode_underglow(rgb[0], rgb[1], rgb[2]);
}

static void show_deck(uint8_t screen) {
    if (s_active_mode != OP_MODE_DECK) {
        s_deck_keep_screen = true;
        set_active_mode(OP_MODE_DECK);
    }
    tiles_deck_mode_show(screen);
}

/* The selected track in its layout (the drum track: the drum sequencer). */
static void nav_play(void) {
    sound_menu_close();
    uint8_t t = tiles_deck_mode_track();
    if (t >= 4u) {
        show_deck(TILES_DECK_SCREEN_DRUMS);
    } else if (s_active_mode != s_track_layout[t]) {
        set_active_mode(s_track_layout[t]);
    }
}

static void nav_go(int screen) {
    switch (screen) {
    case NAV_PLAY:
        nav_play();
        break;
    case NAV_HOME:
        sound_menu_close();
        show_deck(TILES_DECK_SCREEN_HOME);
        break;
    case NAV_MIX:
        sound_menu_close();
        show_deck(TILES_DECK_SCREEN_MIX);
        break;
    case NAV_CLOCK:
        sound_menu_close();
        show_deck(TILES_DECK_SCREEN_CLOCK);
        break;
    case NAV_SOUND:
    case NAV_EFFECTS:
        if (tiles_sound_menu_is_open() && tiles_sound_menu_is_effects() != (screen == NAV_EFFECTS)) {
            sound_menu_close();
        }
        if (!tiles_sound_menu_is_open()) {
            sound_menu_open(screen == NAV_EFFECTS);
        }
        break;
    default:
        break;
    }
}

/* Out of a sound menu, back to what was under it; over a layout, the
 * selected track's own (Effects may have changed the track). */
static void nav_menu_done(void) {
    sound_menu_close();
    if (nav_screen_now() == NAV_PLAY) {
        nav_play();
    }
}

/* The encoder's click: that sound, that track. The menus close; Home and
 * Mix go and play the track; elsewhere its card goes. False: nothing was
 * being picked. */
static bool nav_confirm(void) {
    int screen = nav_screen_now();
    if (screen == NAV_SOUND || screen == NAV_EFFECTS) {
        nav_idle();
        nav_menu_done();
        return true;
    }
    if (screen == NAV_MIX || (screen == NAV_HOME && tiles_deck_mode_screen() == TILES_DECK_SCREEN_HOME)) {
        nav_go(NAV_PLAY);
        return true;
    }
    bool card = s_track_card;
    nav_idle();
    return card;
}

/* Triangle's click: Home (from a tape's steps too), and from Home the
 * selected track in its layout. */
static void nav_home_toggle(void) {
    bool home = nav_screen_now() == NAV_HOME && tiles_deck_mode_screen() == TILES_DECK_SCREEN_HOME;
    nav_go(home ? NAV_PLAY : NAV_HOME);
}

static void nav_tempo(float delta_bpm) {
    float bpm = 60000.0f / tiles_midi_clock_get_ms_per_beat() + delta_bpm;
    (void)tiles_midi_clock_set_bpm(roundf(bpm * 10.0f) / 10.0f); /* to the tenth, both ways */
    tiles_deck_mode_clock_turned();
}

/* The next track (after the drums, the first), starting nothing. Playing,
 * it comes up in its own layout. */
static void nav_track(int16_t detents) {
    bool blink;
    if (tiles_deck_mode_recording(&blink)) {
        return; /* a take keeps its track */
    }
    int screen = nav_screen_now();
    int t = ((int)tiles_deck_mode_track() + detents) % (int)TRACKS;
    tiles_deck_mode_select_track((uint8_t)(t < 0 ? t + (int)TRACKS : t));
    if (screen == NAV_PLAY && nav_screen_now() == NAV_PLAY) { /* not when a tape's steps opened */
        nav_play();
    }
    tiles_sound_menu_set_track(tiles_deck_mode_track()); /* only while it's open */
    /* Home and Mix show it on their own columns. */
    if (screen != NAV_MIX && !(screen == NAV_HOME && tiles_deck_mode_screen() == TILES_DECK_SCREEN_HOME)) {
        s_track_card = true;
        s_track_card_ms = to_ms_since_boot(get_absolute_time());
        tiles_lighting_set_preview_active(true);
    }
}

/* The track's card: the tracks on the columns they have on Home and Mix,
 * this one lit. */
static void track_card_render(void) {
    for (uint8_t c = 0; c < TILES_GRID_MAX_COL; c++) {
        float rgb[3] = {0.0f, 0.0f, 0.0f};
        if (c < TRACKS) {
            tiles_deck_mode_track_rgb(c, rgb);
        }
        float level = c == tiles_deck_mode_track() ? 1.0f : NAV_CARD_DIM;
        for (uint8_t r = 1u; r <= TILES_GRID_MAX_ROW; r++) {
            tiles_lighting_set_preview_pad_rgb(board_pad_for_row_col(r, (uint8_t)(c + 1u)), rgb[0] * level,
                                               rgb[1] * level, rgb[2] * level);
        }
    }
}

/* A screen's colour on its preview card. */
static void nav_screen_rgb(int screen, float rgb[3]) {
    uint8_t t = tiles_deck_mode_track();
    if (screen == NAV_PLAY && t < 4u) {
        slot_underglow(slot_for(s_track_layout[t], false), &rgb[0], &rgb[1], &rgb[2]);
    } else if (screen == NAV_SOUND || screen == NAV_EFFECTS) {
        tiles_sound_menu_rgb(screen == NAV_EFFECTS, rgb);
    } else {
        tiles_deck_mode_screen_rgb(screen == NAV_PLAY    ? TILES_DECK_SCREEN_DRUMS
                                   : screen == NAV_HOME  ? TILES_DECK_SCREEN_HOME
                                   : screen == NAV_CLOCK ? TILES_DECK_SCREEN_CLOCK
                                                         : TILES_DECK_SCREEN_MIX,
                                   rgb);
    }
}

/* The preview: a screen a column, Play to Clock from the left. A turn's
 * sweep crosses the grid in the next screen's colour, leaving its card:
 * its column lit, the rest dim. */
static void nav_preview_render(uint32_t now) {
    float to[3], from[3];
    nav_screen_rgb(s_nav_pending, to);
    nav_screen_rgb(s_nav_from, from);
    uint32_t age = now - s_nav_turn_ms;
    for (uint8_t c = 0; c < (uint8_t)NAV_SCREENS; c++) {
        uint32_t at = NAV_SWEEP_COL_MS * (s_nav_forward ? c : (uint8_t)NAV_SCREENS - 1u - c);
        bool reached = age >= at;
        const float *rgb = reached ? to : from;
        float level = c == (uint8_t)(reached ? s_nav_pending : s_nav_from) ? 1.0f : NAV_CARD_DIM;
        if (reached && age - at < NAV_SWEEP_FADE_MS) {
            level += (1.0f - level) * (1.0f - (float)(age - at) / (float)NAV_SWEEP_FADE_MS);
        }
        for (uint8_t r = 1u; r <= TILES_GRID_MAX_ROW; r++) {
            tiles_lighting_set_preview_pad_rgb(board_pad_for_row_col(r, (uint8_t)(c + 1u)), rgb[0] * level,
                                               rgb[1] * level, rgb[2] * level);
        }
    }
}

/* Navigation can't run (a menu, Settings, sleep, controller mode):
 * the preview goes. */
static void nav_idle(void) {
    if (s_nav_pending != NAV_NONE || s_track_card) {
        s_nav_pending = NAV_NONE;
        s_track_card = false;
        tiles_lighting_set_preview_active(false);
    }
}

static void nav_scan(void) {
    bool shift = tiles_controls_shift();
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (!shift && s_nav_pending != NAV_NONE) {
        int to = s_nav_pending;
        nav_idle();
        if (to != nav_screen_now()) {
            nav_go(to);
        }
    }
    int16_t e = tiles_controls_take_turns(TILES_CONTROL_ENC);
    if (e != 0) {
        if (shift) {
            tiles_controls_shift_used();
            int from = s_nav_pending != NAV_NONE ? s_nav_pending : nav_screen_now();
            int next = (from + e) % (int)NAV_SCREENS;
            s_nav_from = from;
            s_nav_pending = next < 0 ? next + (int)NAV_SCREENS : next;
            s_nav_forward = e > 0;
            s_nav_turn_ms = now;
            tiles_lighting_set_preview_active(true);
        } else if (s_active_mode == OP_MODE_DECK && tiles_deck_mode_step_held()) {
            tiles_deck_mode_turn_step(e);
        } else if (nav_screen_now() == NAV_CLOCK) {
            nav_tempo((float)e);
        } else if (nav_screen_now() == NAV_SOUND) {
            tiles_sound_menu_turn(e, now);
        } else if (nav_screen_now() == NAV_PLAY && s_active_mode == OP_MODE_DECK && tiles_deck_mode_drum_held()) {
            tiles_drum_kit_turn_tune(e);
        } else {
            nav_track(e);
        }
    }
    if (tiles_controls_take_click() && nav_confirm()) {
        tiles_controls_click_used();
    }
    if (s_nav_pending != NAV_NONE) {
        s_track_card = false;
        nav_preview_render(now);
    } else if (s_track_card && now - s_track_card_ms >= TRACK_CARD_MS) {
        nav_idle();
    } else if (s_track_card) {
        track_card_render();
    }
}

static void set_active_mode(tiles_op_mode_t mode) {
    if (mode == OP_MODE_SONG) {
        mode = OP_MODE_MELODIC; /* Song mode was removed: a saved one comes up melodic */
    }
    if (tiles_device_mode_is_standalone() && (mode == OP_MODE_SEQUENCER || mode == OP_MODE_DRUM || mode == OP_MODE_SCENE_LAUNCH)) {
        mode = OP_MODE_MELODIC; /* controller mode's: their state shares the effects' memory */
    }
    sound_menu_close();
    if (tiles_device_mode_is_standalone() && is_layout(mode) && tiles_deck_mode_track() >= 4u) {
        /* A layout picked on the drum track is a synth track's. */
        tiles_deck_mode_select_track(tiles_deck_mode_synth_track());
    }
    if (mode != s_active_mode) {
        tiles_fx_set(tiles_fx_get()); /* the last mode's light, gone */
    }
    if (s_seq_capture_mode_active && mode != OP_MODE_SEQUENCER) {
        /* Leaving the sequencer (e.g. via the mode menu) ends sequencer capture. */
        seq_capture_mode_exit();
    }
    /* Leaving the sequencer does NOT stop it: patterns keep playing in the
     * background (seq_advance_clock() runs every scan). Chord notes do end
     * when leaving chord mode. */
    if (s_active_mode == OP_MODE_CHORD && mode != OP_MODE_CHORD) {
        chord_end_all_notes();
    }
    if (mode != OP_MODE_SEQUENCER) {
        /* Same for the sequencer's step edit and pattern bank. */
        s_seq_edit_mode = OP_SEQ_EDIT_NONE;
        s_pattern_bank_visible = false;
    }
    if (s_active_mode == OP_MODE_SCENE_LAUNCH && mode != OP_MODE_SCENE_LAUNCH) {
        scene_launch_leave();
    }
    if (s_active_mode == OP_MODE_DRUM && mode != OP_MODE_DRUM) {
        /* Ends drums held on the pads; the beat keeps playing. */
        tiles_drum_seq_leave();
    }
    if (s_active_mode == OP_MODE_HARMONY && mode != OP_MODE_HARMONY) {
        tiles_harmony_leave();
    }
    if ((mode == OP_MODE_ARP) != tiles_arp_is_on()) {
        tiles_arp_set_on(mode == OP_MODE_ARP);
    }
    if (s_active_mode == OP_MODE_DECK && mode != OP_MODE_DECK) {
        tiles_deck_mode_leave();
    }
    s_active_mode = mode;
    nav_remember_layout(mode);
    if (mode == OP_MODE_DECK) {
        if (!s_deck_keep_screen) {
            tiles_deck_mode_home(); /* picked from the menu, or at boot: its home */
        }
        s_deck_keep_screen = false;
        tiles_deck_mode_enter();
    }
    if (mode == OP_MODE_SEQUENCER) {
        seq_start();
    }
    if (mode == OP_MODE_DRUM) {
        tiles_drum_seq_enter();
    }
    if (mode == OP_MODE_HARMONY) {
        tiles_harmony_enter();
    }
    if (mode == OP_MODE_BOUNCE) {
        tiles_bounce_mode_enter();
    }
    if (phys_kind_of(mode) != TILES_PHYS_NONE) {
        tiles_physics_enter((tiles_phys_kind_t)phys_kind_of(mode));
    }
    /* Modes that draw the whole grid claim standby (mode_owns_standby_grid()). */
    if (mode_owns_standby_grid(mode)) {
        tiles_lighting_set_standby_active(true);
        tiles_buttons_set_standby_active(true);
    } else {
        tiles_lighting_set_standby_active(false);
        tiles_buttons_set_standby_active(false);
    }
    /* Bass guitar mode uses melodic's pipeline; this flag makes note_map play
     * fret notes and lighting draw fret markers. */
    tiles_note_map_set_guitar_mode(mode == OP_MODE_GUITAR);
    /* Chord mode's flag for note_map (which pads are chord pads). Seed touch
     * state from what's touched now, so a finger resting on a chord pad when
     * the mode starts doesn't fire a chord. */
    tiles_note_map_set_chord_mode(mode == OP_MODE_CHORD);
    /* The Layouts menu's layouts are melodic's and Arp's (note_map.h). */
    tiles_note_map_set_layout_enabled(mode == OP_MODE_MELODIC || mode == OP_MODE_ARP);
    if (mode == OP_MODE_CHORD) {
        for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
            s_chord_pad_touched[pad - 1u] = tiles_touch_is_held(pad);
        }
    }
    if (mode == OP_MODE_GUITAR) {
        /* Bass guitar mode takes over "-"/"+" without claiming standby, so turn
         * their LEDs off (octave_control.c repaints them when it gets them back). */
        tiles_buttons_set_override_led(TILES_MINUS_BUTTON_ID, 0.0f);
        tiles_buttons_set_override_led(TILES_PLUS_BUTTON_ID, 0.0f);
    }
    /* Triangle is lit only while the mode menu is open. */
    tiles_buttons_set_override_led(TILES_TRIANGLE_BUTTON_ID, 0.0f);
    s_scene_pending_melodic = false;
    if (mode == OP_MODE_SCENE_LAUNCH || mode == OP_MODE_SEQUENCER || mode == OP_MODE_DRUM ||
        mode == OP_MODE_HARMONY || mode == OP_MODE_BOUNCE || phys_kind_of(mode) != TILES_PHYS_NONE) {
        s_ableton_capture_active = false;
    }
    if (mode == OP_MODE_SCENE_LAUNCH) {
        scene_launch_enter();
    }
    set_mode_glow();
    printf("[op_mode] active mode -> %d\n", (int)mode);
}

/* ---- Sequencer capture (circle + diamond, in the sequencer) --------------
 * Records what you play into the viewed lane at the running tempo; the
 * scale is chromatic meanwhile. Touches play here (the sequencer still
 * owns the grid); a new touch ends the previous note. */
static tiles_scale_mode_t s_seq_capture_prev_scale;
static bool s_seq_capture_prev_pad_touched[TILES_NUM_PADS];
/* Chord pads are captured on their strike edge (s_chord_pad_sounding[]
 * turning true), not the touch edge; this tracks last scan's state. */
static bool s_seq_capture_prev_chord_sounding[TILES_NUM_PADS];
/* Notes for the step being recorded, committed at the next step boundary:
 * touches aimed at one step build a chord (up to 4). count 0 = none. */
static uint8_t s_seq_capture_armed_notes[OP_SEQ_MAX_NOTES_PER_STEP];
static uint8_t s_seq_capture_armed_count;
/* Nearest-step quantization: set at the first touch of a cluster. Past
 * the halfway point of the current step, the touch belongs to the NEXT
 * step (early hits are common). */
static uint8_t s_seq_capture_target_step;
/* Live notes played during capture (a performance, kept separate from
 * scheduled playback state). Several at once, so releasing one finger
 * ends only its own note. */
static uint8_t s_seq_capture_live_pads[OP_SEQ_MAX_NOTES_PER_STEP];
static uint8_t s_seq_capture_live_notes[OP_SEQ_MAX_NOTES_PER_STEP];
static uint8_t s_seq_capture_live_count;

/* Ends the live note `pad` owns, if any. */
static void seq_capture_end_one_sounding_note(uint8_t pad) {
    for (uint8_t i = 0; i < s_seq_capture_live_count; i++) {
        if (s_seq_capture_live_pads[i] != pad) {
            continue;
        }
        part_note_off(s_seq_lane_channel[s_seq_edit_lane], s_seq_capture_live_notes[i], 0u); /* ended by release/exit: release velocity 0 */
        tiles_cv_gate_note_off(s_seq_capture_live_notes[i]);
        tiles_haptics_stop(pad);
        for (uint8_t j = i; (uint8_t)(j + 1u) < s_seq_capture_live_count; j++) {
            s_seq_capture_live_pads[j] = s_seq_capture_live_pads[j + 1u];
            s_seq_capture_live_notes[j] = s_seq_capture_live_notes[j + 1u];
        }
        s_seq_capture_live_count--;
        return;
    }
}

/* Ends every live capture note (exit, or a clean slate). */
static void seq_capture_end_all_sounding_notes(void) {
    for (uint8_t i = 0; i < s_seq_capture_live_count; i++) {
        part_note_off(s_seq_lane_channel[s_seq_edit_lane], s_seq_capture_live_notes[i], 0u); /* ended by exit: release velocity 0 */
        tiles_cv_gate_note_off(s_seq_capture_live_notes[i]);
        tiles_haptics_stop(s_seq_capture_live_pads[i]);
    }
    s_seq_capture_live_count = 0u;
}

/* A tempo from outside or TILES's own; without one no step ever comes. */
static bool clock_has_tempo(uint32_t now_ms) {
    return tiles_midi_clock_tap_tempo_established() || tiles_midi_clock_external_active(now_ms);
}

/* Only called in sequencer mode (handle_diamond_transport() checks). */
static void seq_capture_mode_enter(uint32_t now_ms) {
    /* Close the pattern bank first; the dispatch checks it before capture,
     * so it would otherwise stay on screen over a running capture. */
    if (s_pattern_bank_visible) {
        pattern_bank_exit();
    }
    /* Same for an open per-step edit. */
    if (s_seq_edit_mode != OP_SEQ_EDIT_NONE) {
        edit_exit();
    }
    /* What's already playing on the lane keeps playing: capture layers on top
     * in real time rather than cutting the lane off on entry. */
    s_seq_capture_mode_active = true;
    s_seq_capture_prev_scale = tiles_note_map_get_scale();
    tiles_note_map_set_scale(TILES_SCALE_CHROMATIC);
    s_seq_capture_armed_count = 0u;
    s_seq_capture_live_count = 0u;
    /* Mark the lane running, so the recorded pattern keeps looping after
     * capture ends (capture's own clock only checks the shared clock). */
    s_seq_lane_running[s_seq_edit_lane] = true;
    if (!clock_has_tempo(now_ms)) {
        (void)tiles_midi_clock_restart(); /* nothing moves yet: its own tempo, as "+" */
    }
    tiles_midi_clock_set_running(true);
    /* Quantized start at the next beat, as in seq_start(). */
    s_seq_pending_start[s_seq_edit_lane] = true;
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        s_seq_capture_prev_pad_touched[i] = tiles_touch_is_touched((uint8_t)(i + 1u));
        /* A chord pad already sounding before capture isn't a new strike. */
        s_seq_capture_prev_chord_sounding[i] = s_chord_pad_sounding[i];
    }
    printf("[op_mode] sequencer capture mode -> on (lane %u)\n", (unsigned)s_seq_edit_lane);
}

static void seq_capture_mode_exit(void) {
    if (!s_seq_capture_mode_active) {
        return;
    }
    seq_capture_end_all_sounding_notes();
    s_seq_capture_mode_active = false;
    tiles_note_map_set_scale(s_seq_capture_prev_scale);
    printf("[op_mode] sequencer capture mode -> off\n");
}

static void seq_capture_handle_taps(tiles_midi_clock_state_t clock) {
    uint8_t lane = s_seq_edit_lane;
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        bool touched = tiles_touch_is_touched(pad);
        bool was_touched = s_seq_capture_prev_pad_touched[pad - 1u];
        bool is_chord_pad = tiles_note_map_is_chord_mode_active() && tiles_note_map_is_chord_region_pad(pad);
        /* Chord pads are captured on their real strike, with the notes and
         * velocity handle_chord_pad_taps() resolved; other pads on touch-down. */
        bool chord_strike_edge = is_chord_pad && s_chord_pad_sounding[pad - 1u] && !s_seq_capture_prev_chord_sounding[pad - 1u];
        if ((touched && !was_touched && !is_chord_pad) || chord_strike_edge) {
            /* A new touch sounds alongside held notes (a cluster), not cutting them
             * off. */
            uint8_t notes[OP_SEQ_MAX_NOTES_PER_STEP];
            uint8_t note_count;
            uint8_t velocity;
            if (is_chord_pad) {
                note_count = (OP_SEQ_MAX_NOTES_PER_STEP < OP_CHORD_NUM_VOICES) ? OP_SEQ_MAX_NOTES_PER_STEP
                                                                                 : OP_CHORD_NUM_VOICES;
                for (uint8_t i = 0; i < note_count; i++) {
                    notes[i] = s_chord_pad_notes[pad - 1u][i];
                }
                velocity = s_chord_pad_last_velocity[pad - 1u];
            } else {
                notes[0] = tiles_note_map_get_note(pad);
                note_count = 1u;
                velocity = OP_SEQ_VELOCITY;
            }
            tiles_midi_out_batch_begin(); /* ends below, then the haptic (an I2C write) */
            for (uint8_t i = 0; i < note_count; i++) {
                part_note_on(s_seq_lane_channel[lane], notes[i], velocity);
                tiles_cv_gate_note_on(notes[i], velocity);
                if (s_seq_capture_live_count < OP_SEQ_MAX_NOTES_PER_STEP) {
                    s_seq_capture_live_pads[s_seq_capture_live_count] = pad;
                    s_seq_capture_live_notes[s_seq_capture_live_count] = notes[i];
                    s_seq_capture_live_count++;
                }
            }
            /* Nearest-step target (see s_seq_capture_target_step). Before the
             * quantized start resolves the timing is meaningless, but that pending
             * cluster is discarded when the start resolves anyway. */
            uint8_t length = active_pattern()->length;
            if (length < 1u) {
                length = 1u;
            }
            uint32_t elapsed_in_step = clock.pulse_count - s_seq_step_started_at_pulse[lane];
            bool nearest_is_next_step = (elapsed_in_step * 2u) >= OP_SEQ_CLOCKS_PER_STEP;
            uint8_t target =
                nearest_is_next_step ? (uint8_t)((s_seq_current_step[lane] + 1u) % length) : s_seq_current_step[lane];
            /* Same target: add to the cluster. New target: start a fresh cluster. */
            if (s_seq_capture_armed_count == 0u || s_seq_capture_target_step != target) {
                s_seq_capture_target_step = target;
                s_seq_capture_armed_count = 0u;
            }
            for (uint8_t i = 0; i < note_count; i++) {
                if (s_seq_capture_armed_count < OP_SEQ_MAX_NOTES_PER_STEP) {
                    s_seq_capture_armed_notes[s_seq_capture_armed_count] = notes[i];
                    s_seq_capture_armed_count++;
                }
            }
        } else if (!touched && was_touched) {
            seq_capture_end_one_sounding_note(pad);
        }
        s_seq_capture_prev_pad_touched[pad - 1u] = touched;
        s_seq_capture_prev_chord_sounding[pad - 1u] = is_chord_pad && s_chord_pad_sounding[pad - 1u];
    }
}

/* Capture's own clock handling, separate from seq_advance_clock() (which
 * replays steps; this records them). Uses the same per-lane playhead
 * fields for the viewed lane, so no parallel copy exists. */
static void seq_capture_advance_clock(tiles_midi_clock_state_t clock) {
    uint8_t lane = s_seq_edit_lane;
    if (clock.start_edge) {
        s_seq_current_step[lane] = 0u;
        s_seq_step_started_at_pulse[lane] = clock.pulse_count;
        s_seq_capture_armed_count = 0u;
        s_seq_pending_start[lane] = false;
        return;
    }
    /* No early return when the clock isn't running: with external clock and
     * the DAW stopped that blocked every commit. pulse_count still advances. */
    if (s_seq_pending_start[lane]) {
        /* Nearest-beat pending start, as in seq_advance_clock(). */
        uint32_t phase_in_beat = clock.pulse_count % OP_CLOCK_PULSES_PER_BEAT;
        if (phase_in_beat * 2u >= OP_CLOCK_PULSES_PER_BEAT) {
            return;
        }
        s_seq_pending_start[lane] = false;
        uint32_t steps_in = phase_in_beat / OP_SEQ_CLOCKS_PER_STEP;
        s_seq_current_step[lane] = (uint8_t)(steps_in % active_pattern()->length);
        s_seq_step_started_at_pulse[lane] = clock.pulse_count - phase_in_beat + steps_in * OP_SEQ_CLOCKS_PER_STEP;
        s_seq_capture_armed_count = 0u;
        return;
    }

    uint32_t elapsed = clock.pulse_count - s_seq_step_started_at_pulse[lane];
    if (elapsed < OP_SEQ_CLOCKS_PER_STEP) {
        return;
    }
    uint32_t steps_to_advance = elapsed / OP_SEQ_CLOCKS_PER_STEP;
    s_seq_step_started_at_pulse[lane] += steps_to_advance * OP_SEQ_CLOCKS_PER_STEP;

    /* Commit the cluster only into the step it was aimed at (a late touch
     * targets the next step and waits). Additive: steps nobody played this
     * pass keep what they had; capture never clears the rest of the pattern. */
    op_seq_pattern_t *pat = active_pattern();
    if (s_seq_capture_armed_count > 0u && s_seq_capture_target_step == s_seq_current_step[lane]) {
        uint8_t step = s_seq_current_step[lane];
        uint8_t count = s_seq_capture_armed_count;
        if (count > OP_SEQ_MAX_NOTES_PER_STEP) {
            count = OP_SEQ_MAX_NOTES_PER_STEP;
        }
        pat->step_armed[step] = true;
        pat->step_pitch_override[step] = true;
        for (uint8_t i = 0; i < count; i++) {
            pat->step_notes[step][i] = s_seq_capture_armed_notes[i];
        }
        pat->step_note_count[step] = count;
        s_seq_capture_armed_count = 0u;
    }

    uint8_t length = pat->length;
    if (length < 1u) {
        length = 1u;
    }
    uint8_t new_step = (uint8_t)((s_seq_current_step[lane] + steps_to_advance) % length);
    /* Play the lane while capturing: seq_enter_step() ends the previous note
     * and fires whatever the new step holds (probability and ratchet
     * included), so earlier passes are audible under the new take. */
    seq_enter_step(lane, new_step);
}

/* Capture view: melodic colouring (chromatic), recorded steps dim red,
 * playhead pulsing magenta. */
static void render_seq_capture(uint32_t now_ms, float beat_flash_level) {
    float pulse = menu_selected_pulse_level(now_ms);
    op_seq_pattern_t *pat = active_pattern();
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        /* In the 4x4 layout, pads outside the step grid still play notes and get
         * note coloring; only the step highlights need a real step. */
        uint8_t step = 0u;
        bool has_step = seq_step_for_pad(pat, pad, &step);
        bool is_current_step = has_step && (step == s_seq_current_step[s_seq_edit_lane]) && step < pat->length;
        bool is_armed = has_step && step < pat->length && pat->step_armed[step];
        bool is_live = false;
        for (uint8_t i = 0; i < s_seq_capture_live_count; i++) {
            if (s_seq_capture_live_pads[i] == pad) {
                is_live = true;
                break;
            }
        }
        if (is_live) {
            tiles_lighting_set_standby_pad_rgb(pad, 1.0f, 1.0f, 1.0f);
        } else if (is_current_step) {
            tiles_lighting_set_standby_pad_rgb(pad, OP_MENU_MELODIC_R * pulse, OP_MENU_MELODIC_G * pulse,
                                                OP_MENU_MELODIC_B * pulse);
        } else if (is_armed) {
            tiles_lighting_set_standby_pad_rgb(pad, OP_SEQ_DIM_RED_LEVEL, 0.0f, 0.0f);
        } else if (tiles_note_map_is_root_pad(pad)) {
            tiles_lighting_set_standby_pad_rgb(pad, OP_MENU_MELODIC_R, OP_MENU_MELODIC_G, OP_MENU_MELODIC_B);
        } else if (tiles_note_map_is_natural_pad(pad)) {
            tiles_lighting_set_standby_pad_rgb(pad, OP_SCALE_AVAILABLE_LEVEL, OP_SCALE_AVAILABLE_LEVEL,
                                                OP_SCALE_AVAILABLE_LEVEL);
        } else {
            tiles_lighting_set_standby_pad_rgb(pad, 0.0f, 0.0f, 0.0f);
        }
    }
    for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
        float level = col == TILES_DIAMOND_BUTTON_COL  ? pulse
                      : col == TILES_CIRCLE_BUTTON_COL ? beat_flash_level
                                                       : 0.0f;
        tiles_buttons_set_standby_led(board_button_for_col(col), level);
    }
    mode_underglow();
}

/* Past half picks a mode, but the menu closes only once every pad is up,
 * or that touch would play a note in the new mode. */
static void handle_menu_taps(void) {
    bool any_touched = false;
    for (uint8_t row = TILES_GRID_MIN_ROW + 1u; row <= TILES_GRID_MAX_ROW; row++) {
        for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
            uint8_t pad = board_pad_for_row_col(row, col);
            bool touched = tiles_touch_is_touched(pad);
            if (touched) {
                any_touched = true;
            }
            if (touched && !s_menu_prev_pad_touched[pad - 1u]) {
                tiles_haptics_trigger_touch_pulse(pad);
            }
            const menu_slot_t *slot = slot_at(row, col);
            if (!s_menu_pending && slot != NULL && slot_enabled(slot) && touched &&
                (float)tiles_hall_get_depth(pad) > OP_MENU_SELECT_DEPTH_THRESHOLD) {
                s_menu_pending_mode = slot->mode;
                s_menu_pending_volca = slot->volca;
                s_menu_pending = true;
            }
            s_menu_prev_pad_touched[pad - 1u] = touched;
        }
    }
    if (s_menu_pending && !any_touched) {
        tiles_op_mode_t mode = s_menu_pending_mode;
        s_menu_pending = false;
        menu_exit();
        if (mode == OP_MODE_DECK) {
            nav_play(); /* the drum track's sequencer */
            return;
        }
        if (mode == OP_MODE_DRUM) {
            set_volca(s_menu_pending_volca);
        }
        set_active_mode(mode);
    }
}

/* ---- Triangle (+ circle), diamond transport, top-level scan ------------- */

/* Triangle: mode menu. Triangle + circle: the scales, or cancels an open
 * edit or capture. Circle is latched during the press; square joining
 * means the game combo. */
static void handle_triangle_click(void) {
    bool held = tiles_button_is_pressed(TILES_TRIANGLE_BUTTON_ID);
    bool circle_held = tiles_controls_shift(); /* circle, the encoder's push or the computer's */
    bool standalone = tiles_device_mode_is_standalone();
    uint32_t now = to_ms_since_boot(get_absolute_time());

    if (held && !s_triangle_was_held) {
        s_triangle_press_had_conflict = false;
        s_triangle_press_was_shift = false;
        s_triangle_held_fired = false;
        s_triangle_down_ms = now;
    }
    /* Standalone: held, the layout menu opens without waiting for the release. */
    if (standalone && held && !s_triangle_held_fired && !s_triangle_press_was_shift && !s_triangle_press_had_conflict &&
        !circle_held && now - s_triangle_down_ms >= KEY_HOLD_MS) {
        s_triangle_held_fired = true;
        if (!s_menu_visible) {
            menu_enter();
        }
    }
    if (held && tiles_button_is_pressed(TILES_DIAMOND_BUTTON_ID)) {
        /* part of the game-mode 4-button combo, not a click */
        s_triangle_press_had_conflict = true;
    }
    if (held && circle_held) {
        if (tiles_button_is_pressed(TILES_SQUARE_BUTTON_ID)) {
            s_triangle_press_had_conflict = true;
        } else {
            s_triangle_press_was_shift = true;
        }
    }

    if (!held && s_triangle_was_held) {
        if (!s_triangle_press_had_conflict) {
            if (s_triangle_press_was_shift) {
                if (!s_menu_visible) {
                    /* Triangle + circle: the scales in every mode. */
                    if (s_active_mode == OP_MODE_SEQUENCER && s_seq_edit_mode != OP_SEQ_EDIT_NONE) {
                        /* Cancel an open per-step edit (its escape hatch) instead of opening the
                         * picker over it. */
                        edit_exit();
                    } else if (s_active_mode == OP_MODE_BOUNCE && tiles_bounce_mode_is_picking()) {
                        /* Same for Bouncing notes' pitch pick. */
                        tiles_bounce_mode_cancel_pick();
                    } else if (s_active_mode == OP_MODE_DRUM) {
                        /* Drums follow no scale: circle + triangle shows the other page of
                         * steps instead. */
                        tiles_drum_seq_flip_page();
                    } else if (s_seq_capture_mode_active) {
                        /* Same for sequencer capture. */
                        seq_capture_mode_exit();
                    } else {
                        tiles_expression_control_open_scale();
                    }
                }
            } else if (s_menu_visible && !(standalone && s_triangle_held_fired)) {
                menu_exit();
            } else if (standalone) {
                if (!s_triangle_held_fired) {
                    nav_home_toggle(); /* a click: Home, or back */
                }
            } else {
                /* Plain click opens the menu from any mode. */
                menu_enter();
            }
        }
    }

    s_triangle_was_held = held;
}

/* Diamond outside the sequencer: click = play/stop, hold = arm record (sent
 * on release). Sent as CCs: Realtime Start/Stop only drives Live in
 * external sync. In the sequencer: click = pattern bank. */
#define OP_TRANSPORT_RECORD_ARM_HOLD_MS 2000u
/* Momentary Play/Stop/Record CCs (127 then 0), channel 1, DAW port only:
 * the undefined range transport hardware uses, never a note. The Ableton
 * script listens; other DAWs need a MIDI map. */
#define OP_TRANSPORT_PLAY_CC 102u
#define OP_TRANSPORT_STOP_CC 103u
#define OP_TRANSPORT_RECORD_CC 104u

/* Performance layout (1 = on): diamond click plays, hold records, circle +
 * diamond stops; while Live plays, diamond alone does nothing (the Ableton
 * script matches: DIAMOND_IGNORED_WHILE_PLAYING). 0 = click toggles. */
#define OP_TRANSPORT_SHIFT_STOP 1

static void transport_send_cc(uint8_t cc) {
    tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, cc, 127u);
    tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, cc, 0u);
}

/* Diamond's LED level for the transport. Standby-drawing modes write it
 * themselves (override writes are ignored there). */
static float transport_led_level(uint32_t now_ms) {
    float led_level;
    if (s_diamond_record_armed) {
        led_level = double_blink_on(now_ms) ? 1.0f : 0.0f;
    } else if (s_transport_recording) {
        float phase = (float)now_ms / OP_TRANSPORT_RECORDING_PULSE_PERIOD_MS;
        float raw = 0.5f + 0.5f * sinf(2.0f * OP_MODE_PI * phase);
        led_level = OP_TRANSPORT_RECORDING_PULSE_MIN +
                    (OP_TRANSPORT_RECORDING_PULSE_MAX - OP_TRANSPORT_RECORDING_PULSE_MIN) * raw;
    } else if (tiles_midi_clock_is_running()) {
        led_level = OP_TRANSPORT_LED_PLAYING_LEVEL;
    } else {
        led_level = OP_TRANSPORT_LED_STOPPED_LEVEL;
    }
    return led_level;
}

/* The sound menus draw through standby, like the mode menu; closing hands
 * the pads and keys back unless the mode draws them itself. */
static void sound_menu_open(bool effects) {
    if (s_active_mode == OP_MODE_HARMONY) {
        tiles_harmony_leave(); /* the menu takes the grid: end the held chord */
    }
    tiles_sound_menu_open(effects, tiles_deck_mode_track());
    tiles_lighting_set_standby_active(true);
    tiles_buttons_set_standby_active(true);
}

static void sound_menu_close(void) {
    if (!tiles_sound_menu_is_open()) {
        return;
    }
    tiles_sound_menu_close();
    if (!mode_owns_standby_grid(s_active_mode)) {
        tiles_lighting_set_standby_active(false);
        tiles_buttons_set_standby_active(false);
    }
}

/* Standalone mode outside the sequencer: diamond's click is the sound menu,
 * held the effects menu (services/sound_menu.h; with a drum held, that
 * drum's), no DAW transport. */
static bool diamond_opens_sound_menus(void) {
    return tiles_device_mode_is_standalone() && s_active_mode != OP_MODE_SEQUENCER && !s_ableton_capture_active;
}

static void handle_diamond_transport(uint32_t now_ms) {
    bool held = tiles_button_is_pressed(TILES_DIAMOND_BUTTON_ID);
    /* Standalone: any source of shift (deck.c records with it). */
    bool circle_held = tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID) ||
                       (tiles_device_mode_is_standalone() && tiles_controls_shift());
    bool sequencer_active = (s_active_mode == OP_MODE_SEQUENCER);

    if (held && !s_diamond_was_held) {
        s_diamond_press_had_conflict = false;
        s_diamond_press_start_ms = now_ms;
        s_diamond_record_armed = false;
        s_diamond_press_was_shift = false;
        s_diamond_held_fired = false;
    }
    if (held && tiles_button_is_pressed(TILES_TRIANGLE_BUTTON_ID)) {
        s_diamond_press_had_conflict = true;
    }
    if (held && circle_held) {
        if (tiles_button_is_pressed(TILES_SQUARE_BUTTON_ID)) {
            /* Three of the four game-combo buttons: a conflict, not a shift. */
            s_diamond_press_had_conflict = true;
        } else {
            s_diamond_press_was_shift = true;
        }
    }
    /* Standalone: held, the effects open without waiting for the release. */
    if (held && diamond_opens_sound_menus() && !s_diamond_held_fired && !s_diamond_press_was_shift &&
        !s_diamond_press_had_conflict && now_ms - s_diamond_press_start_ms >= KEY_HOLD_MS) {
        s_diamond_held_fired = true;
        if (!tiles_sound_menu_is_effects()) {
            /* With a drum held, that drum's own. */
            uint8_t drum = tiles_sound_menu_held_drum();
            if (!tiles_sound_menu_is_open() && s_active_mode == OP_MODE_DECK && tiles_deck_mode_drum_held()) {
                drum = tiles_drum_kit_selected();
            }
            nav_go(NAV_EFFECTS);
            tiles_sound_menu_set_drum(drum);
        }
    }
    /* Record arm only outside the sequencer. */
    if (held && !sequencer_active && !diamond_opens_sound_menus() && !s_diamond_press_had_conflict &&
        !s_diamond_press_was_shift && !s_diamond_record_armed &&
        (now_ms - s_diamond_press_start_ms) >= OP_TRANSPORT_RECORD_ARM_HOLD_MS) {
        s_diamond_record_armed = true;
    }

    if (!held && s_diamond_was_held) {
        if (!s_diamond_press_had_conflict) {
            if (sequencer_active) {
                /* Sequencer: circle + diamond = capture, diamond alone = pattern bank. */
                if (s_diamond_press_was_shift) {
                    if (s_seq_capture_mode_active) {
                        seq_capture_mode_exit();
                    } else {
                        seq_capture_mode_enter(now_ms);
                    }
                } else if (s_pattern_bank_visible) {
                    pattern_bank_exit();
                } else {
                    pattern_bank_enter();
                }
            } else if (diamond_opens_sound_menus()) {
                /* A click opens the sounds, or closes either menu; with shift
                 * it records (deck.c). */
                if (s_diamond_held_fired || s_diamond_press_was_shift) {
                    /* the hold has done its job */
                } else if (tiles_sound_menu_is_open()) {
                    nav_menu_done();
                } else {
                    sound_menu_open(false);
                }
            } else if (s_ableton_capture_active && s_diamond_press_was_shift) {
                /* Recording a Live clip from melodic mode (s_ableton_capture_active):
                 * circle + diamond ends it and returns to Ableton mode, in either
                 * transport layout (ending the clip, not stopping the song). */
                scene_end_capture();
            } else if (OP_TRANSPORT_SHIFT_STOP) {
                /* Performance layout (OP_TRANSPORT_SHIFT_STOP). Realtime Start/Stop as
                 * in the toggle layout below; Start only from stopped, so a click
                 * while playing never restarts synced gear. */
                if (s_diamond_press_was_shift) {
                    transport_send_cc(OP_TRANSPORT_STOP_CC);
                    if (!tiles_midi_clock_external_active(now_ms)) {
                        tiles_midi_send_stop();
                    }
                    s_transport_playing = false;
                    s_transport_recording = false;
                } else if (s_diamond_record_armed) {
                    transport_send_cc(OP_TRANSPORT_RECORD_CC);
                    if (!s_transport_playing) {
                        s_transport_recording = true; /* playing: Live ignores it */
                    }
                    s_transport_playing = true;
                } else {
                    transport_send_cc(OP_TRANSPORT_PLAY_CC);
                    if (!s_transport_playing && !tiles_midi_clock_external_active(now_ms)) {
                        tiles_midi_send_start();
                    }
                    s_transport_playing = true;
                }
            } else if (s_active_mode == OP_MODE_SCENE_LAUNCH && s_diamond_press_was_shift) {
                /* Ableton mode: circle + diamond = stop all clips. */
                scene_send_stop_all();
            } else if (s_diamond_press_was_shift) {
                /* Elsewhere circle + diamond does nothing. */
            } else if (s_diamond_record_armed) {
                tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, OP_TRANSPORT_RECORD_CC, 127u);
                tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, OP_TRANSPORT_RECORD_CC, 0u);
                s_transport_playing = true;
                s_transport_recording = true;
            } else if (s_transport_playing || s_transport_recording) {
                /* Stop: CC first. No Realtime Stop/Start while following external clock:
                 * echoing them back confused Live's sync display. */
                tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, OP_TRANSPORT_STOP_CC, 127u);
                tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, OP_TRANSPORT_STOP_CC, 0u);
                if (!tiles_midi_clock_external_active(now_ms)) {
                    tiles_midi_send_stop();
                }
                s_transport_playing = false;
                s_transport_recording = false;
            } else {
                tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, OP_TRANSPORT_PLAY_CC, 127u);
                tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, OP_TRANSPORT_PLAY_CC, 0u);
                if (!tiles_midi_clock_external_active(now_ms)) {
                    tiles_midi_send_start();
                }
                s_transport_playing = true;
            }
        }
        s_diamond_record_armed = false;
        s_diamond_press_was_shift = false;
    }

    if (!sequencer_active) { /* the sequencer's views draw every key */
        /* Transport LED: armed beats recording beats playing. Playing follows the
         * actual clock; s_transport_playing only decides the next click. */
        tiles_buttons_set_override_led(TILES_DIAMOND_BUTTON_ID,
                                       tiles_sound_menu_is_open() ? 1.0f : transport_led_level(now_ms));
    }

    s_diamond_was_held = held;
}

/* Tap tempo on circle, in every controller mode but Show desk: no step edit
 * open, no external clock, no other key or pad with it. Committed on release
 * with the press time, since circle also starts other combos. */
static uint32_t s_circle_press_ms;
static bool s_circle_press_pending_tap;
/* A tempo just tapped or turned: the shift light shows it this long, the
 * clock running or not. */
#define OP_TEMPO_SHOW_MS 3000u
static uint32_t s_tempo_set_ms;
static bool s_tempo_showing;

static void show_tempo(uint32_t now_ms) {
    s_tempo_set_ms = now_ms;
    s_tempo_showing = true;
}

bool tiles_op_mode_tempo_showing(uint32_t now_ms) {
    s_tempo_showing = s_tempo_showing && now_ms - s_tempo_set_ms < OP_TEMPO_SHOW_MS;
    return s_tempo_showing;
}

/* Controller mode's encoder turn, on every page but Show desk: the tempo, a
 * BPM a detent. A clock coming in rules; with shift held it does nothing. */
static void controller_turn(uint32_t now_ms) {
    int16_t e = tiles_controls_take_turns(TILES_CONTROL_ENC);
    if (e == 0 || tiles_controls_shift() || s_active_mode == OP_MODE_SHOW_DESK) {
        return;
    }
    float bpm = roundf(60000.0f / tiles_midi_clock_get_ms_per_beat()) + (float)e;
    if (tiles_midi_clock_set_bpm(fminf(fmaxf(bpm, 20.0f), 300.0f))) {
        show_tempo(now_ms);
    }
}

static bool any_pad_touched(void) {
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        if (tiles_touch_is_touched(pad)) {
            return true;
        }
    }
    return false;
}

static void handle_circle_tap(uint32_t now_ms) {
    bool held = tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID);

    if (held && !s_circle_was_held) {
        s_circle_press_ms = now_ms;
        /* Standalone: circle is the encoder's push (shift); tap tempo is Clock's pad. */
        bool mode_ok = !tiles_device_mode_is_standalone() && s_active_mode != OP_MODE_SHOW_DESK &&
                       (s_active_mode != OP_MODE_SEQUENCER || s_seq_edit_mode == OP_SEQ_EDIT_NONE);
        bool combo_conflict = tiles_button_is_pressed(TILES_DIAMOND_BUTTON_ID) ||
                               tiles_button_is_pressed(TILES_TRIANGLE_BUTTON_ID) ||
                               tiles_button_is_pressed(TILES_SQUARE_BUTTON_ID);
        s_circle_press_pending_tap = mode_ok && !combo_conflict && !tiles_midi_clock_external_active(now_ms);
    }

    if (held && s_circle_press_pending_tap &&
        (tiles_button_is_pressed(TILES_MINUS_BUTTON_ID) || tiles_button_is_pressed(TILES_PLUS_BUTTON_ID) ||
         tiles_button_is_pressed(TILES_DIAMOND_BUTTON_ID) || tiles_button_is_pressed(TILES_TRIANGLE_BUTTON_ID) ||
         tiles_button_is_pressed(TILES_SQUARE_BUTTON_ID) || any_pad_touched())) {
        /* Another button or a pad joined the hold: it's a combo, not a tap. */
        s_circle_press_pending_tap = false;
    }

    if (!held && s_circle_was_held) {
        /* A plain circle release registers the tap. */
        if (s_circle_press_pending_tap) {
            if (tiles_midi_clock_register_tap(s_circle_press_ms)) {
                show_tempo(now_ms);
            }
        }
    }

    s_circle_was_held = held;
}

/* Any sequencer lane, or the drum sequencer: what keeps the shared clock
 * running and the triangle's background pulse on. */
static bool any_lane_running(void) {
    for (uint8_t lane = 0u; lane < OP_SEQ_NUM_LANES; lane++) {
        if (s_seq_lane_running[lane]) {
            return true;
        }
    }
    return tiles_drum_seq_is_running() || tiles_bounce_mode_is_running() || tiles_deck_mode_playing();
}

/* One shared clock (MIDI in, else internal). The first pattern to start
 * starts it; others join on its beat without retriggering; it stops with
 * the last. True if anything but the starting pattern plays. */
static bool others_playing(int lane, bool drums, bool bounce) {
    for (uint8_t l = 0u; l < OP_SEQ_NUM_LANES; l++) {
        if ((int)l != lane && s_seq_lane_running[l]) {
            return true;
        }
    }
    return (!drums && tiles_drum_seq_is_running()) || (!bounce && tiles_bounce_mode_is_running());
}

/* Something plays that the mode shown doesn't show. */
static bool playing_elsewhere(void) {
    int kind = phys_kind_of(s_active_mode);
    for (int k = 0; k < TILES_PHYS_KIND_COUNT; k++) {
        if (k != kind && tiles_physics_is_playing((tiles_phys_kind_t)k)) {
            return true;
        }
    }
    for (uint8_t l = 0u; l < OP_SEQ_NUM_LANES; l++) {
        if (s_seq_lane_running[l] && s_active_mode != OP_MODE_SEQUENCER) {
            return true;
        }
    }
    return tiles_drum_seq_is_running() || (tiles_bounce_mode_is_running() && s_active_mode != OP_MODE_BOUNCE) ||
           tiles_deck_mode_playing();
}

/* Triangle's light, in every mode but drums (its other page): a slow pulse
 * while something plays elsewhere. Only one of the two writes takes: the
 * mode draws through standby, or it doesn't. */
static void render_triangle(uint32_t now_ms) {
    float level = playing_elsewhere() ? background_pattern_pulse_level(now_ms / 33u * 33u) : 0.0f; /* ~30 writes a second */
    tiles_buttons_set_standby_led(TILES_TRIANGLE_BUTTON_ID, level);
    tiles_buttons_set_override_led(TILES_TRIANGLE_BUTTON_ID, level);
}

/* After a stop: the internal clock stops once nothing plays on it. */
static void stop_clock_if_idle(void) {
    if (!any_lane_running()) {
        tiles_midi_clock_set_running(false);
    }
}

/* "-"/"+": sequencer transport and length, bass frets, Ableton panning,
 * with one set of press tracking (the modes are exclusive). */
static void handle_transport_and_length(uint32_t now_ms) {
    bool minus_held = tiles_button_is_pressed(TILES_MINUS_BUTTON_ID);
    bool plus_held = tiles_button_is_pressed(TILES_PLUS_BUTTON_ID);
    bool circle_held = tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID);
    /* Not during a per-step edit or capture (capture uses the same pending
     * start fields; "+" would restart the take). */
    bool active =
        (s_active_mode == OP_MODE_SEQUENCER) && s_seq_edit_mode == OP_SEQ_EDIT_NONE && !s_seq_capture_mode_active;
    bool guitar_active = (s_active_mode == OP_MODE_GUITAR);
    bool scene_launch_active = (s_active_mode == OP_MODE_SCENE_LAUNCH);
    bool drum_active = (s_active_mode == OP_MODE_DRUM);
    bool bounce_active = (s_active_mode == OP_MODE_BOUNCE);
    int phys = phys_kind_of(s_active_mode);
    bool world_active = phys != TILES_PHYS_NONE;

    /* Bouncing notes: circle held first, then "-"/"+" = scroll one lane. */
    if (bounce_active && minus_held && !s_minus_was_held && circle_held) {
        tiles_bounce_mode_scroll(-1);
        s_minus_used_as_combo = true;
    }
    if (bounce_active && plus_held && !s_plus_was_held && circle_held) {
        tiles_bounce_mode_scroll(+1);
        s_plus_used_as_combo = true;
    }

    /* Drums: circle held first, then "-"/"+" = the previous / next 8 drums. */
    if (drum_active && minus_held && !s_minus_was_held && circle_held) {
        tiles_drum_seq_bank_step(-1);
        s_minus_used_as_combo = true;
    }
    if (drum_active && plus_held && !s_plus_was_held && circle_held) {
        tiles_drum_seq_bank_step(+1);
        s_plus_used_as_combo = true;
    }

    if (active && minus_held && !s_minus_was_held && circle_held) {
        op_seq_pattern_t *pat = active_pattern();
        if (pat->length > OP_SEQ_MIN_LENGTH) {
            pat->length--;
        }
        s_minus_used_as_combo = true;
        s_seq_length_flash_ms = now_ms;
    }
    if (active && plus_held && !s_plus_was_held && circle_held) {
        op_seq_pattern_t *pat = active_pattern();
        if (pat->length < OP_SEQ_MAX_LENGTH) {
            pat->length++;
        }
        s_plus_used_as_combo = true;
        s_seq_length_flash_ms = now_ms;
    }

    if (!minus_held && s_minus_was_held) {
        if (active && !s_minus_used_as_combo) {
            /* "-" on the viewed lane only: while playing, pause in place; while
             * already stopped, rewind to step 0 (Live-style double stop). Other lanes
             * are untouched. */
            uint8_t lane = s_seq_edit_lane;
            if (s_seq_lane_running[lane]) {
                s_seq_lane_running[lane] = false;
                s_seq_pending_start[lane] = false;
                stop_clock_if_idle();
            } else {
                s_seq_current_step[lane] = 0u;
                s_seq_note_sounding[lane] = false;
                s_seq_pending_start[lane] = false;
            }
        } else if (world_active && !s_minus_used_as_combo) {
            /* The physics modes: "-" stops everything where it is. */
            tiles_physics_stop((tiles_phys_kind_t)phys);
            stop_clock_if_idle();
        } else if (bounce_active && !s_minus_used_as_combo) {
            /* Bouncing notes: "-" stops in place; "-" again drops every ball back
             * to its top. */
            if (tiles_bounce_mode_is_running()) {
                tiles_bounce_mode_pause();
                stop_clock_if_idle();
            } else {
                tiles_bounce_mode_rewind();
            }
        } else if (drum_active && !s_minus_used_as_combo) {
            /* Drums: "-" pauses in place; "-" again rewinds (as the sequencer). */
            if (tiles_drum_seq_is_running()) {
                tiles_drum_seq_pause();
                stop_clock_if_idle();
            } else {
                tiles_drum_seq_rewind();
            }
        } else if (guitar_active) {
            /* Bass guitar: one fret per press. */
            uint8_t offset = tiles_note_map_get_guitar_fret_offset();
            if (offset > 0u) {
                tiles_note_map_set_guitar_fret_offset((uint8_t)(offset - 1u));
            }
        } else if (scene_launch_active) {
            /* Ableton mode: "-"/"+" pan the 5 visible track columns by one track. */
            if (s_scene_track_offset > 0u) {
                s_scene_track_offset--;
                scene_send_track_offset(s_scene_track_offset);
            }
        }
        s_minus_used_as_combo = false;
    }
    if (!plus_held && s_plus_was_held) {
        /* No clock coming in, and nothing else playing or no tempo to play it
         * (a clock that went away): this pattern starts the internal clock.
         * Otherwise it joins the clock that runs. */
        bool first = !tiles_midi_clock_external_active(now_ms) &&
                     (!clock_has_tempo(now_ms) ||
                      !others_playing(active ? (int)s_seq_edit_lane : -1, drum_active, bounce_active));
        if (active && !s_plus_used_as_combo && first) {
            /* Play starts NOW as beat 1, not quantized: the internal clock
             * restarts (a Start), with nothing else on it to retrigger. */
            uint8_t lane = s_seq_edit_lane;
            s_seq_lane_running[lane] = true;
            s_seq_pending_start[lane] = false;
            (void)tiles_midi_clock_restart();
        } else if (active && !s_plus_used_as_combo) {
            uint8_t lane = s_seq_edit_lane;
            if (s_seq_lane_running[lane]) {
                /* "+" while playing: restart from step 0 at the next beat. */
                s_seq_pending_start[lane] = true;
                s_seq_pending_restart[lane] = true;
            } else {
                /* "+" while stopped: resume where the playhead is (step 0 after a
                 * double stop), quantized to the next beat. Also starts the shared
                 * clock (no-op if already running). */
                s_seq_lane_running[lane] = true;
                tiles_midi_clock_set_running(true);
                s_seq_pending_start[lane] = true;
                s_seq_pending_restart[lane] = false;
            }
        } else if (world_active && !s_plus_used_as_combo) {
            /* "+" carries on, a whole number of beats after the stop. */
            tiles_physics_play((tiles_phys_kind_t)phys);
            if (!tiles_device_mode_is_standalone() && clock_has_tempo(now_ms)) {
                /* "-" stopped it. (Standalone's is the song's: running, a take gets no count-in.) */
                tiles_midi_clock_set_running(true);
            }
        } else if (bounce_active && !s_plus_used_as_combo && first) {
            /* Every ball lands now, the clock started with it. */
            tiles_bounce_mode_start(true);
            (void)tiles_midi_clock_restart();
        } else if (bounce_active && !s_plus_used_as_combo) {
            /* Joining the running clock (external or another pattern's): the
             * balls drop on its next beat, on its grid. */
            tiles_bounce_mode_start_on_beat();
            tiles_midi_clock_set_running(true);
        } else if (drum_active && !s_plus_used_as_combo && first) {
            /* Drums first: step 1 now, the clock started with it (as in the
             * sequencer). */
            tiles_drum_seq_start(true);
            (void)tiles_midi_clock_restart();
        } else if (drum_active && !s_plus_used_as_combo) {
            /* Drums joining the running clock: "+" while playing restarts from
             * step 1 at the next beat; while stopped resumes at the nearest beat
             * (locked: both join on the song's step). */
            if (tiles_drum_seq_is_running()) {
                tiles_drum_seq_start(true);
            } else {
                tiles_drum_seq_start(false);
                tiles_midi_clock_set_running(true);
            }
        } else if (guitar_active) {
            /* set_guitar_fret_offset() clamps. */
            tiles_note_map_set_guitar_fret_offset((uint8_t)(tiles_note_map_get_guitar_fret_offset() + 1u));
        } else if (scene_launch_active) {
            if (s_scene_track_offset < OP_SCENE_MAX_TRACKS - OP_SCENE_TRACK_COL_MAX) {
                s_scene_track_offset++;
                scene_send_track_offset(s_scene_track_offset);
            }
        }
        s_plus_used_as_combo = false;
    }

    s_minus_was_held = minus_held;
    s_plus_was_held = plus_held;
}

/* One flash per quarter note, whichever source drives the clock. */
static float compute_beat_flash_level(uint32_t now_ms, tiles_midi_clock_state_t clock) {
    if (!clock.running) {
        return 0.0f;
    }
    uint32_t beat_index = clock.pulse_count / OP_CLOCK_PULSES_PER_BEAT;
    if (beat_index != s_last_beat_index) {
        s_last_beat_index = beat_index;
        s_beat_flash_start_ms = now_ms;
    }
    if ((now_ms - s_beat_flash_start_ms) < OP_BEAT_FLASH_DURATION_MS) {
        return OP_BEAT_FLASH_LEVEL;
    }
    return 0.0f;
}


/* Ableton mode functions, defined below. scene_launch_init() registers its
 * SysEx callback (see tiles_op_mode_init()). */
static void scene_launch_init(void);
static bool handle_scene_launch_taps(uint32_t now_ms);
static void render_scene_launch(uint32_t now_ms);

/* ---- Melodic echo: an incoming melody on the pads -------------------------
 * From the TILES DISPLAY Max for Live device. Channel 2 = layer 1 (soft
 * red), others = layer 0 (green), independent. Tracked in every mode,
 * shown only in melodic. */
static uint32_t s_incoming_note_sounding[TILES_OP_MODE_ECHO_LAYERS][128u / 32u]; /* a bit a note */
/* Each note's latest Note-On, in 8 ms steps (for lighting's onset flash).
 * Valid while the note is sounding. */
static uint16_t s_incoming_note_on[TILES_OP_MODE_ECHO_LAYERS][128];

/* MIDI channel 2 (nibble 1) = the second TILES DISPLAY. */
#define OP_ECHO_SECONDARY_CHANNEL 1u

static void melodic_echo_on_midi_note(uint8_t channel, uint8_t note, uint8_t velocity, bool note_on,
                                       uint32_t now_ms) {
    (void)velocity;
    uint8_t layer = (channel == OP_ECHO_SECONDARY_CHANNEL) ? 1u : 0u;
    uint32_t *word = &s_incoming_note_sounding[layer][(note & 127u) / 32u], bit = 1u << (note & 31u);
    if (note_on) {
        s_incoming_note_on[layer][note & 127u] = (uint16_t)(now_ms / 8u);
        *word |= bit;
    } else {
        *word &= ~bit;
    }
}

static void melodic_echo_init(void) {
    memset(s_incoming_note_sounding, 0, sizeof(s_incoming_note_sounding));
    tiles_midi_in_register_note_callback(melodic_echo_on_midi_note);
}

/* Includes the melodic-mode check itself (the only use), rather than
 * exporting a separate accessor. */
bool tiles_op_mode_incoming_note_is_sounding(uint8_t layer, uint8_t note) {
    return (s_active_mode == OP_MODE_MELODIC || s_active_mode == OP_MODE_ARP) && layer < TILES_OP_MODE_ECHO_LAYERS &&
           note < 128u && ((s_incoming_note_sounding[layer][note / 32u] >> (note & 31u)) & 1u) != 0u;
}

/* Unsigned subtraction wraps correctly. */
uint32_t tiles_op_mode_incoming_note_age_ms(uint8_t layer, uint8_t note) {
    return (uint16_t)(to_ms_since_boot(get_absolute_time()) / 8u - s_incoming_note_on[layer][note]) * 8u;
}

static bool mode_is_shown(tiles_op_mode_t mode); /* below */

/* The track the physics modes and Bouncing notes play: the selected one
 * while one of them shows, kept while it goes on in the background. */
static uint8_t s_world_track = 3u;

static void route_worlds(void) {
    uint8_t t = tiles_deck_mode_track();
    bool world = s_active_mode == OP_MODE_BOUNCE || phys_kind_of(s_active_mode) != TILES_PHYS_NONE;
    if (world && t < 4u && t != s_world_track) {
        s_world_track = t;
        tiles_audio_engine_set_world_track(t);
    }
}

/* midi_out.c's hook in standalone. */
static void on_live_note(bool on, uint8_t channel, uint8_t note, uint8_t velocity) {
    if (channel != TILES_MIDI_CH_GAME) {
        tiles_deck_mode_live_note(on, channel, note, velocity);
    } else if (!tiles_game_mode_is_active()) {
        tiles_deck_mode_world_note(on, s_world_track, note, velocity);
    }
}

/* The song stopped or played from Home, Mix, Effects or Clock: the balls and
 * the worlds with it. */
static void follow_song(void) {
    static bool s_balls_stopped;
    tiles_deck_song_t song = tiles_deck_mode_take_song_key();
    if (song == TILES_DECK_SONG_NONE) {
        return;
    }
    tiles_physics_set_paused(song == TILES_DECK_SONG_STOP);
    if (song == TILES_DECK_SONG_STOP && tiles_bounce_mode_is_running()) {
        tiles_bounce_mode_pause();
        s_balls_stopped = true;
    } else if (song == TILES_DECK_SONG_PLAY && s_balls_stopped) {
        s_balls_stopped = false;
        tiles_bounce_mode_start(false);
        tiles_midi_clock_set_running(true);
    }
}

/* Standalone, every scan, the sound menus included: the Deck's shift +
 * "-"/"+" wherever you are, the layout a take asks for, and the track on the
 * underglow. */
static void deck_keys(uint32_t now_ms) {
    route_worlds();
    tiles_deck_mode_keys(now_ms, tiles_sound_menu_is_effects() ? TILES_DECK_KEYS_SONG
                                 : mode_is_shown(OP_MODE_DECK) && !tiles_sound_menu_is_open() ? TILES_DECK_KEYS_SCREEN
                                                                                              : TILES_DECK_KEYS_OFF);
    follow_song();
    if (tiles_deck_mode_take_show_request()) {
        nav_play(); /* a take: its track, in its layout */
    }
    set_mode_glow();
}

void tiles_op_mode_init(bool crash_recovered) {
    if (!crash_recovered) {
        s_active_mode = OP_MODE_MELODIC;
        s_volca_mode = false;
    }
    for (uint8_t e = 0; e < TILES_MENU_ENTRY_COUNT; e++) {
        s_menu_entry_enabled[e] = true;
    }
    s_menu_pending_volca = false;
    s_menu_visible = false;
    s_menu_pending = false;
    s_triangle_was_held = false;
    s_triangle_press_had_conflict = false;
    s_triangle_press_was_shift = false;
    s_pattern_bank_visible = false;
    s_diamond_was_held = false;
    s_diamond_press_had_conflict = false;
    s_diamond_press_was_shift = false;
    s_diamond_record_armed = false;
    s_transport_playing = false;
    s_transport_recording = false;
    s_seq_capture_mode_active = false;
    bool controller = !tiles_device_mode_is_standalone();
    s_seq_pattern = tiles_fx_memory_take(sizeof(op_seq_pattern_t) * OP_SEQ_NUM_LANES * OP_SEQ_ALTS_PER_LANE);
    s_seq_blob = tiles_fx_memory_take(TILES_LOG_MAX_PAYLOAD);
    for (uint8_t lane = 0; lane < OP_SEQ_NUM_LANES; lane++) {
        for (uint8_t alt = 0; alt < OP_SEQ_ALTS_PER_LANE; alt++) {
            if (controller) {
                tiles_seq_pattern_reset(&s_seq_pattern[lane][alt]);
            }
            s_pattern_slot_saved[lane][alt] = false;
        }
        if (!crash_recovered || !controller) {
            s_seq_active_alt[lane] = 0u;
            s_seq_lane_running[lane] = false;
        }
        /* One fixed channel per lane (services/midi_channels.h). */
        static const uint8_t SEQ_LANE_CHANNELS[OP_SEQ_NUM_LANES] = {TILES_MIDI_CH_SEQ_LANE_0, TILES_MIDI_CH_SEQ_LANE_1,
                                                                    TILES_MIDI_CH_SEQ_LANE_2, TILES_MIDI_CH_SEQ_LANE_3};
        s_seq_lane_channel[lane] = SEQ_LANE_CHANNELS[lane];
        s_seq_current_step[lane] = 0u;
        s_seq_note_sounding[lane] = false;
        s_seq_step_started_at_pulse[lane] = 0u;
        s_seq_pending_start[lane] = false;
        s_seq_pending_restart[lane] = false;
        s_seq_ratchet_remaining[lane] = 0u;
    }
    s_seq_edit_lane = 0u;
    s_seq_edit_mode = OP_SEQ_EDIT_NONE;
    s_minus_was_held = false;
    s_plus_was_held = false;
    s_minus_used_as_combo = false;
    s_plus_used_as_combo = false;
    s_circle_was_held = false;
    s_circle_press_pending_tap = false;
    s_last_beat_index = 0xFFFFFFFFu;
    s_beat_flash_start_ms = 0u;
    tiles_buttons_set_override_active(TILES_TRIANGLE_BUTTON_ID, true);
    tiles_buttons_set_override_led(TILES_TRIANGLE_BUTTON_ID, 0.0f);
    /* Diamond's LED is the transport indicator (a permanent override, like
     * triangle's). */
    tiles_buttons_set_override_active(TILES_DIAMOND_BUTTON_ID, true);
    tiles_buttons_set_override_led(TILES_DIAMOND_BUTTON_ID, OP_TRANSPORT_LED_STOPPED_LEVEL);
    s_boot_relight_guard_until_ms = to_ms_since_boot(get_absolute_time()) + OP_BOOT_RELIGHT_GUARD_MS;
    /* After the defaults loop: only overwrites slots flash marks as saved. A
     * plain read, fine on every boot. */
    if (controller) {
        pattern_store_load_all();
        seq_autosave_init(crash_recovered);
    }

    /* Drum sequencer: its saved pattern, stopped (running isn't kept across a
     * crash). Controller mode only, as the sequencer. */
    tiles_drum_seq_init(controller && tiles_storage_drum_region_safe() ? tiles_storage_drum_ops() : NULL);
    tiles_drum_seq_set_volca(s_volca_mode);
    tiles_harmony_init();
    tiles_deck_mode_init();
    tiles_play_state_start_mix();
    if (tiles_device_mode_is_standalone()) {
        tiles_midi_out_set_live_note_hook(on_live_note);
        uint8_t t = tiles_deck_mode_track();
        tiles_usb_audio_set_live_track(t < 4u ? t : 1u); /* the layouts play the selected track from the start */
    }
    tiles_bounce_mode_init();
    tiles_physics_init();

    /* Register Ableton mode's SysEx callback (harmless if never used). */
    scene_launch_init();
    /* Register the melodic echo's note callback. */
    melodic_echo_init();

    /* Fresh boot: the mode from before power-off (services/play_state.c). */
    uint8_t saved_mode;
    if (!crash_recovered && tiles_play_state_boot_mode(&saved_mode)) {
        if (saved_mode == OP_PLAY_STATE_VOLCA) {
            set_volca(true);
            set_active_mode(OP_MODE_DRUM);
        } else if (saved_mode == OP_PLAY_STATE_HARMONY || saved_mode == OP_PLAY_STATE_HARMONY_OLD_B) {
            set_active_mode(OP_MODE_HARMONY);
        } else if (saved_mode == OP_PLAY_STATE_BOUNCE) {
            set_active_mode(OP_MODE_BOUNCE);
        } else if (saved_mode == OP_PLAY_STATE_RIPPLES) {
            set_active_mode(OP_MODE_RIPPLES);
        } else if (saved_mode == OP_PLAY_STATE_SAND) {
            set_active_mode(OP_MODE_SAND);
        } else if (saved_mode == OP_PLAY_STATE_ORBITS) {
            set_active_mode(OP_MODE_ORBITS);
        } else if (saved_mode == OP_PLAY_STATE_CRADLE) {
            set_active_mode(OP_MODE_CRADLE);
        } else if (saved_mode == OP_PLAY_STATE_ARP) {
            set_active_mode(OP_MODE_ARP);
        } else if (saved_mode == OP_PLAY_STATE_DECK) {
            set_active_mode(tiles_device_mode_is_standalone() ? OP_MODE_DECK : OP_MODE_MELODIC);
        } else if (saved_mode <= (uint8_t)OP_MODE_DRUM) {
            set_active_mode((tiles_op_mode_t)saved_mode);
        }
    }
    /* Standalone boots into Play, melodic (owner, 2026-11-29); Home is
     * triangle's click away. */
    if (tiles_device_mode_is_standalone() && s_active_mode != OP_MODE_MELODIC) {
        set_active_mode(OP_MODE_MELODIC);
    }

    if (crash_recovered) {
        /* Crash recovery: re-running set_active_mode() with the same mode re-syncs
         * note_map's flags and standby ownership. */
        set_active_mode(s_active_mode);
        for (uint8_t lane = 0; lane < OP_SEQ_NUM_LANES; lane++) {
            if (s_seq_lane_running[lane]) {
                /* Restart the shared clock too: the lane flags survived but the clock's
                 * running flag didn't, and nothing would ever start it. */
                tiles_midi_clock_set_running(true);
                break;
            }
        }
    }
    set_mode_glow(); /* from boot */
}

/* ---- Playback --------------------------------------------------------------
 * Every clock-driven part steps here, from the scan and from
 * tiles_op_mode_playback_tick(), one USB transfer per step for all. Menus
 * don't stop it; a game and deep sleep do. */
static bool s_tick_start_edge; /* a Start the tick stepped on, for the scan's other uses */
/* Another feature had the board last scan (edge: resync when it returns). */
static bool s_other_feature_was_active;
static void resync_after_other_feature(void);
/* The clock as playback last stepped on it: a tick with nothing new skips. */
static uint32_t s_stepped_pulse;
static bool s_stepped_running;

static bool playback_paused(void) {
    return tiles_game_mode_is_active() || tiles_standby_is_deep_sleep();
}

/* The drum grid or the balls are on the pads (their haptics and touches). */
static bool mode_is_shown(tiles_op_mode_t mode) {
    return s_active_mode == mode && !s_menu_visible && !other_feature_owns_input();
}

static void advance_playback(tiles_midi_clock_state_t clock) {
    s_stepped_pulse = clock.pulse_count;
    s_stepped_running = clock.running;
    tiles_midi_out_batch_begin();
    /* Except the lane a capture is recording (seq_capture_advance_clock()). */
    for (uint8_t lane = 0u; lane < OP_SEQ_NUM_LANES; lane++) {
        if (s_seq_capture_mode_active && lane == s_seq_edit_lane) {
            continue;
        }
        /* Crash-recorder trace: which lane (0-3) is being advanced. */
        tiles_debug_trace((char)('0' + lane));
        seq_advance_clock(lane, clock);
    }
    tiles_arp_play(clock);
    tiles_drum_seq_advance(clock, mode_is_shown(OP_MODE_DRUM));
    tiles_bounce_mode_advance(clock, mode_is_shown(OP_MODE_BOUNCE));
    tiles_physics_advance(clock, mode_is_shown(s_active_mode) ? phys_kind_of(s_active_mode) : TILES_PHYS_NONE);
    tiles_deck_mode_advance(clock);
    tiles_midi_out_batch_end();
}

void tiles_op_mode_playback_tick(void) {
    if (playback_paused()) {
        return;
    }
    tiles_midi_clock_state_t clock = tiles_midi_clock_get_state();
    if (clock.start_edge) {
        s_tick_start_edge = true;
    } else if (clock.pulse_count == s_stepped_pulse && clock.running == s_stepped_running) {
        return; /* no new pulse: nothing to step (the scan does the rest) */
    }
    advance_playback(clock);
}

void tiles_op_mode_scan(void) {
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());

    /* The light effect draws over the step grids only: the sequencer's step
     * view and drum/Volca mode (not their menus, edit pages or captures). */
    tiles_lighting_set_grid_effects(
        !s_seq_capture_mode_active &&
        (mode_is_shown(OP_MODE_DRUM) ||
         (mode_is_shown(OP_MODE_SEQUENCER) && !s_pattern_bank_visible && s_seq_edit_mode == OP_SEQ_EDIT_NONE)));

    /* What the next power-up brings back (play_state.h). Before the early
     * return below, so standby (or a game, or transpose) can't hold up a
     * save until the power is pulled. */
    uint8_t saved_mode = (s_active_mode == OP_MODE_DRUM && s_volca_mode) ? OP_PLAY_STATE_VOLCA
                         : s_active_mode == OP_MODE_HARMONY             ? OP_PLAY_STATE_HARMONY
                         : s_active_mode == OP_MODE_BOUNCE              ? OP_PLAY_STATE_BOUNCE
                         : s_active_mode == OP_MODE_RIPPLES             ? OP_PLAY_STATE_RIPPLES
                         : s_active_mode == OP_MODE_SAND                ? OP_PLAY_STATE_SAND
                         : s_active_mode == OP_MODE_ORBITS              ? OP_PLAY_STATE_ORBITS
                         : s_active_mode == OP_MODE_CRADLE              ? OP_PLAY_STATE_CRADLE
                         : s_active_mode == OP_MODE_DECK                ? OP_PLAY_STATE_DECK
                         : s_active_mode == OP_MODE_ARP                 ? OP_PLAY_STATE_ARP
                                                                        : (uint8_t)s_active_mode;
    tiles_ov_service(ov_mode_of(s_active_mode)); /* a mode's own scale, lighting, expression */
    /* Any write pauses the sound, a page too: none while TILES is heard. */
    tiles_play_state_service(now_ms, saved_mode, tiles_midi_clock_is_running(),
                             !any_pad_touched() && tiles_usb_audio_is_quiet());
    tiles_deck_mode_service(now_ms);
    if (tiles_deck_mode_take_idle()) {
        stop_clock_if_idle(); /* the Deck's last tape stopped: asleep or in a menu too */
    }

    /* Boot guard: keep triangle's LED off for a moment (see
     * s_boot_relight_guard_until_ms). A no-op while a menu owns the LED. */
    if (now_ms < s_boot_relight_guard_until_ms) {
        tiles_buttons_set_override_led(TILES_TRIANGLE_BUTTON_ID, 0.0f);
    }

    if (!tiles_device_mode_is_standalone() || s_menu_visible || other_feature_owns_input()) {
        nav_idle();
        if (!tiles_device_mode_is_standalone() && !s_menu_visible && !other_feature_owns_input()) {
            controller_turn(now_ms);
        }
        (void)tiles_controls_take_turns(TILES_CONTROL_ENC); /* turned here, it does nothing later */
    }
    if (other_feature_owns_input()) {
        tiles_controls_void_click();
        /* Keep edge tracking current so a held button or touch isn't read as new
         * when control returns. */
        s_triangle_was_held = tiles_button_is_pressed(TILES_TRIANGLE_BUTTON_ID);
        s_diamond_was_held = tiles_button_is_pressed(TILES_DIAMOND_BUTTON_ID);
        s_circle_was_held = tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID);
        s_minus_was_held = tiles_button_is_pressed(TILES_MINUS_BUTTON_ID);
        s_plus_was_held = tiles_button_is_pressed(TILES_PLUS_BUTTON_ID);
        /* Chords already sounding keep sounding (Settings mid-performance)
         * and end when their pad lifts; a game or deep sleep ends them. */
        if (s_active_mode == OP_MODE_CHORD) {
            if (playback_paused()) {
                chord_end_all_notes();
            } else {
                chord_pads_track_releases();
            }
        }
        if (s_active_mode == OP_MODE_HARMONY) {
            if (playback_paused()) {
                tiles_harmony_leave();
            } else {
                tiles_harmony_track_releases(now_ms);
            }
        }
        s_other_feature_was_active = true;
        if (playback_paused()) {
            /* A game or deep sleep: playback stops here, so a note sounding at
             * that moment would never end (and its haptic would buzz at the
             * sustain floor). End them now; harmless to repeat. */
            for (uint8_t lane = 0u; lane < OP_SEQ_NUM_LANES; lane++) {
                if (s_seq_note_sounding[lane]) {
                    seq_end_current_note(lane);
                }
            }
            tiles_drum_seq_end_all_notes();
            tiles_physics_end_all_notes();
            return;
        }
        /* Settings, transpose or the standby animation: playback keeps
         * time underneath (it froze, then jumped ahead when they closed). */
        s_tick_start_edge = false; /* nothing else here reads it */
        advance_playback(tiles_midi_clock_get_state());
        return;
    }

    if (s_other_feature_was_active) {
        s_other_feature_was_active = false;
        resync_after_other_feature();
    }

    handle_triangle_click();
    handle_diamond_transport(now_ms);
    handle_circle_tap(now_ms);
    if (tiles_device_mode_is_standalone() && !s_menu_visible) {
        nav_scan(); /* the ring also leaves the sound menus */
        deck_keys(now_ms);
    } else {
        tiles_controls_void_click();
    }
    if (tiles_sound_menu_is_open() || s_active_mode == OP_MODE_DECK ||
        (tiles_device_mode_is_standalone() && tiles_deck_mode_owns_keys())) {
        /* "-"/"+" are the menu's (sound_menu.c) or the Deck's (stop and play;
         * with circle its undo and record). */
        s_minus_was_held = tiles_button_is_pressed(TILES_MINUS_BUTTON_ID);
        s_plus_was_held = tiles_button_is_pressed(TILES_PLUS_BUTTON_ID);
        s_minus_used_as_combo = s_minus_was_held; /* still held when they're given back: not a press here */
        s_plus_used_as_combo = s_plus_was_held;
    } else {
        handle_transport_and_length(now_ms);
    }

    /* Fetched once per scan (it clears start_edge); playback and the beat
     * flash share it. A Start a tick already stepped playback on still
     * counts for the rest of the scan. */
    tiles_midi_clock_state_t clock = tiles_midi_clock_get_state();
    bool fresh_start_edge = clock.start_edge;
    clock.start_edge = fresh_start_edge || s_tick_start_edge;
    s_tick_start_edge = false;
    float beat_flash_level = compute_beat_flash_level(now_ms, clock);

    /* Tap tempo's first start also starts the viewed lane, as "+" would. */
    if (s_active_mode == OP_MODE_SEQUENCER && clock.start_edge && clock.source_is_tap_tempo &&
        !s_seq_lane_running[s_seq_edit_lane]) {
        s_seq_lane_running[s_seq_edit_lane] = true;
        tiles_midi_clock_set_running(true);
        s_seq_pending_start[s_seq_edit_lane] = true;
        s_seq_pending_restart[s_seq_edit_lane] = false;
    }
    /* Same for the drum sequencer in drum mode. */
    if (s_active_mode == OP_MODE_BOUNCE && clock.start_edge && clock.source_is_tap_tempo &&
        !tiles_bounce_mode_is_running()) {
        tiles_bounce_mode_start(true);
        tiles_midi_clock_set_running(true);
    }
    if (s_active_mode == OP_MODE_DRUM && clock.start_edge && clock.source_is_tap_tempo &&
        !tiles_drum_seq_is_running()) {
        tiles_drum_seq_start(false);
        tiles_midi_clock_set_running(true);
    }

    /* Anywhere else, with nothing playing, the taps only set the tempo: a
     * clock left running holds back the saves. */
    if (!tiles_device_mode_is_standalone() && clock.start_edge && clock.source_is_tap_tempo && !any_lane_running() &&
        !playing_elsewhere() &&
        (phys_kind_of(s_active_mode) == TILES_PHYS_NONE ||
         !tiles_physics_is_running((tiles_phys_kind_t)phys_kind_of(s_active_mode)))) {
        tiles_midi_clock_set_running(false);
        clock.running = false;
    }

    /* Playback steps here too (and in the ticks between); only the start
     * edge this scan fetched is new to it. */
    tiles_midi_clock_state_t step_clock = clock;
    step_clock.start_edge = fresh_start_edge;
    advance_playback(step_clock);
    /* Right after the advance: they save just after a step starts. Only
     * while TILES's own sound is silent (a write pauses core 1), and an
     * erase, tens of ms, once the clock has stopped too. */
    bool quiet = tiles_usb_audio_is_quiet();
    if (quiet) {
        tiles_drum_seq_persist_service(now_ms, clock.running);
        seq_autosave_service(now_ms, clock.running, any_pad_touched());
    }
    /* Pattern bank saves (erases), once stopped and silent. */
    if (!clock.running && quiet && !any_pad_touched()) {
        if (s_pattern_store_pending) {
            s_pattern_store_pending = false;
            pattern_store_write_all();
        }
    }

    if (s_menu_visible) {
        handle_menu_taps();
        render_menu(now_ms);
        return;
    }

    tiles_sound_menu_scan(now_ms); /* a set's sounds go on loading after it closes */
    if (tiles_sound_menu_take_confirm()) {
        nav_menu_done();
    }
    if (tiles_sound_menu_is_open()) {
        return;
    }

    if (s_active_mode == OP_MODE_SEQUENCER && s_pattern_bank_visible) {
        handle_pattern_bank_taps(now_ms);
        render_pattern_bank(now_ms);
        return;
    }

    if (s_active_mode == OP_MODE_SEQUENCER && s_seq_edit_mode != OP_SEQ_EDIT_NONE) {
        handle_edit_mode(now_ms);
        render_edit_mode(now_ms, clock.running);
        return;
    }

    if (s_seq_capture_mode_active) {
        seq_capture_handle_taps(clock);
        seq_capture_advance_clock(clock);
        /* Sequencer capture has its own handling and view. */
        render_seq_capture(now_ms, beat_flash_level);
        return;
    }

    float glow[3];
    bool tint = glow_rgb(s_active_mode, glow);
    if (s_active_mode == OP_MODE_SEQUENCER) {
        seq_handle_step_taps(now_ms);
        render_sequencer(beat_flash_level, clock.running);
    } else if (s_active_mode == OP_MODE_DRUM) {
        /* Drum mode draws through standby, so it writes diamond's transport
         * LED itself. */
        tiles_drum_seq_handle_input(now_ms);
        tiles_drum_seq_render(now_ms, beat_flash_level, transport_led_level(now_ms), clock.running);
    } else if (s_active_mode == OP_MODE_HARMONY) {
        tiles_harmony_handle_input(now_ms);
        tiles_harmony_render(now_ms, beat_flash_level, transport_led_level(now_ms), glow);
    } else if (s_active_mode == OP_MODE_BOUNCE) {
        tiles_bounce_mode_handle_input(now_ms);
        tiles_bounce_mode_render(now_ms, beat_flash_level, transport_led_level(now_ms), clock.running, glow, tint);
    } else if (phys_kind_of(s_active_mode) != TILES_PHYS_NONE) {
        tiles_phys_kind_t kind = (tiles_phys_kind_t)phys_kind_of(s_active_mode);
        tiles_physics_handle_input(kind, now_ms);
        tiles_physics_render(kind, now_ms, beat_flash_level, transport_led_level(now_ms), glow, tint);
    } else if (s_active_mode == OP_MODE_DECK) {
        tiles_deck_mode_handle_input(now_ms);
        tiles_deck_mode_render(now_ms);
    } else if (s_active_mode == OP_MODE_SHOW_DESK) {
        /* show_link.c draws it: the app's colours, or a dim breath waiting */
    } else if (s_active_mode == OP_MODE_SCENE_LAUNCH) {
        /* True if it just switched modes (Ableton opened melodic mode for a new
         * recording; see s_scene_pending_melodic): skip this frame's render. */
        if (!handle_scene_launch_taps(now_ms)) {
            render_scene_launch(now_ms);
        }
    } else if (s_active_mode == OP_MODE_GUITAR) {
        /* "+" lit while the frets are up the neck ("-" goes back). */
        tiles_buttons_set_override_led(TILES_PLUS_BUTTON_ID,
                                       tiles_note_map_get_guitar_fret_offset() > 0u ? OP_TRANSPORT_LED_LEVEL : 0.0f);
    }
    if (s_active_mode != OP_MODE_DRUM && s_active_mode != OP_MODE_DECK && s_active_mode != OP_MODE_SHOW_DESK) {
        render_triangle(now_ms);
    }
    /* Chord pads bypass owns_pad() and expression.c's gate, so check the
     * menus here: no chords under an open menu. */
    if (s_active_mode == OP_MODE_CHORD && !s_menu_visible && !tiles_sound_menu_is_open()) {
        handle_chord_pad_taps(now_ms);
        chord_pads_pressure();
    }
    /* Bass guitar and chord's melody columns need nothing here: they play and
     * light through expression.c and lighting.c (which read note_map). The
     * chord strip's blue comes from lighting.c too. */
}

bool tiles_op_mode_show_desk_selected(void) {
    return s_active_mode == OP_MODE_SHOW_DESK && !s_menu_visible &&
           !tiles_sound_menu_is_open();
}

bool tiles_op_mode_owns_pad_grid(void) {
    if (tiles_show_link_desk_active()) {
        return true; /* the show desk has every pad (show_link.c) */
    }
    /* Menus and whole-grid modes own every pad. */
    return s_menu_visible || tiles_sound_menu_is_open() ||
           mode_owns_standby_grid(s_active_mode);
}

uint8_t tiles_op_mode_pads_show(void) {
    if (s_menu_visible || tiles_sound_menu_is_open() || tiles_game_mode_is_active() ||
        tiles_expression_control_owns_pad_grid() || tiles_octave_control_is_transpose_active() ||
        tiles_show_link_desk_active()) {
        return 0x80u;
    }
    return s_active_mode == OP_MODE_DECK ? (uint8_t)(0x40u + tiles_deck_mode_screen()) : (uint8_t)s_active_mode;
}

/* Chord mode claims only its 8 strip pads, unless a menu is open, in which
 * case every pad defers to the blanket answer (menu touches mustn't play,
 * which they did before this check). */
bool tiles_op_mode_owns_pad(uint8_t logical_pad) {
    if (tiles_show_link_desk_active()) {
        return true;
    }
    if (s_active_mode == OP_MODE_CHORD && !s_menu_visible && !tiles_sound_menu_is_open()) {
        return tiles_note_map_is_chord_region_pad(logical_pad);
    }
    return tiles_op_mode_owns_pad_grid();
}

/* Wider than owns_pad_grid(): also bass guitar (its notes play, "-"/"+"
 * are frets). */
bool tiles_op_mode_owns_octave_buttons(void) {
    if (tiles_show_link_desk_active()) {
        return true;
    }
    if (tiles_device_mode_is_standalone() && tiles_deck_mode_owns_keys()) {
        return true; /* circle + "-"/"+": the Deck's undo and record */
    }
    return tiles_op_mode_owns_pad_grid() || s_active_mode == OP_MODE_GUITAR;
}

bool tiles_op_mode_melodic_harmonics_may_play(void) {
    return s_active_mode == OP_MODE_MELODIC || s_active_mode == OP_MODE_CHORD;
}

uint8_t tiles_op_mode_number(void) {
    return (uint8_t)s_active_mode;
}

void tiles_op_mode_nav_info(char *out, uint32_t size) {
    static const char *const k_screens[NAV_SCREENS] = {"play", "home", "mix", "sound", "effects", "clock"};
    snprintf(out, size, "nav=%s mode=%u menu=%u track=%u preview=%s", k_screens[nav_screen_now()],
             (unsigned)s_active_mode, s_menu_visible ? 1u : 0u,
             (unsigned)tiles_deck_mode_track() + 1u, s_nav_pending == NAV_NONE ? "-" : k_screens[s_nav_pending]);
}

static const char *mirror_mode(void) {
    switch (s_active_mode) {
    case OP_MODE_CHORD:
        return "duet";
    case OP_MODE_SEQUENCER:
        return "sequencer";
    case OP_MODE_GUITAR:
        return "bass";
    case OP_MODE_SONG:
        return "song";
    case OP_MODE_SCENE_LAUNCH:
        return "ableton";
    case OP_MODE_SHOW_DESK:
        return "show";
    case OP_MODE_DRUM:
        return s_volca_mode ? "volca" : "drums";
    case OP_MODE_HARMONY:
        return "prism";
    case OP_MODE_BOUNCE:
        return "bounce";
    case OP_MODE_RIPPLES:
        return "ripples";
    case OP_MODE_SAND:
        return "sand";
    case OP_MODE_ORBITS:
        return "orbits";
    case OP_MODE_CRADLE:
        return "cradle";
    case OP_MODE_DECK:
        return "deck";
    case OP_MODE_ARP:
        return "arp";
    default:
        return "melodic";
    }
}

void tiles_op_mode_mirror(char *out, uint32_t size, bool keys) {
    bool deck_play = s_active_mode == OP_MODE_DECK && tiles_deck_mode_screen() == TILES_DECK_SCREEN_DRUMS;
    const char *view = s_menu_visible            ? "modes"
                       : tiles_expression_control_shows_scale() ? "scales"
                       : s_pattern_bank_visible  ? "patterns"
                       : tiles_sound_menu_is_open() || s_seq_edit_mode != OP_SEQ_EDIT_NONE || s_seq_capture_mode_active ||
                               (s_active_mode == OP_MODE_DECK && !deck_play)
                           ? "other"
                           : "play";
    /* Pads play the note map's notes, but in the modes that play steps,
     * drums or clips. */
    bool notes = s_active_mode != OP_MODE_SEQUENCER && s_active_mode != OP_MODE_DRUM &&
                 s_active_mode != OP_MODE_SCENE_LAUNCH && s_active_mode != OP_MODE_DECK;
    uint32_t touched = 0u, quarter = 0u;
    char note_hex[TILES_NUM_PADS * 2u + 1u], roles[TILES_NUM_PADS + 1u];
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        uint8_t pad = (uint8_t)(i + 1u);
        bool has = notes && tiles_note_map_pad_has_note(pad);
        touched |= tiles_touch_is_touched(pad) ? 1u << i : 0u;
        quarter |= has && tiles_note_map_get_pad_cents(pad) != 0u ? 1u << i : 0u;
        snprintf(&note_hex[i * 2u], 3, "%02x", has ? tiles_note_map_get_note(pad) : 0xFFu);
        roles[i] = !has                                  ? 'n'
                   : tiles_note_map_is_root_pad(pad)     ? 'r'
                   : tiles_note_map_is_fifth_pad(pad)    ? 'f'
                   : tiles_note_map_is_third_pad(pad)    ? 't'
                   : !tiles_note_map_is_natural_pad(pad) ? 'a'
                                                         : 'n';
    }
    roles[TILES_NUM_PADS] = '\0';
    int n = snprintf(out, size, "MIRROR,%s,%s,%d,%d,%u,%06lx,%s,%06lx,%s", mirror_mode(), view,
                     (int)tiles_note_map_get_octave_shift(), (int)tiles_note_map_get_key_offset(),
                     (unsigned)tiles_note_map_get_scale(), (unsigned long)touched, note_hex, (unsigned long)quarter, roles);
    if (!keys || n < 0 || (uint32_t)n >= size) {
        return;
    }
    /* The six keys ("-", "+", triangle, diamond, square, circle or the
     * encoder's push; bit 6, the wheel's click, stays 0); each key's light
     * 00-ff. */
    uint32_t held = 0u;
    char lights[2u * 6u + 1u];
    for (uint8_t b = 1u; b <= 6u; b++) {
        held |= tiles_button_is_pressed(b) ? 1u << (b - 1u) : 0u;
        float level = tiles_button_led_level(b);
        snprintf(&lights[(b - 1u) * 2u], 3, "%02x", (unsigned)(level * 255.0f + 0.5f));
    }
    snprintf(out + n, size - (uint32_t)n, ",%02lx,%s", (unsigned long)held, lights);
}

void tiles_op_mode_set_phase_lock(bool on) {
    s_seq_lock = on;
    tiles_drum_seq_set_phase_lock(on);
}

bool tiles_op_mode_get_phase_lock(void) {
    return s_seq_lock;
}

bool tiles_op_mode_is_sequencer_active(void) {
    /* A pattern mode is shown or a lane plays (not just the clock), so
     * standby uses its longer timeouts. */
    return s_active_mode == OP_MODE_SEQUENCER || any_lane_running() || s_active_mode == OP_MODE_DRUM ||
           s_active_mode == OP_MODE_BOUNCE ||
           tiles_bounce_mode_is_running() || phys_kind_of(s_active_mode) != TILES_PHYS_NONE;
}

void tiles_op_mode_set_menu_entry_enabled(tiles_op_mode_menu_entry_t entry, bool enabled) {
    if (entry >= TILES_MENU_ENTRY_COUNT) {
        return;
    }
    s_menu_entry_enabled[entry] = enabled;
    const menu_slot_t *current = slot_for(s_active_mode, s_volca_mode);
    if (!enabled && current != NULL && current->entry == (int8_t)entry) {
        if (s_menu_visible) {
            menu_exit();
        }
        set_volca(false);
        set_active_mode(OP_MODE_MELODIC);
    }
}

bool tiles_op_mode_handle_square_click(void) {
    if (tiles_sound_menu_is_open()) {
        return true; /* nothing to switch there */
    }
    if (!mode_owns_standby_grid(s_active_mode)) {
        return false;
    }
    if (s_active_mode == OP_MODE_BOUNCE) {
        tiles_bounce_mode_toggle_gravity();
    }
    if (phys_kind_of(s_active_mode) != TILES_PHYS_NONE) {
        tiles_physics_toggle_square((tiles_phys_kind_t)phys_kind_of(s_active_mode));
    }
    return true;
}

bool tiles_op_mode_get_menu_entry_enabled(tiles_op_mode_menu_entry_t entry) {
    return entry < TILES_MENU_ENTRY_COUNT && s_menu_entry_enabled[entry];
}

bool tiles_op_mode_test_set_mode(const char *name) {
    static const struct {
        const char *name;
        tiles_op_mode_t mode;
    } MODES[] = {{"melodic", OP_MODE_MELODIC}, {"chord", OP_MODE_CHORD},   {"sequencer", OP_MODE_SEQUENCER},
                 {"bass", OP_MODE_GUITAR},     {"ableton", OP_MODE_SCENE_LAUNCH},
                 {"drums", OP_MODE_DRUM},      {"volca", OP_MODE_DRUM},    {"harmony", OP_MODE_HARMONY},
                 {"duet", OP_MODE_CHORD},      {"prism", OP_MODE_HARMONY}, {"bounce", OP_MODE_BOUNCE},
                 {"ripples", OP_MODE_RIPPLES}, {"sand", OP_MODE_SAND},     {"orbits", OP_MODE_ORBITS},
                 {"cradle", OP_MODE_CRADLE},   {"deck", OP_MODE_DECK},     {"show", OP_MODE_SHOW_DESK},
                 {"arp", OP_MODE_ARP}};
    for (size_t i = 0; i < sizeof(MODES) / sizeof(MODES[0]); i++) {
        if (strcmp(name, MODES[i].name) == 0) {
            if (s_menu_visible) {
                menu_exit();
            }
            tiles_expression_control_close();
            if (MODES[i].mode == OP_MODE_DRUM) {
                set_volca(strcmp(name, "volca") == 0);
            }
            set_active_mode(MODES[i].mode);
            return true;
        }
    }
    return false;
}

bool tiles_op_mode_has_menu_open(void) {
    /* Sub-views that can sit untouched (menus, pattern bank, step edit,
     * capture waiting for a tempo): standby must not cover them. */
    return s_menu_visible || tiles_sound_menu_is_open() || s_pattern_bank_visible ||
           s_seq_edit_mode != OP_SEQ_EDIT_NONE ||
           s_seq_capture_mode_active || (s_active_mode == OP_MODE_BOUNCE && tiles_bounce_mode_is_picking());
}

/* ---- Scene Launch (Ableton) mode --------------------------------------------
 * Rows 1-4 = Live's first scenes, columns 1-5 = clip slots ("-"/"+" pan),
 * column 6 = launch the scene. State and colours come from the control
 * surface script over SysEx (shared/protocol/README.md). */

/* Manufacturer ID from midi/product_identity.h (0x7D until SENTIA has its
 * own). The sub-ID scopes these messages under it. */
#define OP_SCENE_SYSEX_MFR_ID TILES_SYSEX_MANUFACTURER_ID
#define OP_SCENE_SYSEX_SUB_ID 0x01u

/* Live -> TILES only. TILES -> Live uses CCs (see OP_SCENE_CC_*). */
#define OP_SCENE_MSG_CLIP_STATE 0x10u
#define OP_SCENE_MSG_SCENE_STATE 0x11u
/* Sent by the script after circle + a click on an EMPTY slot armed the
 * track and started recording, only if the track takes MIDI (only Live
 * knows). See s_scene_pending_melodic. */
#define OP_SCENE_MSG_OPEN_MELODIC 0x12u

/* CLIP_STATE/SCENE_STATE flag bits (one 7-bit byte). SCENE_STATE uses
 * only IS_TRIGGERED (a scene has no playing state of its own). */
#define OP_SCENE_FLAG_HAS_CLIP 0x01u
#define OP_SCENE_FLAG_IS_PLAYING 0x02u
#define OP_SCENE_FLAG_IS_TRIGGERED 0x04u

#define OP_SCENE_NUM_ROWS 4u
#define OP_SCENE_LAUNCH_COL 6u

typedef struct {
    bool has_clip;
    bool is_playing;
    bool is_triggered;
    uint8_t r;
    uint8_t g;
    uint8_t b;
} op_scene_cell_state_t;

/* [track][scene] for every track heard about, not just the visible
 * window, so panning never loses state. The script sends every
 * track/scene on connect. */
static op_scene_cell_state_t (*s_scene_clip)[OP_SCENE_NUM_ROWS]; /* in the effects' memory, as the patterns */

typedef struct {
    bool is_triggered;
    uint8_t r;
    uint8_t g;
    uint8_t b;
} op_scene_row_state_t;

static op_scene_row_state_t s_scene_row[OP_SCENE_NUM_ROWS];

/* Touch gives haptics only; a press past half acts in Live. The re-arm
 * depth sits well below it so jitter can't double-fire. */
#define OP_SCENE_CLICK_DEPTH_THRESHOLD OP_MENU_SELECT_DEPTH_THRESHOLD
#define OP_SCENE_CLICK_REARM_DEPTH 250.0f
static bool s_scene_prev_pad_touched[TILES_NUM_PADS];
static bool s_scene_click_latched[TILES_NUM_PADS];

/* Circle + hold on a clip deletes it in Live (3 s, as the pattern bank). */
#define OP_SCENE_DELETE_HOLD_MS 3000u
#define OP_SCENE_DELETE_CONFIRM_MS 500u
static bool s_scene_delete_holding[TILES_NUM_PADS];
static bool s_scene_delete_fired[TILES_NUM_PADS];
static uint32_t s_scene_delete_hold_start_ms[TILES_NUM_PADS];
static bool s_scene_delete_confirm_active;
static uint32_t s_scene_delete_confirm_until_ms;

/* Per-pad haptics: CLICK = the one-shot kick, cut short; SUSTAINING = the
 * clip plays and the buzz lasts while the finger rests. */
typedef enum {
    OP_SCENE_HAPTIC_NONE = 0,
    OP_SCENE_HAPTIC_CLICK,
    OP_SCENE_HAPTIC_SUSTAINING,
} op_scene_haptic_state_t;
static op_scene_haptic_state_t s_scene_haptic_state[TILES_NUM_PADS];
static uint32_t s_scene_haptic_click_end_ms[TILES_NUM_PADS];

/* Touching a pad with a clip: a strong "ready" click. 127 = full-duty
 * kick. OP_SCENE_HAPTIC_CLICK_MS outlasts the kick + gap (45 + 8 ms) and
 * cuts the voice before sustain builds. */
#define OP_SCENE_HAPTIC_CLICK_VELOCITY 127u
#define OP_SCENE_HAPTIC_CLICK_MS 56u
/* Touching a playing clip: a steady buzz (a fixed stand-in for pressure;
 * touch carries none). First guess. */
#define OP_SCENE_HAPTIC_PLAYING_LEVEL 90u
/* Kick when a clip STARTS playing under a resting finger (after a
 * quantized launch), opening the voice for the buzz. */
#define OP_SCENE_HAPTIC_PLAYING_ONSET_VELOCITY 100u

/* One underglow flash per action: Sentia magenta for a scene launch, the
 * clip's own color for a clip action. */
#define OP_SCENE_TRIGGER_FLASH_MS 200u
static bool s_scene_trigger_flash_active;
static uint32_t s_scene_trigger_flash_start_ms;
static float s_scene_flash_r;
static float s_scene_flash_g;
static float s_scene_flash_b;

/* Queued clips blink fast and plain. First guess at pacing. */
#define OP_SCENE_TRIGGERED_BLINK_PERIOD_MS 250u

static float scene_triggered_blink_level(uint32_t now_ms) {
    uint32_t phase = now_ms % OP_SCENE_TRIGGERED_BLINK_PERIOD_MS;
    return (phase < OP_SCENE_TRIGGERED_BLINK_PERIOD_MS / 2u) ? 1.0f : 0.2f;
}

/* Playing clips: a strong near-off-to-full pulse, faster than the menu
 * pulse, so "live" reads at a glance. The low end stays barely lit so the
 * color stays visible. First guess. */
#define OP_SCENE_PLAYING_PULSE_PERIOD_MS 600.0f
#define OP_SCENE_PLAYING_PULSE_MIN 0.15f
#define OP_SCENE_PLAYING_PULSE_MAX 1.0f

static float scene_playing_pulse_level(uint32_t now_ms) {
    float phase = (float)now_ms / OP_SCENE_PLAYING_PULSE_PERIOD_MS;
    float raw = 0.5f + 0.5f * sinf(2.0f * OP_MODE_PI * phase);
    return OP_SCENE_PLAYING_PULSE_MIN + (OP_SCENE_PLAYING_PULSE_MAX - OP_SCENE_PLAYING_PULSE_MIN) * raw;
}

/* TILES -> Live: CCs 105-111 on channel 1, DAW port, read by TILES.py.
 * Not SysEx (unreliable) or notes (they'd reach the instrument). A pad
 * action is one CC whose value is the pad (1-24), then 0. Never use
 * performance CCs: CC 64 once stole the sustain pedal. */
#define OP_SCENE_CC_MASTER_STOP 105u
#define OP_SCENE_CC_TRACK_OFFSET 106u
#define OP_SCENE_CC_END_CAPTURE 107u
#define OP_SCENE_CC_GRID_TOUCH 108u
#define OP_SCENE_CC_STOP_TOUCH 109u
#define OP_SCENE_CC_DELETE_TOUCH 110u
#define OP_SCENE_CC_RECORD_TOUCH 111u

/* One pad event: `cc` = pad, then 0 (so two taps of the same pad aren't
 * two identical values in a row). */
static void scene_send_pad_event(uint8_t cc, uint8_t pad) {
    tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, cc, pad);
    tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, cc, 0u);
}

static void scene_send_grid_touch(uint8_t pad) {
    scene_send_pad_event(OP_SCENE_CC_GRID_TOUCH, pad);
}

static void scene_send_record_touch(uint8_t pad) {
    scene_send_pad_event(OP_SCENE_CC_RECORD_TOUCH, pad);
}

/* Circle + diamond in Ableton mode: stop all clips (separate from the
 * diamond's transport Stop). */
static void scene_send_stop_all(void) {
    printf("[op_mode] scene launch: shift+diamond -> stop all clips\n");
    tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, OP_SCENE_CC_MASTER_STOP, 127u);
    tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, OP_SCENE_CC_MASTER_STOP, 0u);
}

/* No printf before the send (blocking stdio; see services/pedal.c). */
static void scene_send_stop_clip_cc(uint8_t pad) {
    scene_send_pad_event(OP_SCENE_CC_STOP_TOUCH, pad);
}

/* Tells the script which 5-track window is shown, so Live's session ring
 * (and its pad-to-track mapping) follows. */
static void scene_send_track_offset(uint8_t offset) {
    tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, OP_SCENE_CC_TRACK_OFFSET, offset);
}

/* Delete that pad's clip. Track columns only. No printf before the send. */
static void scene_send_delete_clip(uint8_t pad) {
    scene_send_pad_event(OP_SCENE_CC_DELETE_TOUCH, pad);
}

/* True if ANY track (not just the visible 5) has a clip in this scene. */
static bool scene_row_has_clips(uint8_t row) {
    for (uint8_t track = 0u; track < OP_SCENE_MAX_TRACKS; track++) {
        if (s_scene_clip[track][row].has_clip) {
            return true;
        }
    }
    return false;
}

/* Ends Live's capture and returns to Ableton mode: tells Live first (the
 * script remembers which slot it's recording), then switches here, so one
 * gesture does both. */
static void scene_end_capture(void) {
    printf("[op_mode] ableton capture: shift+diamond -> end capture, back to scene launch\n");
    tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, OP_SCENE_CC_END_CAPTURE, 127u);
    tiles_midi_send_daw_cc(TILES_MIDI_MPE_MASTER_CHANNEL, OP_SCENE_CC_END_CAPTURE, 0u);
    set_active_mode(OP_MODE_SCENE_LAUNCH);
}

/* midi_in's SysEx callback (every SysEx lands here): check manufacturer
 * and sub-ID; lengths must match exactly. DAW port only; in standalone the
 * clips' memory is the effects'. */
static void scene_on_sysex(tiles_midi_port_t port, const uint8_t *data, size_t len) {
    if (port != TILES_MIDI_PORT_DAW || tiles_device_mode_is_standalone()) {
        return;
    }
    if (len < 3u || data[0] != OP_SCENE_SYSEX_MFR_ID || data[1] != OP_SCENE_SYSEX_SUB_ID) {
        return;
    }
    uint8_t msg_type = data[2];
    if (msg_type == OP_SCENE_MSG_CLIP_STATE) {
        if (len != 9u) {
            return;
        }
        uint8_t track = data[3];
        uint8_t scene = data[4];
        if (track >= OP_SCENE_MAX_TRACKS || scene >= OP_SCENE_NUM_ROWS) {
            return;
        }
        uint8_t flags = data[5];
        op_scene_cell_state_t *cell = &s_scene_clip[track][scene];
        cell->has_clip = (flags & OP_SCENE_FLAG_HAS_CLIP) != 0u;
        cell->is_playing = (flags & OP_SCENE_FLAG_IS_PLAYING) != 0u;
        cell->is_triggered = (flags & OP_SCENE_FLAG_IS_TRIGGERED) != 0u;
        /* 7-bit wire values doubled back toward 8-bit; the lost bit doesn't
         * matter for these LEDs. */
        cell->r = (uint8_t)(data[6] * 2u);
        cell->g = (uint8_t)(data[7] * 2u);
        cell->b = (uint8_t)(data[8] * 2u);
    } else if (msg_type == OP_SCENE_MSG_SCENE_STATE) {
        if (len != 8u) {
            return;
        }
        uint8_t scene = data[3];
        if (scene >= OP_SCENE_NUM_ROWS) {
            return;
        }
        uint8_t flags = data[4];
        op_scene_row_state_t *row = &s_scene_row[scene];
        row->is_triggered = (flags & OP_SCENE_FLAG_IS_TRIGGERED) != 0u;
        row->r = (uint8_t)(data[5] * 2u);
        row->g = (uint8_t)(data[6] * 2u);
        row->b = (uint8_t)(data[7] * 2u);
    } else if (msg_type == OP_SCENE_MSG_OPEN_MELODIC) {
        if (len != 3u) {
            return;
        }
        /* Only while Ableton mode is on screen, so a late message can't switch
         * modes after the player left. */
        if (s_active_mode == OP_MODE_SCENE_LAUNCH) {
            printf("[op_mode] scene launch: Ableton armed a track -> melodic mode once pads are released\n");
            s_scene_pending_melodic = true;
        }
    }
    /* Unknown message types are ignored (forward compatible). */
}

static void scene_launch_init(void) {
    s_scene_clip = tiles_fx_memory_take(OP_SCENE_MAX_TRACKS * sizeof(*s_scene_clip)); /* cleared */
    for (uint8_t row = 0u; row < OP_SCENE_NUM_ROWS; row++) {
        s_scene_row[row] = (op_scene_row_state_t){0};
    }
    for (uint8_t pad = 0u; pad < TILES_NUM_PADS; pad++) {
        s_scene_prev_pad_touched[pad] = false;
        s_scene_click_latched[pad] = false;
        s_scene_haptic_state[pad] = OP_SCENE_HAPTIC_NONE;
        s_scene_delete_holding[pad] = false;
        s_scene_delete_fired[pad] = false;
    }
    s_scene_delete_confirm_active = false;
    s_scene_track_offset = 0u;
    s_scene_pending_melodic = false;
    tiles_midi_in_register_sysex_callback(scene_on_sysex);
}

/* On entering: seed each pad's click latch from what's pressed now (the
 * picking finger rests on scene 1's launch pad); send the track window. */
static void scene_launch_enter(void) {
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        bool touched = tiles_touch_is_touched(pad);
        s_scene_prev_pad_touched[pad - 1u] = touched;
        s_scene_click_latched[pad - 1u] = touched;
        s_scene_haptic_state[pad - 1u] = OP_SCENE_HAPTIC_NONE;
        s_scene_delete_holding[pad - 1u] = false;
        s_scene_delete_fired[pad - 1u] = false;
    }
    s_scene_delete_confirm_active = false;
    scene_send_track_offset(s_scene_track_offset);
}

/* Called on leaving Ableton mode: stop every haptic voice this mode
 * started (a playing clip's buzz is held open while a finger rests). */
static void scene_launch_leave(void) {
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        if (s_scene_haptic_state[pad - 1u] != OP_SCENE_HAPTIC_NONE) {
            tiles_haptics_stop(pad);
            s_scene_haptic_state[pad - 1u] = OP_SCENE_HAPTIC_NONE;
        }
    }
}

static void scene_start_flash(float r, float g, float b, uint32_t now_ms) {
    s_scene_flash_r = r;
    s_scene_flash_g = g;
    s_scene_flash_b = b;
    s_scene_trigger_flash_active = true;
    s_scene_trigger_flash_start_ms = now_ms;
}

/* Touch gives haptics only: a cut kick on launchable pads, a steady buzz on
 * a playing clip. */
static void scene_update_haptics(uint8_t pad, bool touched, bool was_touched, bool has_content, bool playing,
                                 uint32_t now_ms) {
    uint8_t idx = (uint8_t)(pad - 1u);
    op_scene_haptic_state_t state = s_scene_haptic_state[idx];

    if (!touched) {
        if (state != OP_SCENE_HAPTIC_NONE) {
            tiles_haptics_stop(pad);
            s_scene_haptic_state[idx] = OP_SCENE_HAPTIC_NONE;
        }
        return;
    }

    if (!was_touched && has_content) {
        tiles_haptics_trigger_kick(pad, OP_SCENE_HAPTIC_CLICK_VELOCITY);
        if (playing) {
            tiles_haptics_set_sustain_level(pad, OP_SCENE_HAPTIC_PLAYING_LEVEL);
            s_scene_haptic_state[idx] = OP_SCENE_HAPTIC_SUSTAINING;
        } else {
            s_scene_haptic_click_end_ms[idx] = now_ms + OP_SCENE_HAPTIC_CLICK_MS;
            s_scene_haptic_state[idx] = OP_SCENE_HAPTIC_CLICK;
        }
        return;
    }

    state = s_scene_haptic_state[idx];
    if (playing) {
        if (state == OP_SCENE_HAPTIC_NONE) {
            /* The clip just started under a resting finger: open a voice for the
             * buzz. */
            tiles_haptics_trigger_kick(pad, OP_SCENE_HAPTIC_PLAYING_ONSET_VELOCITY);
        }
        if (state != OP_SCENE_HAPTIC_SUSTAINING) {
            s_scene_haptic_state[idx] = OP_SCENE_HAPTIC_SUSTAINING;
        }
        tiles_haptics_set_sustain_level(pad, OP_SCENE_HAPTIC_PLAYING_LEVEL);
    } else if (state == OP_SCENE_HAPTIC_SUSTAINING) {
        /* Stopped (or replaced) under a resting finger: the buzz ends. */
        tiles_haptics_stop(pad);
        s_scene_haptic_state[idx] = OP_SCENE_HAPTIC_NONE;
    } else if (state == OP_SCENE_HAPTIC_CLICK && now_ms >= s_scene_haptic_click_end_ms[idx]) {
        tiles_haptics_stop(pad);
        s_scene_haptic_state[idx] = OP_SCENE_HAPTIC_NONE;
    }
}

/* The pressure click: column 6 launches the scene, a clip toggles, an
 * empty slot does nothing (circle + click records there). */
static void scene_handle_click(uint8_t pad, uint8_t col, const op_scene_cell_state_t *cell, uint32_t now_ms) {
    if (col == OP_SCENE_LAUNCH_COL) {
        scene_send_grid_touch(pad);
        /* Sentia magenta */
        scene_start_flash(OP_MENU_MELODIC_R, OP_MENU_MELODIC_G, OP_MENU_MELODIC_B, now_ms);
        return;
    }
    if (cell == NULL) {
        return;
    }
    if (!cell->has_clip) {
        return;
    }
    if (cell->is_playing) {
        scene_send_stop_clip_cc(pad);
    } else {
        scene_send_grid_touch(pad);
    }
    scene_start_flash((float)cell->r / 255.0f, (float)cell->g / 255.0f, (float)cell->b / 255.0f, now_ms);
}

/* Circle + click on an empty slot: record a new clip there (the script arms
 * the track; red flash). On a clip, circle is the delete hold instead. */
static void scene_handle_shift_click(uint8_t pad, uint8_t col, const op_scene_cell_state_t *cell, uint32_t now_ms) {
    if (col == OP_SCENE_LAUNCH_COL || cell == NULL || cell->has_clip) {
        return;
    }
    scene_send_record_touch(pad);
    scene_start_flash(1.0f, 0.0f, 0.0f, now_ms);
}

/* True if it switched modes (see s_scene_pending_melodic); the caller
 * skips this frame's render. */
static bool handle_scene_launch_taps(uint32_t now_ms) {
    bool any_touched = false;
    /* circle = shift (delete gesture) */
    bool shift = tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID);
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        uint8_t idx = (uint8_t)(pad - 1u);
        bool touched = tiles_touch_is_touched(pad);
        bool was_touched = s_scene_prev_pad_touched[idx];
        /* Inverse of board_pad_for_row_col(); row = scene (row 1 = scene 0). */
        uint8_t col = (uint8_t)(((pad - 1u) % 6u) + 1u);
        uint8_t scene = (uint8_t)((pad - 1u) / 6u);

        const op_scene_cell_state_t *cell = NULL;
        bool has_content;
        bool playing = false;
        if (col == OP_SCENE_LAUNCH_COL) {
            has_content = scene_row_has_clips(scene);
        } else {
            uint8_t track = (uint8_t)(s_scene_track_offset + (col - OP_SCENE_TRACK_COL_MIN));
            if (track < OP_SCENE_MAX_TRACKS) {
                cell = &s_scene_clip[track][scene];
            }
            has_content = (cell != NULL) && cell->has_clip;
            playing = has_content && cell->is_playing;
        }

        if (touched) {
            any_touched = true;
        }
        scene_update_haptics(pad, touched, was_touched, has_content, playing, now_ms);

        /* Circle + touch + a clip under the pad = delete hold in progress;
         * anything else cancels it. Scene pads never qualify. */
        bool delete_eligible = shift && touched && col != OP_SCENE_LAUNCH_COL && has_content;
        if (delete_eligible) {
            if (!s_scene_delete_holding[idx]) {
                s_scene_delete_holding[idx] = true;
                s_scene_delete_fired[idx] = false;
                s_scene_delete_hold_start_ms[idx] = now_ms;
            } else if (!s_scene_delete_fired[idx] &&
                       (now_ms - s_scene_delete_hold_start_ms[idx]) >= OP_SCENE_DELETE_HOLD_MS) {
                s_scene_delete_fired[idx] = true;
                scene_send_delete_clip(pad);
                s_scene_delete_confirm_active = true;
                s_scene_delete_confirm_until_ms = now_ms + OP_SCENE_DELETE_CONFIRM_MS;
            }
        } else {
            s_scene_delete_holding[idx] = false;
            s_scene_delete_fired[idx] = false;
        }

        float depth = touched ? (float)tiles_hall_get_depth(pad) : 0.0f;
        if (!touched || depth < OP_SCENE_CLICK_REARM_DEPTH) {
            s_scene_click_latched[idx] = false;
        } else if (!s_scene_click_latched[idx] && depth > OP_SCENE_CLICK_DEPTH_THRESHOLD) {
            s_scene_click_latched[idx] = true;
            /* With circle held a click only records into an empty slot, so the
             * delete gesture never also fires or stops a clip. */
            if (!shift) {
                scene_handle_click(pad, col, cell, now_ms);
            } else {
                scene_handle_shift_click(pad, col, cell, now_ms);
            }
        }

        s_scene_prev_pad_touched[idx] = touched;
    }

    if (s_scene_pending_melodic && !any_touched) {
        s_scene_pending_melodic = false;
        set_active_mode(OP_MODE_MELODIC);
        /* After the switch: set_active_mode() clears this flag for some modes,
         * not melodic. */
        s_ableton_capture_active = true;
        return true;
    }
    return false;
}

static void render_scene_launch_underglow(uint32_t now_ms) {
    bool flashing = s_scene_trigger_flash_active && (now_ms - s_scene_trigger_flash_start_ms) < OP_SCENE_TRIGGER_FLASH_MS;
    if (s_scene_trigger_flash_active && !flashing) {
        s_scene_trigger_flash_active = false;
    }
    bool delete_active = s_scene_delete_confirm_active && now_ms < s_scene_delete_confirm_until_ms;
    if (s_scene_delete_confirm_active && !delete_active) {
        s_scene_delete_confirm_active = false;
    }
    for (uint8_t pad = 0u; pad < TILES_NUM_PADS && !delete_active; pad++) {
        if (s_scene_delete_holding[pad]) {
            delete_active = true;
        }
    }
    for (uint8_t i = 0; i < TILES_NUM_UNDERGLOW_ANCHORS; i++) {
        if (delete_active) {
            /* Red during a delete hold and for OP_SCENE_DELETE_CONFIRM_MS after;
             * beats a click flash. */
            tiles_lighting_set_standby_underglow_rgb(i, 1.0f, 0.0f, 0.0f);
        } else if (flashing) {
            tiles_lighting_set_standby_underglow_rgb(i, s_scene_flash_r, s_scene_flash_g, s_scene_flash_b);
        } else {
            /* Idle: teal (this mode's menu color). */
            tiles_lighting_set_standby_underglow_rgb(i, OP_MENU_SCENE_LAUNCH_R, OP_MENU_SCENE_LAUNCH_G,
                                                      OP_MENU_SCENE_LAUNCH_B);
        }
    }
}

static void render_scene_launch(uint32_t now_ms) {
    float pulse = scene_playing_pulse_level(now_ms);
    float blink = scene_triggered_blink_level(now_ms);

    for (uint8_t row = 0u; row < OP_SCENE_NUM_ROWS; row++) {
        uint8_t grid_row = (uint8_t)(row + TILES_GRID_MIN_ROW + 1u);
        for (uint8_t col = OP_SCENE_TRACK_COL_MIN; col <= OP_SCENE_TRACK_COL_MAX; col++) {
            uint8_t track = (uint8_t)(s_scene_track_offset + (col - OP_SCENE_TRACK_COL_MIN));
            float r = 0.0f, g = 0.0f, b = 0.0f;
            uint8_t pad_for_cell = board_pad_for_row_col(grid_row, col);
            if (track < OP_SCENE_MAX_TRACKS) {
                op_scene_cell_state_t *cell = &s_scene_clip[track][row];
                if (cell->has_clip && s_scene_delete_holding[pad_for_cell - 1u]) {
                    /* Delete hold: blinks red, then steady red once fired until Live reports
                     * the clip gone. */
                    r = s_scene_delete_fired[pad_for_cell - 1u] ? 1.0f : blink;
                } else if (cell->has_clip) {
                    float level;
                    if (cell->is_triggered) {
                        level = blink;
                    } else if (cell->is_playing) {
                        level = pulse;
                    } else {
                        level = OP_SCALE_AVAILABLE_LEVEL;
                    }
                    r = (float)cell->r / 255.0f * level;
                    g = (float)cell->g / 255.0f * level;
                    b = (float)cell->b / 255.0f * level;
                }
            }
            tiles_lighting_set_standby_pad_rgb(pad_for_cell, r, g, b);
        }

        /* Scene column: Sentia magenta whenever any track has a clip in the scene
         * (regardless of the scene's own color), blinking while queued. */
        op_scene_row_state_t *scene_row = &s_scene_row[row];
        float row_level = 0.0f;
        if (scene_row_has_clips(row)) {
            row_level = scene_row->is_triggered ? blink : OP_SCALE_AVAILABLE_LEVEL;
        }
        tiles_lighting_set_standby_pad_rgb(board_pad_for_row_col(grid_row, OP_SCENE_LAUNCH_COL),
                                            OP_MENU_MELODIC_R * row_level, OP_MENU_MELODIC_G * row_level,
                                            OP_MENU_MELODIC_B * row_level);
    }

    for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
        if (col == TILES_TRIANGLE_BUTTON_COL) {
            continue; /* render_triangle()'s */
        }
        /* Diamond: the transport. "+": lit while the window is past the first
         * track ("-" goes back). */
        float level = col == TILES_DIAMOND_BUTTON_COL ? transport_led_level(now_ms)
                      : col == TILES_PLUS_BUTTON_COL && s_scene_track_offset > 0u ? OP_TRANSPORT_LED_LEVEL
                                                                                  : 0.0f;
        tiles_buttons_set_standby_led(board_button_for_col(col), level);
    }
    render_scene_launch_underglow(now_ms);
}

/* Back from Settings (or transpose, standby, a game): a finger that
 * went down or up meanwhile isn't a tap, here or in the mode's grid. Drums
 * resync themselves (tiles_drum_seq_advance()'s `shown`). */
static void resync_after_other_feature(void) {
    if (!tiles_device_mode_is_standalone()) { /* the sequencer's patterns are controller mode's */
        op_seq_pattern_t *layout_pat = active_pattern();
        for (uint8_t step = 0; step < OP_SEQ_NUM_STEPS; step++) {
            s_seq_prev_pad_touched[step] = tiles_touch_is_touched(seq_pad_for_step(layout_pat, step));
            s_seq_step_touch_started_ms[step] = 0u;
        }
    }
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        s_scene_prev_pad_touched[i] = tiles_touch_is_touched((uint8_t)(i + 1u));
    }
    if (s_active_mode == OP_MODE_HARMONY) {
        tiles_harmony_enter();
    }
    if (s_active_mode == OP_MODE_BOUNCE) {
        tiles_bounce_mode_enter();
    }
    if (phys_kind_of(s_active_mode) != TILES_PHYS_NONE) {
        tiles_physics_enter((tiles_phys_kind_t)phys_kind_of(s_active_mode));
    }
    /* Transpose and the screensaver hand the grid back by releasing standby;
     * a mode that draws through it takes it again. */
    if (mode_owns_standby_grid(s_active_mode) || tiles_sound_menu_is_open()) {
        tiles_lighting_set_standby_active(true);
        tiles_buttons_set_standby_active(true);
    }
    tiles_sound_menu_resync();
}
