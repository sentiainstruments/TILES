#include "mode_overrides.h"

#include <stddef.h>

static const char *const k_mode_names[TILES_OV_MODES] = {
    "melodic", "duet", "bass", "prism", "bounce", "ripples", "sand", "orbits", "cradle", "sequencer", "drums", "deck",
};

static const tiles_ov_field_t *s_fields; /* NULL until init */
static tiles_setting_value_t s_value[TILES_OV_MODES][TILES_OVF_COUNT];
static bool s_on[TILES_OV_MODES][TILES_OV_GROUPS];
static tiles_setting_value_t s_global[TILES_OVF_COUNT]; /* while overridden */
static int8_t s_active = TILES_OV_NONE;

static bool overridden(uint8_t group) {
    return s_fields != NULL && s_active >= 0 && s_on[s_active][group];
}

static void capture(uint8_t mode, uint8_t group) {
    for (uint8_t f = 0; f < TILES_OVF_COUNT; f++) {
        if (s_fields[f].group == group) {
            s_value[mode][f] = s_fields[f].get();
        }
    }
}

static void apply(uint8_t mode, uint8_t group) {
    for (uint8_t f = 0; f < TILES_OVF_COUNT; f++) {
        if (s_fields[f].group == group) {
            s_fields[f].set(s_value[mode][f]);
        }
    }
}

static void set_aside(uint8_t group) {
    for (uint8_t f = 0; f < TILES_OVF_COUNT; f++) {
        if (s_fields[f].group == group) {
            s_global[f] = s_fields[f].get();
        }
    }
}

static void put_back(uint8_t group) {
    for (uint8_t f = 0; f < TILES_OVF_COUNT; f++) {
        if (s_fields[f].group == group) {
            s_fields[f].set(s_global[f]);
        }
    }
}

void tiles_ov_init(const tiles_ov_field_t *fields) {
    for (uint8_t f = 0; f < TILES_OVF_COUNT; f++) {
        tiles_setting_value_t start = fields[f].fixed_initial ? fields[f].initial : fields[f].get();
        for (uint8_t m = 0; m < TILES_OV_MODES; m++) {
            s_value[m][f] = start;
        }
    }
    for (uint8_t m = 0; m < TILES_OV_MODES; m++) {
        for (uint8_t g = 0; g < TILES_OV_GROUPS; g++) {
            s_on[m][g] = false;
        }
    }
    s_fields = fields;
}

void tiles_ov_enter(int8_t mode) {
    mode = mode >= 0 && mode < (int8_t)TILES_OV_MODES ? mode : TILES_OV_NONE;
    if (mode == s_active) {
        return;
    }
    if (s_fields != NULL) {
        for (uint8_t g = 0; g < TILES_OV_GROUPS; g++) {
            bool was = overridden(g), will = mode >= 0 && s_on[mode][g];
            if (was) {
                capture((uint8_t)s_active, g); /* changes made on the device while there */
            }
            if (will) {
                if (!was) {
                    set_aside(g);
                }
                apply((uint8_t)mode, g);
            } else if (was) {
                put_back(g);
            }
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

tiles_setting_value_t tiles_ov_global_get(uint8_t field) {
    return overridden(s_fields[field].group) ? s_global[field] : s_fields[field].get();
}

void tiles_ov_global_set(uint8_t field, tiles_setting_value_t value) {
    if (overridden(s_fields[field].group)) {
        s_global[field] = value;
    } else {
        s_fields[field].set(value);
    }
}

bool tiles_ov_stashed(uint8_t field, tiles_setting_value_t *value) {
    if (s_fields == NULL || field >= TILES_OVF_COUNT || !overridden(s_fields[field].group)) {
        return false;
    }
    *value = s_global[field];
    return true;
}

tiles_setting_value_t tiles_ov_mode_get(uint8_t mode, uint8_t field) {
    if ((int8_t)mode == s_active && overridden(s_fields[field].group)) {
        return s_fields[field].get();
    }
    return s_value[mode][field];
}

void tiles_ov_mode_set(uint8_t mode, uint8_t field, tiles_setting_value_t value) {
    s_value[mode][field] = value;
    if ((int8_t)mode == s_active && overridden(s_fields[field].group)) {
        s_fields[field].set(value);
    }
}

bool tiles_ov_on(uint8_t mode, uint8_t group) {
    return s_on[mode][group];
}

void tiles_ov_set_on(uint8_t mode, uint8_t group, bool on) {
    if (s_on[mode][group] == on) {
        return;
    }
    bool live = s_fields != NULL && (int8_t)mode == s_active;
    if (live && on) {
        set_aside(group);
        s_on[mode][group] = true;
        apply(mode, group);
    } else if (live) {
        capture(mode, group);
        s_on[mode][group] = false;
        put_back(group);
    } else {
        s_on[mode][group] = on;
    }
}
