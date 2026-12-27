/* services/press_after.c and the rule it shares with TILES's own sounds
 * (audio/synth_dsp.h): a finger that lands and holds adds nothing, however
 * hard or slowly it came down; leaning in reaches a full press. */

#include "press_after.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

#define FULL 1350.0f

static tiles_press_after_t s_p;
static uint32_t s_t = 0xFFFFFFC0u; /* the clock wraps inside the first strike */

static float at(float share) {
    s_t += 2u;
    return tiles_press_after_step(&s_p, share * FULL, FULL, s_t) / FULL;
}

/* Down to `to` over land_ms, then held for a second; the most it added. */
static float strike(float to, uint32_t land_ms) {
    float most = 0.0f;
    tiles_press_after_start(&s_p, s_t);
    for (uint32_t ms = 0; ms < land_ms; ms += 2u) {
        most = fmaxf(most, at(to * (float)ms / (float)land_ms));
    }
    for (uint32_t ms = 0; ms < 1000u; ms += 2u) {
        most = fmaxf(most, at(to + 0.02f * sinf((float)ms * 0.02f))); /* a hand is never quite still */
    }
    return most;
}

/* From `from`, leaned in to `to` over ms; what it adds there. */
static float lean(float from, float to, uint32_t ms) {
    float last = 0.0f;
    for (uint32_t i = 0; i <= ms; i += 2u) {
        float a = at(from + (to - from) * (float)i / (float)ms);
        assert(a >= last - 1e-4f && a <= 1.0f);
        last = a;
    }
    return last;
}

int main(void) {
    static const float k_strike[] = {0.15f, 0.45f, 0.66f, 0.86f, 1.0f};
    static const uint32_t k_land[] = {10u, 30u, 90u, 160u};
    for (uint32_t i = 0; i < 5u; i++) {
        for (uint32_t k = 0; k < 4u; k++) {
            float still = strike(k_strike[i], k_land[k]);
            assert(still < 0.02f);
        }
        /* At most a little over half a full press more, wherever it settled. */
        strike(k_strike[i], 20u);
        float need = fminf(fmaxf(1.0f - k_strike[i], 0.31f), 0.51f) + 0.03f;
        assert(lean(k_strike[i], k_strike[i] + need, 300u) > 0.98f);
    }
    /* Easing off is 0 again, and leaning in from there swells sooner. */
    strike(0.66f, 20u);
    assert(at(0.4f) == 0.0f);
    assert(at(0.66f) > 0.35f);
    printf("press_after tests: all pass\n");
    return 0;
}
