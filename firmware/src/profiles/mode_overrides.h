#pragma once

/* Per-mode overrides, set from the companion app: a mode's own value for a
 * scale, lighting or expression setting takes over from the global one in
 * that mode once it differs from the firmware default (at the default it
 * follows the global value). Each group has a switch, on by default; off,
 * the mode follows the global values and keeps its own for later.
 * Settings mode.<mode>.<global key> and mode.<mode>.<group>.override.
 * Changes made on TILES itself (the scale picker, the Feel and light
 * menus) are always global: in a mode overriding them they land on the
 * global value and the mode keeps its own. While a mode overrides a
 * field its value is live in the module and the global one waits here.
 * Pure logic over the fields settings_table.c registers; tested in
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
    bool fixed_default;             /* the default: `fixed`, not the module's value at init */
    tiles_setting_value_t fixed;    /* (the scale's: play_state restored the global one by then) */
} tiles_ov_field_t;

/* Registers the fields (TILES_OVF_COUNT, static) and takes their
 * defaults; before the settings capture theirs. */
void tiles_ov_init(const tiles_ov_field_t *fields);

/* Every pass, the active mode (0 to TILES_OV_MODES - 1, or TILES_OV_NONE):
 * puts each field's winner in place, and sends a change made on TILES to
 * an overridden field to the global value. */
void tiles_ov_service(int8_t mode);
int8_t tiles_ov_active(void);
const char *tiles_ov_mode_name(uint8_t mode);
/* True while the active mode overrides at least one of the group's fields. */
bool tiles_ov_group_live(uint8_t group);

/* The global settings' side: their value (set aside while overridden). */
tiles_setting_value_t tiles_ov_global_get(uint8_t field);
void tiles_ov_global_set(uint8_t field, tiles_setting_value_t value);
/* The global value of a field while the active mode overrides it; false
 * when the module holds the global one (play_state saves the scale). */
bool tiles_ov_stashed(uint8_t field, tiles_setting_value_t *value);

/* The per-mode settings' side; the next service puts them in place. */
tiles_setting_value_t tiles_ov_mode_get(uint8_t mode, uint8_t field);
void tiles_ov_mode_set(uint8_t mode, uint8_t field, tiles_setting_value_t value);
bool tiles_ov_on(uint8_t mode, uint8_t group);
void tiles_ov_set_on(uint8_t mode, uint8_t group, bool on);
