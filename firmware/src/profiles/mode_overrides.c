#include "mode_overrides.h"

#include <stddef.h>

static const char *const k_mode_names[TILES_OV_MODES] = {
    "melodic", "duet", "bass", "prism", "bounce", "ripples", "sand", "orbits", "cradle", "sequencer", "drums", "deck",
};

static const tiles_ov_field_t *s_fields; /* NULL until init */
static tiles_setting_value_t s_default[TILES_OVF_COUNT];
static tiles_setting_value_t s_value[TILES_OV_MODES][TILES_OVF_COUNT];
static bool s_on[TILES_OV_MODES][TILES_OV_GROUPS];
/* Per field: the module holds the active mode's value (`live`): the value
 * put, what the module read back (`applied`: a setter may round it), and
 * meanwhile the global one. */
static bool s_live[TILES_OVF_COUNT];
static tiles_setting_value_t s_put[TILES_OVF_COUNT], s_applied[TILES_OVF_COUNT];
static tiles_setting_value_t s_global[TILES_OVF_COUNT];
static int8_t s_active = TILES_OV_NONE;

static bool wants(int8_t mode, uint8_t f) {
    return mode >= 0 && s_on[mode][s_fields[f].group] && s_value[mode][f].u != s_default[f].u;
}

void tiles_ov_init(const tiles_ov_field_t *fields) {
    for (uint8_t f = 0; f < TILES_OVF_COUNT; f++) {
        s_default[f] = fields[f].fixed_default ? fields[f].fixed : fields[f].get();
        s_live[f] = false;
        for (uint8_t m = 0; m < TILES_OV_MODES; m++) {
            s_value[m][f] = s_default[f];
        }
    }
    for (uint8_t m = 0; m < TILES_OV_MODES; m++) {
        for (uint8_t g = 0; g < TILES_OV_GROUPS; g++) {
            s_on[m][g] = true;
        }
    }
    s_fields = fields;
}

void tiles_ov_service(int8_t mode) {
    mode = mode >= 0 && mode < (int8_t)TILES_OV_MODES ? mode : TILES_OV_NONE;
    for (uint8_t f = 0; s_fields != NULL && f < TILES_OVF_COUNT; f++) {
        const tiles_ov_field_t *fd = &s_fields[f];
        bool put = !s_live[f] || mode != s_active || s_value[mode >= 0 ? mode : 0][f].u != s_put[f].u;
        if (s_live[f] && fd->get().u != s_applied[f].u) {
            s_global[f] = fd->get(); /* changed on TILES: that's a global change */
            put = true;
        }
        if (!wants(mode, f)) {
            if (s_live[f]) {
                fd->set(s_global[f]);
                s_live[f] = false;
            }
            continue;
        }
        if (!s_live[f]) {
            s_global[f] = fd->get();
            s_live[f] = true;
        }
        if (put) {
            fd->set(s_value[mode][f]);
            s_put[f] = s_value[mode][f];
            s_applied[f] = fd->get();
        }
    }
    s_active = mode;
}

int8_t tiles_ov_active(void) {
    return s_active;
}

const char *tiles_ov_mode_name(uint8_t mode) {
    return mode < TILES_OV_MODES ? k_mode_names[mode] : "";
}

bool tiles_ov_group_live(uint8_t group) {
    for (uint8_t f = 0; s_fields != NULL && f < TILES_OVF_COUNT; f++) {
        if (s_live[f] && s_fields[f].group == group) {
            return true;
        }
    }
    return false;
}

tiles_setting_value_t tiles_ov_global_get(uint8_t field) {
    return s_live[field] ? s_global[field] : s_fields[field].get();
}

void tiles_ov_global_set(uint8_t field, tiles_setting_value_t value) {
    if (s_live[field]) {
        s_global[field] = value;
    } else {
        s_fields[field].set(value);
    }
}

bool tiles_ov_stashed(uint8_t field, tiles_setting_value_t *value) {
    if (s_fields == NULL || field >= TILES_OVF_COUNT || !s_live[field]) {
        return false;
    }
    *value = s_global[field];
    return true;
}

tiles_setting_value_t tiles_ov_mode_get(uint8_t mode, uint8_t field) {
    return s_value[mode][field];
}

void tiles_ov_mode_set(uint8_t mode, uint8_t field, tiles_setting_value_t value) {
    s_value[mode][field] = value;
}

bool tiles_ov_on(uint8_t mode, uint8_t group) {
    return s_on[mode][group];
}

void tiles_ov_set_on(uint8_t mode, uint8_t group, bool on) {
    s_on[mode][group] = on;
}
