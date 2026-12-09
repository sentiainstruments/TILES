#include "response_curve.h"

#include <math.h>

static float clamp01(float v) {
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

bool tiles_curve_is_linear(const tiles_curve_t *c) {
    return fabsf(c->low - TILES_CURVE_LINEAR_LOW) < 1e-6f && fabsf(c->high - TILES_CURVE_LINEAR_HIGH) < 1e-6f;
}

float tiles_curve_apply(const tiles_curve_t *c, float x) {
    x = clamp01(x);
    if (tiles_curve_is_linear(c)) {
        return x;
    }
    float lo = clamp01(c->low), hi = clamp01(c->high);
    hi = hi < lo ? lo : hi;
    const float y[4] = {0.0f, lo, hi, 1.0f};
    float s[3], m[4];
    for (int i = 0; i < 3; i++) {
        s[i] = (y[i + 1] - y[i]) * 3.0f; /* the segments are 1/3 wide */
    }
    m[0] = s[0];
    m[3] = s[2];
    for (int i = 1; i < 3; i++) {
        float mean = 0.5f * (s[i - 1] + s[i]), cap = 3.0f * fminf(s[i - 1], s[i]);
        m[i] = fminf(mean, cap); /* never overshoots: the curve stays monotone */
    }
    int i = (int)(x * 3.0f);
    i = i > 2 ? 2 : i;
    float t = x * 3.0f - (float)i, h = 1.0f / 3.0f;
    float t2 = t * t, t3 = t2 * t;
    float out = (2.0f * t3 - 3.0f * t2 + 1.0f) * y[i] + (t3 - 2.0f * t2 + t) * h * m[i] +
                (-2.0f * t3 + 3.0f * t2) * y[i + 1] + (t3 - t2) * h * m[i + 1];
    return clamp01(out);
}
