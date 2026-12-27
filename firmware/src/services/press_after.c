#include "press_after.h"

void tiles_press_after_start(tiles_press_after_t *p, uint32_t now_ms) {
    synth_press_start(&p->press);
    p->last_ms = now_ms;
}

float tiles_press_after_step(tiles_press_after_t *p, float depth, float full, uint32_t now_ms) {
    float dt_s = (float)(now_ms - p->last_ms) * 0.001f;
    p->last_ms = now_ms;
    return synth_press_added(&p->press, depth / full, dt_s) * full;
}
