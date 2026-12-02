#pragma once

/* Per-mode overrides: a mode may take its own scale, lighting or
 * expression instead of the global ones, a toggle each (settings
 * mode.<mode>.<group>.override; the values mode.<mode>.<global key>).
 * While the active mode overrides a group, its values are live in the
 * modules and the global ones wait here (edits to a global setting land
 * on them); leaving the mode puts them back. Turning an override on
 * applies the mode's own values, which start at the firmware defaults:
 * the app copies the global ones in first if it wants to start from
 * them. Pure logic over the fields settings_table.c registers; tested in
 * test/test_mode_overrides.c. */

#include <stdbool.h>
#include <stdint.h>

#include "settings.h"

enum { TILES_OV_SCALE = 0, TILES_OV_LIGHTING, TILES_OV_EXPRESSION, TILES_OV_GROUPS };

/* melodic, duet, bass, prism, bounce, ripples, sand, orbits, cradle,
 * sequencer, drums, deck: tiles_ov_mode_name(). */
#define TILES_OV_MODES 12u
#define TILES_OV_NONE (-1) /* a mode with no overrides (Ableton, Song, ...) */

/* The values a group holds, in settings_table.c's field table. */
enum {
    TILES_OVF_SCALE_NAME = 0,
    TILES_OVF_KEY,
    TILES_OVF_ROOT,
    TILES_OVF_THIRD,
    TILES_OVF_FIFTH,
    TILES_OVF_NOTE,
    TILES_OVF_ACCIDENTAL,
    TILES_OVF_PLAY_EFFECT,
    TILES_OVF_BEND_SENSITIVITY,
    TILES_OVF_AFTERTOUCH_SENSITIVITY,
    TILES_OVF_BEND_MODE,
    TILES_OVF_CURVE_FIRST, /* the five curves' low and high points, expression.h's order */
    TILES_OVF_COUNT = TILES_OVF_CURVE_FIRST + 10
};

typedef struct {
    uint8_t group;
    tiles_setting_value_t (*get)(void); /* the module's live value */
    void (*set)(tiles_setting_value_t value);
    bool fixed_initial;            /* a mode's start: `initial`, not the module's value at init */
    tiles_setting_value_t initial; /* (the scale's: play_state restored the global one by then) */
} tiles_ov_field_t;

/* Registers the fields (TILES_OVF_COUNT, static) and starts every mode's
 * values; before the settings capture their defaults. */
void tiles_ov_init(const tiles_ov_field_t *fields);

/* Every pass, the active mode (0 to TILES_OV_MODES - 1, or TILES_OV_NONE):
 * a change swaps the groups either side overrides. */
void tiles_ov_enter(int8_t mode);
int8_t tiles_ov_active(void);
const char *tiles_ov_mode_name(uint8_t mode);

/* The global settings' side: their value (set aside while overridden). */
tiles_setting_value_t tiles_ov_global_get(uint8_t field);
void tiles_ov_global_set(uint8_t field, tiles_setting_value_t value);
/* The global value of a field while the active mode overrides it; false
 * when the module holds the global one (play_state saves the scale). */
bool tiles_ov_stashed(uint8_t field, tiles_setting_value_t *value);

/* The per-mode settings' side. */
tiles_setting_value_t tiles_ov_mode_get(uint8_t mode, uint8_t field);
void tiles_ov_mode_set(uint8_t mode, uint8_t field, tiles_setting_value_t value);
bool tiles_ov_on(uint8_t mode, uint8_t group);
void tiles_ov_set_on(uint8_t mode, uint8_t group, bool on);
