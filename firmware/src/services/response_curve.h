#pragma once

/* A response curve the companion app draws with two points: the output at
 * 1/3 and 2/3 of the input, the ends fixed at (0,0) and (1,1), joined by a
 * monotone cubic Hermite (the app's ResponseCurveEditor, the same maths).
 * Pure; tested in test_response_curve.c. */

#include <stdbool.h>

typedef struct {
    float low, high;
} tiles_curve_t;

#define TILES_CURVE_LINEAR_LOW (1.0f / 3.0f)
#define TILES_CURVE_LINEAR_HIGH (2.0f / 3.0f)

/* The straight line: callers keep their exact old maths for it. */
bool tiles_curve_is_linear(const tiles_curve_t *c);

/* x in 0-1 (clamped) to 0-1. `high` below `low` reads as `low`. */
float tiles_curve_apply(const tiles_curve_t *c, float x);
