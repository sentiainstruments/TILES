/* services/press_after.c: pressure counted from where the strike settled. */

#include "press_after.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

#define FULL 1450.0f

int main(void) {
    tiles_press_after_t p;
    uint32_t t = 0xFFFFFFC0u; /* the clock wraps inside the strike */
    tiles_press_after_start(&p, t);
    /* The strike itself is 0, however deep. */
    for (uint32_t ms = 0; ms < TILES_PRESS_AFTER_STRIKE_MS; ms++) {
        assert(tiles_press_after_step(&p, (float)ms * 10.0f, FULL, t + ms) == 0.0f);
    }
    t += TILES_PRESS_AFTER_STRIKE_MS;
    /* Held where it settled: still 0. Leaning in rises to a full press. */
    assert(tiles_press_after_step(&p, 890.0f, FULL, t) == 0.0f);
    float last = 0.0f;
    for (float d = 890.0f; d <= FULL; d += 10.0f) {
        float a = tiles_press_after_step(&p, d, FULL, ++t);
        assert(a >= last && a <= d + 0.01f);
        last = a;
    }
    assert(fabsf(tiles_press_after_step(&p, FULL, FULL, ++t) - FULL) < 0.5f);
    /* Easing off is 0 again, and leaning in from there swells sooner. */
    assert(tiles_press_after_step(&p, 500.0f, FULL, ++t) == 0.0f);
    assert(tiles_press_after_step(&p, 890.0f, FULL, ++t) > 500.0f);
    /* A strike past a full press still leaves the last quarter. */
    tiles_press_after_start(&p, t);
    assert(tiles_press_after_step(&p, 2200.0f, FULL, t) == 0.0f);
    assert(tiles_press_after_step(&p, 1100.0f, FULL, t + 200u) == 0.0f);
    assert(tiles_press_after_step(&p, FULL, FULL, t + 201u) > FULL - 1.0f);
    printf("press_after tests: all pass\n");
    return 0;
}
