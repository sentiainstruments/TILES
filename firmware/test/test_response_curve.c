/* services/response_curve.c: the straight line is exact, each curve goes
 * through its two points and the ends, never falls, and matches the
 * companion app's drawing (its Bezier path, worked out here on its own). */

#include "response_curve.h"

#include <math.h>
#include <stdio.h>

static int s_failures;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);     \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
            s_failures++;                                   \
        }                                                   \
    } while (0)

/* The app's path (ResponseCurveEditor.tsx getPath): three cubic Beziers,
 * control points a third of a segment along each end's tangent. */
static float app_curve(float low, float high, float x) {
    const float xs[4] = {0.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f}, y[4] = {0.0f, low, high, 1.0f};
    float s[3], m[4];
    for (int i = 0; i < 3; i++) {
        s[i] = (y[i + 1] - y[i]) / (xs[i + 1] - xs[i]);
    }
    m[0] = s[0];
    m[3] = s[2];
    for (int i = 1; i < 3; i++) {
        m[i] = fminf((s[i - 1] + s[i]) / 2.0f, 3.0f * fminf(s[i - 1], s[i]));
    }
    int i = x >= 2.0f / 3.0f ? 2 : x >= 1.0f / 3.0f ? 1 : 0;
    float dx = (xs[i + 1] - xs[i]) / 3.0f, t = (x - xs[i]) / (xs[i + 1] - xs[i]), u = 1.0f - t;
    float p0 = y[i], p1 = y[i] + m[i] * dx, p2 = y[i + 1] - m[i + 1] * dx, p3 = y[i + 1];
    return u * u * u * p0 + 3.0f * u * u * t * p1 + 3.0f * u * t * t * p2 + t * t * t * p3;
}

int main(void) {
    const tiles_curve_t linear = {TILES_CURVE_LINEAR_LOW, TILES_CURVE_LINEAR_HIGH};
    CHECK(tiles_curve_is_linear(&linear), "the default isn't linear");
    for (int k = 0; k <= 1000; k++) {
        float x = (float)k / 1000.0f;
        CHECK(tiles_curve_apply(&linear, x) == x, "linear at %.3f", (double)x);
    }
    /* The app's presets: gentle, strong, S-curve; and two extremes. */
    const tiles_curve_t curves[] = {{0.16f, 0.47f}, {0.53f, 0.86f}, {0.13f, 0.87f}, {0.02f, 0.98f}, {0.5f, 0.5f}};
    for (unsigned c = 0; c < sizeof(curves) / sizeof(curves[0]); c++) {
        const tiles_curve_t *cv = &curves[c];
        CHECK(!tiles_curve_is_linear(cv), "curve %u read as linear", c);
        CHECK(tiles_curve_apply(cv, 0.0f) == 0.0f && fabsf(tiles_curve_apply(cv, 1.0f) - 1.0f) < 1e-6f,
              "curve %u: ends moved", c);
        CHECK(fabsf(tiles_curve_apply(cv, 1.0f / 3.0f) - cv->low) < 1e-5f, "curve %u: misses its low point", c);
        CHECK(fabsf(tiles_curve_apply(cv, 2.0f / 3.0f) - cv->high) < 1e-5f, "curve %u: misses its high point", c);
        float last = 0.0f, worst = 0.0f;
        for (int k = 0; k <= 3000; k++) {
            float x = (float)k / 3000.0f, y = tiles_curve_apply(cv, x);
            CHECK(y >= last - 1e-6f, "curve %u falls at %.4f", c, (double)x);
            last = y;
            worst = fmaxf(worst, fabsf(y - app_curve(cv->low, cv->high, x)));
        }
        CHECK(worst < 1e-5f, "curve %u: %.6f off the app's drawing", c, (double)worst);
    }
    const tiles_curve_t crossed = {0.6f, 0.3f}; /* high below low: reads as low */
    CHECK(fabsf(tiles_curve_apply(&crossed, 2.0f / 3.0f) - 0.6f) < 1e-5f, "crossed points");
    CHECK(tiles_curve_apply(&curves[0], -1.0f) == 0.0f && fabsf(tiles_curve_apply(&curves[0], 2.0f) - 1.0f) < 1e-6f,
          "input outside 0-1 isn't clamped");
    if (s_failures) {
        printf("response curve: %d failures\n", s_failures);
        return 1;
    }
    printf("response curve: all tests pass\n");
    return 0;
}
