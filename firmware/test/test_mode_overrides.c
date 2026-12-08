/* profiles/mode_overrides.c on the computer, over a fake module per
 * field: a mode's own value takes over in that mode once it's off the
 * default, and the global one is back outside it; a global edit made
 * meanwhile lands on the global value; a change made on TILES to an
 * overridden field is a global change; a group switched off follows the
 * global values; the play state sees the global scale. */

#include "mode_overrides.h"

#include <assert.h>
#include <stdio.h>

static tiles_setting_value_t g_module[TILES_OVF_COUNT];

#define FAKE(f)                                                                  \
    static tiles_setting_value_t get_##f(void) { return g_module[f]; }           \
    static void set_##f(tiles_setting_value_t v) { g_module[f] = v; }
FAKE(0) FAKE(1) FAKE(2) FAKE(3) FAKE(4) FAKE(5) FAKE(6) FAKE(7) FAKE(8) FAKE(9) FAKE(10)
FAKE(11) FAKE(12) FAKE(13) FAKE(14) FAKE(15) FAKE(16) FAKE(17) FAKE(18) FAKE(19) FAKE(20)
_Static_assert(TILES_OVF_COUNT == 21, "a fake a field");

#define S(f) {TILES_OV_SCALE, get_##f, set_##f, true, {.u = 0}}
#define L(f) {TILES_OV_LIGHTING, get_##f, set_##f, false, {.u = 0}}
#define E(f) {TILES_OV_EXPRESSION, get_##f, set_##f, false, {.u = 0}}
static const tiles_ov_field_t FIELDS[TILES_OVF_COUNT] = {
    S(0), S(1), L(2), L(3), L(4), L(5), L(6), L(7), E(8), E(9), E(10),
    E(11), E(12), E(13), E(14), E(15), E(16), E(17), E(18), E(19), E(20),
};

static tiles_setting_value_t U(uint32_t v) {
    tiles_setting_value_t x = {.u = v};
    return x;
}

int main(void) {
    enum { MELODIC = 0, DUET = 1, PRISM = 3 };
    for (uint8_t f = 0; f < TILES_OVF_COUNT; f++) {
        g_module[f] = U(100u + f); /* the firmware defaults */
    }
    tiles_ov_service(MELODIC); /* before init (op_mode starts first): nothing moves */
    tiles_ov_init(FIELDS);
    assert(tiles_ov_mode_get(DUET, TILES_OVF_ROOT).u == 102u);      /* a mode starts at the defaults */
    assert(tiles_ov_mode_get(DUET, TILES_OVF_SCALE_NAME).u == 0u);  /* the scale's fixed default */
    assert(tiles_ov_on(DUET, TILES_OV_LIGHTING));                    /* switches start on */
    tiles_ov_service(MELODIC);
    tiles_setting_value_t v;
    assert(!tiles_ov_stashed(TILES_OVF_ROOT, &v) && !tiles_ov_group_live(TILES_OV_LIGHTING));

    /* A global colour from the app: every mode at its default follows it. */
    tiles_ov_global_set(TILES_OVF_ROOT, U(7u));
    tiles_ov_service(MELODIC);
    assert(g_module[TILES_OVF_ROOT].u == 7u);

    /* Melodic's own colour, set from the app, takes over in melodic. */
    tiles_ov_mode_set(MELODIC, TILES_OVF_ROOT, U(55u));
    tiles_ov_service(MELODIC);
    assert(g_module[TILES_OVF_ROOT].u == 55u && tiles_ov_global_get(TILES_OVF_ROOT).u == 7u);
    assert(tiles_ov_group_live(TILES_OV_LIGHTING) && tiles_ov_stashed(TILES_OVF_ROOT, &v) && v.u == 7u);
    assert(g_module[TILES_OVF_THIRD].u == 103u && g_module[TILES_OVF_BEND_MODE].u == 110u); /* the rest follow */

    /* A global edit meanwhile lands on the global value, not the pads. */
    tiles_ov_global_set(TILES_OVF_ROOT, U(8u));
    tiles_ov_service(MELODIC);
    assert(g_module[TILES_OVF_ROOT].u == 55u && tiles_ov_global_get(TILES_OVF_ROOT).u == 8u);

    /* Changed on TILES: global. Not overridden, it's simply the global value;
     * overridden, the global one takes it and melodic keeps its own. */
    g_module[TILES_OVF_THIRD] = U(66u);
    g_module[TILES_OVF_ROOT] = U(99u);
    tiles_ov_service(MELODIC);
    assert(g_module[TILES_OVF_THIRD].u == 66u && tiles_ov_global_get(TILES_OVF_THIRD).u == 66u);
    assert(g_module[TILES_OVF_ROOT].u == 55u && tiles_ov_global_get(TILES_OVF_ROOT).u == 99u);
    assert(tiles_ov_mode_get(MELODIC, TILES_OVF_ROOT).u == 55u && tiles_ov_mode_get(MELODIC, TILES_OVF_THIRD).u == 103u);

    /* Duet has none of its own: the global colours. */
    tiles_ov_service(DUET);
    assert(g_module[TILES_OVF_ROOT].u == 99u && g_module[TILES_OVF_THIRD].u == 66u);
    assert(!tiles_ov_group_live(TILES_OV_LIGHTING));

    /* The app changes melodic's colour while it plays; back to the default,
     * melodic follows the global one again. */
    tiles_ov_service(MELODIC);
    tiles_ov_mode_set(MELODIC, TILES_OVF_ROOT, U(56u));
    tiles_ov_service(MELODIC);
    assert(g_module[TILES_OVF_ROOT].u == 56u);
    tiles_ov_mode_set(MELODIC, TILES_OVF_ROOT, U(102u));
    tiles_ov_service(MELODIC);
    assert(g_module[TILES_OVF_ROOT].u == 99u && !tiles_ov_stashed(TILES_OVF_ROOT, &v));

    /* Switched off: the global values, melodic's own kept for later. */
    tiles_ov_mode_set(MELODIC, TILES_OVF_ROOT, U(57u));
    tiles_ov_set_on(MELODIC, TILES_OV_LIGHTING, false);
    tiles_ov_service(MELODIC);
    assert(g_module[TILES_OVF_ROOT].u == 99u);
    tiles_ov_set_on(MELODIC, TILES_OV_LIGHTING, true);
    tiles_ov_service(MELODIC);
    assert(g_module[TILES_OVF_ROOT].u == 57u);

    /* Prism's own scale; picked on TILES there, the scale is global. */
    g_module[TILES_OVF_SCALE_NAME] = U(4u);
    tiles_ov_mode_set(PRISM, TILES_OVF_SCALE_NAME, U(9u));
    tiles_ov_service(PRISM);
    assert(g_module[TILES_OVF_SCALE_NAME].u == 9u && g_module[TILES_OVF_ROOT].u == 99u);
    assert(tiles_ov_stashed(TILES_OVF_SCALE_NAME, &v) && v.u == 4u);
    g_module[TILES_OVF_SCALE_NAME] = U(5u);
    tiles_ov_service(PRISM);
    assert(g_module[TILES_OVF_SCALE_NAME].u == 9u && tiles_ov_stashed(TILES_OVF_SCALE_NAME, &v) && v.u == 5u);

    /* Straight from one overriding mode to another, then to none. */
    tiles_ov_service(MELODIC);
    assert(g_module[TILES_OVF_SCALE_NAME].u == 5u && g_module[TILES_OVF_ROOT].u == 57u);
    tiles_ov_service(TILES_OV_NONE);
    assert(g_module[TILES_OVF_ROOT].u == 99u && g_module[TILES_OVF_SCALE_NAME].u == 5u);
    assert(!tiles_ov_stashed(TILES_OVF_SCALE_NAME, &v) && tiles_ov_active() == TILES_OV_NONE);
    tiles_ov_service(42); /* out of range: none */
    assert(tiles_ov_active() == TILES_OV_NONE);

    printf("mode overrides: all tests pass\n");
    return 0;
}
