/* profiles/mode_overrides.c on the computer, over a fake module per
 * field: a mode's override puts its values in place while it's active
 * and the global ones back after; global edits made meanwhile land on
 * the global values; changes made on the device while a mode overrides
 * are kept as that mode's; the play state sees the global scale. */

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
    tiles_ov_enter(MELODIC); /* before init (op_mode starts first): nothing moves */
    tiles_ov_init(FIELDS);
    assert(tiles_ov_mode_get(DUET, TILES_OVF_ROOT).u == 102u);      /* a mode starts at the defaults */
    assert(tiles_ov_mode_get(DUET, TILES_OVF_SCALE_NAME).u == 0u);  /* the scale's fixed start */
    tiles_setting_value_t v;
    assert(!tiles_ov_stashed(TILES_OVF_SCALE_NAME, &v));

    /* The global colour edited, then melodic's lighting override turned on
     * while melodic plays: its own colour goes in, the global waits. */
    tiles_ov_global_set(TILES_OVF_ROOT, U(7u));
    assert(g_module[TILES_OVF_ROOT].u == 7u);
    tiles_ov_mode_set(MELODIC, TILES_OVF_ROOT, U(55u));
    assert(g_module[TILES_OVF_ROOT].u == 7u);                       /* not on yet */
    tiles_ov_set_on(MELODIC, TILES_OV_LIGHTING, true);
    assert(g_module[TILES_OVF_ROOT].u == 55u && tiles_ov_global_get(TILES_OVF_ROOT).u == 7u);
    assert(g_module[TILES_OVF_BEND_MODE].u == 110u);                 /* other groups untouched */

    /* A global edit meanwhile lands on the global value, not the pads. */
    tiles_ov_global_set(TILES_OVF_ROOT, U(8u));
    assert(g_module[TILES_OVF_ROOT].u == 55u && tiles_ov_global_get(TILES_OVF_ROOT).u == 8u);
    /* A change made on the device while overridden is melodic's. */
    g_module[TILES_OVF_THIRD] = U(66u);
    assert(tiles_ov_mode_get(MELODIC, TILES_OVF_THIRD).u == 66u);

    /* Duet has no override: the global colours come back, melodic keeps its. */
    tiles_ov_enter(DUET);
    assert(g_module[TILES_OVF_ROOT].u == 8u && g_module[TILES_OVF_THIRD].u == 103u);
    assert(tiles_ov_mode_get(MELODIC, TILES_OVF_ROOT).u == 55u && tiles_ov_mode_get(MELODIC, TILES_OVF_THIRD).u == 66u);
    tiles_ov_mode_set(MELODIC, TILES_OVF_ROOT, U(56u));              /* edited while away: stored only */
    assert(g_module[TILES_OVF_ROOT].u == 8u);

    /* Prism overrides the scale, set while away; entering puts it in, and
     * the play state still sees the global scale. */
    g_module[TILES_OVF_SCALE_NAME] = U(4u);                           /* the global scale, on the device */
    tiles_ov_mode_set(PRISM, TILES_OVF_SCALE_NAME, U(9u));
    tiles_ov_set_on(PRISM, TILES_OV_SCALE, true);
    assert(g_module[TILES_OVF_SCALE_NAME].u == 4u);
    tiles_ov_enter(PRISM);
    assert(g_module[TILES_OVF_SCALE_NAME].u == 9u);
    assert(tiles_ov_stashed(TILES_OVF_SCALE_NAME, &v) && v.u == 4u);
    assert(!tiles_ov_stashed(TILES_OVF_ROOT, &v));                    /* prism keeps the global lighting */

    /* Straight from one override to another: each mode's own values. */
    tiles_ov_set_on(PRISM, TILES_OV_LIGHTING, true);
    tiles_ov_enter(PRISM == 3 ? MELODIC : PRISM);
    assert(g_module[TILES_OVF_ROOT].u == 56u && g_module[TILES_OVF_SCALE_NAME].u == 4u);
    tiles_ov_enter(PRISM);
    assert(g_module[TILES_OVF_ROOT].u == 102u);                       /* prism's own, the defaults */
    assert(tiles_ov_global_get(TILES_OVF_ROOT).u == 8u);

    /* Turning prism's lighting off while it plays: the global is back. */
    g_module[TILES_OVF_ROOT] = U(77u);
    tiles_ov_set_on(PRISM, TILES_OV_LIGHTING, false);
    assert(g_module[TILES_OVF_ROOT].u == 8u && tiles_ov_mode_get(PRISM, TILES_OVF_ROOT).u == 77u);

    /* A mode with no overrides: everything global. */
    tiles_ov_enter(TILES_OV_NONE);
    assert(g_module[TILES_OVF_SCALE_NAME].u == 4u && g_module[TILES_OVF_ROOT].u == 8u);
    assert(!tiles_ov_stashed(TILES_OVF_SCALE_NAME, &v) && tiles_ov_active() == TILES_OV_NONE);
    tiles_ov_enter(42); /* out of range: none */
    assert(tiles_ov_active() == TILES_OV_NONE);
    assert(tiles_ov_on(MELODIC, TILES_OV_LIGHTING) && !tiles_ov_on(DUET, TILES_OV_LIGHTING));

    printf("mode overrides: all tests pass\n");
    return 0;
}
