#pragma once

/* Per-pad haptics: a velocity-scaled KICK on a strike, then a SUSTAIN: what
 * the note's own sound does (audio/feel.h, feel_core.h), or, with the sound
 * made elsewhere, velocity and live pressure (fast attack, slow release).
 * Driven by expression.c at the same points as MIDI.
 * Hardware: one low-side NMOS per motor, no H-bridge, so no braking: a kick
 * opens with an overdrive spike, full power whatever the strength set, and
 * ends in a hard cutoff. A beat's motors start so too.
 * Close kicks are staggered (motor inrush). power.h's ceiling is so many
 * motors' worth of full power: strikes and beats take theirs whole, the held
 * notes share the rest evenly. A TOUCH_PULSE clicks on touch alone. Every curve and timing is an unmeasured start. */

#include "feel.h"

#include <stdbool.h>
#include <stdint.h>

/* Zeroes per-pad state. Writes no registers (buttons init already left
 * every motor channel off), so any time after tiles_buttons_init(). */
void tiles_haptics_init(void);

/* Advances each pad's envelope. Call every main-loop pass, after
 * services/expression.c's scan. */
void tiles_haptics_scan(void);

/* On note-on, with the MIDI velocity. With no motor free in time there is
 * no knock, only what follows it. */
void tiles_haptics_trigger_kick(uint8_t logical_pad, uint8_t velocity_0_127);

/* The same for a note TILES's own sound plays: the kick as strong as its
 * sound wants it, then the pad moves as the note does, until
 * tiles_haptics_stop(). TILES_FEEL_ANY_NOTE: every note of `channel`, a
 * chord's. */
void tiles_haptics_trigger_note(uint8_t logical_pad, uint8_t velocity_0_127, uint8_t channel, uint8_t note);
/* Drum 0-7 under a finger: a knock as strong as the motor gets in its time,
 * then as loud as the drum rings, until tiles_haptics_drum_over() (the
 * finger has left; never cuts the knock). Replayed: the tape plays the
 * drum the finger is playing, whose own hit only dies away. */
void tiles_haptics_trigger_drum(uint8_t logical_pad, uint8_t velocity_0_127, uint8_t drum);
void tiles_haptics_drum_over(uint8_t logical_pad);
void tiles_haptics_drum_replayed(uint8_t logical_pad);

/* What the pads show, every pass before the scan: after its knock, a pad is
 * felt only on the screen it was struck on. */
void tiles_haptics_set_screen(uint8_t screen);

/* A beat due in `in_ms` (60 or more: the motors start ahead of it), strong:
 * on the pads under a finger (`touched_pads`, bit 0 pad 1) and others, as
 * many as the power mode's voices allow; over any note, which goes on
 * after. */
void tiles_haptics_beat(uint32_t touched_pads, uint32_t in_ms, bool accent);

/* Every sound felt like this until NULL (TEST FEEL): in RAM only. */
void tiles_haptics_try_feel(const tiles_feel_t *feel);

/* A kick that ends by itself (no sustain, no stop needed): a menu pick or
 * a game's signal, which no note-off will ever end. */
void tiles_haptics_trigger_click(uint8_t logical_pad, uint8_t velocity_0_127);

/* A finger lands on a pad: a click, before any press. Never blocks a
 * kick. */
void tiles_haptics_trigger_touch_pulse(uint8_t logical_pad);
/* Off while the beat is on the pads: only it is felt under a resting
 * finger. Strikes and ticks go on. */
void tiles_haptics_touch_clicks(bool on);

/* Half that, for what TILES does under a resting finger (a step, a ball
 * landing). */
void tiles_haptics_trigger_tick(uint8_t logical_pad);

/* While a note is held, with the pressure value sent over MIDI. Sets the
 * target only; scan slews the motor toward it. Harmless during KICK/GAP
 * (cached for SUSTAIN). */
void tiles_haptics_set_sustain_level(uint8_t logical_pad, uint8_t aftertouch_0_127);

/* At note-off: motor to 0 at once (hard cut) and the voice is freed. */
void tiles_haptics_stop(uint8_t logical_pad);

/* Global intensity, from Settings' haptics row. 0 = off. */
void tiles_haptics_set_intensity(float level_0_to_1);

/* Current global intensity. For diagnostics/UI. */
float tiles_haptics_get_intensity(void);

/* Deep sleep silences haptics (services/standby.h), separately from
 * intensity so waking restores the player's setting. Regular standby
 * leaves haptics running. */
void tiles_haptics_set_sleep_silenced(bool silenced);

/* A power switch can reset the PCA9685s without the RP2350, leaving a held
 * sustain silent: rewrite every active pad. Called right after
 * tiles_buttons_resync_pca9685(). */
void tiles_haptics_resync_hardware(void);

/* Bench test (TEST MOTORS): pads 1..count at raw duty for
 * TILES_HAPTICS_TEST_MAX_MS, count capped at the power mode's voices.
 * Returns the count started. */
#define TILES_HAPTICS_TEST_MAX_MS 8000u
uint8_t tiles_haptics_test_motors(uint8_t count, float duty_0_to_1);

/* Per-pad counts since boot (or the last reset), for HAPTICS over the
 * settings link: what was asked for, and what reached the motor. */
typedef struct {
    uint16_t asked;    /* trigger_kick() calls */
    uint16_t started;  /* kicks that drove the motor */
    uint16_t pulses;   /* touch pulses started */
    uint16_t stops;    /* stops of an active pad */
    uint16_t cancelled; /* stopped while still queued: never felt */
    uint16_t crowded;  /* struck with no motor free in time: no knock, its note alone */
    uint16_t dropped;  /* asked for but refused (silenced, no voices) */
    uint8_t phase;     /* now: 0 idle, 1 queued, 2 pulse, 3 kick, 4 gap, 5 sustain */
} tiles_haptics_pad_stats_t;
tiles_haptics_pad_stats_t tiles_haptics_pad_stats(uint8_t logical_pad);
/* The motor's drive now, 0..1, a beat's included, before the strength. */
float tiles_haptics_drive(uint8_t logical_pad);
void tiles_haptics_reset_stats(void);
bool tiles_haptics_is_silenced(void);
/* One pad's motor alone (TEST MOTOR), to tell a dead motor from firmware. */
void tiles_haptics_test_motor(uint8_t logical_pad, float duty_0_to_1);
void tiles_haptics_test_stop(void);
