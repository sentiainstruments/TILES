#pragma once

/* Function keys (debounced 10 ms) and their LEDs, lit while held unless
 * standby or an override takes them: GPIO on Rev A0, the TCA9555 on the
 * First Edition (which also brings the jack sense; its sixth key is the
 * encoder's push, unlit). Owns both PCA9685s: haptics.c gets
 * them via tiles_buttons_pca9685_for_addr() (re-initializing would glitch
 * running motors). */

#include <stdbool.h>
#include <stdint.h>

#include "pca9685.h"

/* Wakes both PCA9685s (init sets every channel "full off", which LIGHTS
 * the active-low button LEDs; see drivers/pca9685.h), then turns the 6
 * button LEDs dark. False if either chip failed init. */
bool tiles_buttons_init(void);

/* Reads all 6 buttons with debounce and updates each default-mode LED.
 * Call every main-loop pass. */
void tiles_buttons_scan(void);

/* First Edition: starts the next scan's key read, so its wait overlaps
 * other work. Rev A0's keys are GPIOs: nothing to start. */
void tiles_buttons_read_ahead(void);

/* Debounced state for button 1-6 (SW1-SW6: "-", "+", triangle, diamond,
 * square, circle). False if out of range. */
bool tiles_button_is_pressed(uint8_t button_id);

/* Button 1-6's light as drawn, 0 (dark) to 1, the LED intensity included
 * (the power ceiling not): for the app's mirror. */
float tiles_button_led_level(uint8_t button_id);

/* Button 1-6 as it is right now, no debounce (the boot animation's
 * triangle; the First Edition reads its expander for it). */
bool tiles_button_raw_pressed(uint8_t button_id);

/* The First Edition's phones jack sense, debounced (its polarity is still
 * to be verified with a plug); false on Rev A0. The keys' expander reads
 * that failed since boot (0 on Rev A0). */
bool tiles_buttons_jack_sense(void);
uint32_t tiles_buttons_keys_read_fails(void);

/* ---- Standby animation hooks ----------------------------------------------
 * true: scan stops writing LEDs (keys still read) for
 * tiles_buttons_set_standby_led(). false: repaints every LED at once. */
void tiles_buttons_set_standby_active(bool active);

/* Sets button 1-6's LED to 0.0 (dark) - 1.0 (lit) via 12-bit PWM. No-op
 * unless standby is active. */
void tiles_buttons_set_standby_led(uint8_t button_id, float level_0_to_1);

/* ---- Per-key LED override (e.g. the octave indicator) ---------------------
 * true: scan stops writing this LED for tiles_buttons_set_override_led().
 * false: repaints it at once. */
void tiles_buttons_set_override_active(uint8_t button_id, bool active);

/* Sets an overridden button's LED to 0.0-1.0. No-op unless overridden,
 * and silently ignored during standby (standby redraws every button each
 * frame), so callers can call it every scan without knowing about
 * standby; the next call after standby repaints it. */
void tiles_buttons_set_override_led(uint8_t button_id, float level_0_to_1);

/* ---- Shared chips (services/haptics.c) -----------------------------------
 *
 * The initialized tiles_pca9685_t for TILES_I2C1_ADDR_HAPTIC_PCA9685_1 or
 * _2, else NULL. Never call tiles_pca9685_init() on it (see above). */
tiles_pca9685_t *tiles_buttons_pca9685_for_addr(uint8_t addr);

/* LED intensity (Settings, Feel; services/lighting.c) for every button
 * LED, 0 (off) to 1 (as drawn). Redraws them all when it changes. */
void tiles_buttons_set_led_intensity(float intensity_0_to_1);

/* ---- Power-transition recovery ------------------------------------------
 * A power switch can reset both PCA9685s without the RP2350 (it once killed
 * haptics). Re-runs their setup and repaints the key LEDs; called before
 * tiles_haptics_resync_hardware(). */
void tiles_buttons_resync_pca9685(void);

/* Every pass: every 250 ms reads both chips' MODE1. One found asleep lost
 * power on its own (a rail dip; the RP2350 didn't reset) and has all its
 * motors and key LEDs stopped: both are set up again and true is
 * returned, so the caller rewrites the motors
 * (tiles_haptics_resync_hardware()). */
bool tiles_buttons_check_pca9685(uint32_t now_ms);

typedef struct {
    uint32_t resets;     /* chips found asleep and set up again */
    uint32_t read_fails; /* checks that got no answer */
    uint8_t mode1[2];    /* last read, chip 0x40 then 0x41 */
} tiles_buttons_pca_health_t;
tiles_buttons_pca_health_t tiles_buttons_pca_health(void);
