#pragma once

/* Touch + Hall fusion: touch gates note timing; Hall gives velocity, pressure
 * and tilt bend. Per pad:
 *   IDLE --touch--> AWAITING_STRIKE (touch tick)
 *   AWAITING_STRIKE --depth past threshold--> NOTE_ON (kick); --lift--> IDLE
 *   NOTE_ON --lift--> IDLE; --depth back near rest--> retrigger
 * Several constants are estimates from captured data (see expression.c). */

#include <stdbool.h>
#include <stdint.h>

#include "tune.h"

void tiles_expression_init(void);

/* Runs every pad's state machine. Call every main-loop pass, after
 * tiles_touch_scan() and tiles_hall_scan(). No NEW strikes start while
 * the Settings menu owns the grid
 * (tiles_expression_control_owns_pad_grid()); notes already sounding
 * finish normally. */
void tiles_expression_scan(void);

/* Toggles pitch bend (square click, services/expression_control.h).
 * Turning it off recenters any note currently bent. */
void tiles_expression_toggle_pitch_bend(void);

/* For square's pitch-bend LED. */
bool tiles_expression_is_pitch_bend_enabled(void);

/* Slide (CC74, 0 at rest) from tilting a key along its length, either way;
 * bend then reads the side tilt only. On by default: a sound's morph. New
 * notes use the new setting. */
void tiles_expression_set_slide_enabled(bool enabled);
bool tiles_expression_is_slide_enabled(void);

/* MPE on (default): a Member Channel per note. Off: every note on channel
 * 1, the latest held pad driving bend and pressure. Setting
 * expression.mpe_enabled; circle + square on the device. */
void tiles_expression_set_mpe_enabled(bool enabled);
bool tiles_expression_is_mpe_enabled(void);

/* Sends the MPE zone declaration for the current setting: the Lower Zone
 * at its current size plus the bend range while MPE is on, a withdrawn
 * zone (0 members) while off. Called at boot after settings load, on every
 * USB mount, when MPE is toggled, and for the deferred re-declaration in
 * scan. Nothing else sends an MPE Configuration Message. */
void tiles_expression_announce_mpe_zone(void);

/* Sensitivities, set by Settings (Feel) and the settings
 * table. Defaults and meaning: see expression.c. */
void tiles_expression_set_pitch_bend_sensitivity(float max_cosine_deviation);
float tiles_expression_get_pitch_bend_sensitivity(void);
/* How many semitones a full side tilt bends, 1..TILES_BEND_RANGE_MAX. */
#define TILES_BEND_RANGE_MAX 12u
void tiles_expression_set_pitch_bend_range(uint8_t semitones);
uint8_t tiles_expression_get_pitch_bend_range(void);
void tiles_expression_set_aftertouch_sensitivity(uint16_t depth_full_scale);
uint16_t tiles_expression_get_aftertouch_sensitivity(void);
/* The tilt away from the player for a full slide (CC 74), as the bend's;
 * towards does nothing. */
void tiles_expression_set_tilt_sensitivity(float max_cosine_deviation);
float tiles_expression_get_tilt_sensitivity(void);
/* The tilt away counts this many times: keys lean that way less. */
void tiles_expression_set_tilt_away_gain(float gain);
float tiles_expression_get_tilt_away_gain(void);

/* What pressure by MIDI and CV follows (setting expression.pressure_mode).
 * TILES's own sounds get the whole press and count it from the strike themselves. */
typedef enum {
    TILES_PRESSURE_FULL_PRESS = 0, /* the whole press, the strike included */
    TILES_PRESSURE_AFTERTOUCH,     /* 0 as the note sounds, then what the hand adds (press_after.h) */
    TILES_PRESSURE_MODE_COUNT
} tiles_pressure_mode_t;
extern const char *const TILES_PRESSURE_MODE_NAMES[TILES_PRESSURE_MODE_COUNT];
void tiles_expression_set_pressure_mode(uint8_t mode);
uint8_t tiles_expression_get_pressure_mode(void);

/* For every struck pad with pressure: start at the note, then each pass its
 * depth in, the depth its MIDI and CV pressure follows out. */
void tiles_expression_pressure_start(uint8_t logical_pad, uint32_t now_ms);
float tiles_expression_pressure_depth(uint8_t logical_pad, float depth, uint32_t now_ms);

/* The response curves, two points each (response_curve.h; the app draws
 * them): strike velocity, pressure, pitch bend, release velocity (the
 * lift) and the slide (the tilt along the key). */
enum {
    TILES_CURVE_VELOCITY = 0,
    TILES_CURVE_AFTERTOUCH,
    TILES_CURVE_BEND,
    TILES_CURVE_RELEASE,
    TILES_CURVE_TILT,
    TILES_CURVE_COUNT
};
void tiles_expression_set_curve_point(uint8_t curve, bool high, float value);
float tiles_expression_get_curve_point(uint8_t curve, bool high);
/* x (0-1) through a curve, for strikes measured elsewhere (the Deck's pads). */
float tiles_expression_apply_curve(uint8_t curve, float x);

/* How bend keeps depth out (tiles_bend_mode_t, bend_core.h): setting
 * expression.pitch_bend_mode, default PATH. New notes use the new mode. */
void tiles_expression_set_pitch_bend_mode(uint8_t mode);
uint8_t tiles_expression_get_pitch_bend_mode(void);

/* Pad 1-24's learned press path (bend_core.h): slopes and strokes learned
 * since boot. False if out of range. Reset forgets every pad's. */
bool tiles_expression_get_press_path(uint8_t logical_pad, float *bx, float *by, uint16_t *strokes);
void tiles_expression_reset_press_paths(void);

/* How far pad 1-24's sounding note is bent: 0 (centred, no note, or bend
 * off) to 1 (the pad's full bend, before the wire-range scaling), vibrato
 * included. For the LEDs' bend dimming (lighting.c). */
float tiles_expression_get_pad_bend_amount(uint8_t logical_pad);

/* Melodic harmonics (hold one note, lightly touch other pads to pluck its
 * harmonics; expression.c "Melodic harmonics"). Setting
 * `features.melodic_harmonics`, default on; turning it off ends any
 * harmonic voices sounding. */
void tiles_expression_set_melodic_harmonics_enabled(bool enabled);
bool tiles_expression_is_melodic_harmonics_enabled(void);

/* Chord-vs-harmonic tuning (settings `features.harmonics.*`), so chords
 * and harmonics can share a session; see HARMONIC_ARM_MS_DEFAULT. */
void tiles_expression_set_harmonics_arm_ms(uint16_t ms);
uint16_t tiles_expression_get_harmonics_arm_ms(void);
void tiles_expression_set_harmonics_confirm_ms(uint16_t ms);
uint16_t tiles_expression_get_harmonics_confirm_ms(void);
void tiles_expression_set_harmonics_press_depth(uint16_t depth);
uint16_t tiles_expression_get_harmonics_press_depth(void);

/* Ends every note and returns every pad to IDLE. Called when game mode
 * starts: a pad caught mid-strike then is incidental contact (both hands
 * are on the combo), and left alone it could still commit a note and a
 * haptic kick mid-game from vibration. Other grid owners (menus) leave
 * in-flight notes alone because those are usually deliberate. */
void tiles_expression_force_release_all(void);

/* The velocity curve, shared with op_mode.c's chord pads. strike_time_ms:
 * touch-down to the threshold crossing; peak_depth: the highest depth until
 * then. Both measured against TILES_EXPRESSION_MIN_STRIKE_DEPTH_DELTA. */
uint8_t tiles_expression_velocity_from_strike(uint32_t strike_time_ms, float peak_depth);

/* A drum hit's velocity from the depth drum_strike.h measured, and the depth
 * that is as hard as it gets. */
uint8_t tiles_expression_drum_velocity(float peak_depth);
float tiles_expression_drum_full_depth(void);

/* The strike threshold the velocity curve is calibrated against, and the
 * overshoot past it where the depth score maxes out: live values, every
 * mode reads them here (defaults and why: tune.h). */
#define TILES_EXPRESSION_MIN_STRIKE_DEPTH_DELTA (tiles_tune()->strike_depth)
#define TILES_EXPRESSION_STRIKE_OVERSHOOT_FULL_SCALE (tiles_tune()->overshoot_full)
#define TILES_EXPRESSION_FULL_STRIKE_DEPTH \
    (TILES_EXPRESSION_MIN_STRIKE_DEPTH_DELTA + TILES_EXPRESSION_STRIKE_OVERSHOOT_FULL_SCALE)
