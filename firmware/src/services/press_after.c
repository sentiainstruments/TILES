#include "press_after.h"

void tiles_press_after_start(tiles_press_after_t *p, uint32_t now_ms) {
    p->on_ms = now_ms;
    p->rest = 0.0f;
}

float tiles_press_after_step(tiles_press_after_t *p, float depth, float full, uint32_t now_ms) {
    if (now_ms - p->on_ms < TILES_PRESS_AFTER_STRIKE_MS) {
        float most = TILES_PRESS_AFTER_REST_MAX * full;
        p->rest = depth < most ? depth : most;
        return 0.0f;
    }
    if (depth < p->rest) {
        p->rest = depth;
    }
    float from = p->rest + TILES_PRESS_AFTER_DEAD * full;
    return depth > from ? (depth - from) * full / (full - from) : 0.0f;
}
