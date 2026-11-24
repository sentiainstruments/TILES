#include "controls.h"

#include "board_layout.h"
#include "buttons.h"

#include "pico/time.h"

/* A second click on the push within this is the metronome (a guess, to
 * try on the board: standalone-recorder.md, open question 2). */
#define DOUBLE_MS 300u

static int16_t s_turns[TILES_CONTROL_COUNT];
static bool s_held[TILES_CONTROL_COUNT], s_clicked[TILES_CONTROL_COUNT];
static bool s_latched, s_metronome, s_push_used;
static uint32_t s_latch_ms;

void tiles_controls_turn(uint8_t control, int16_t detents) {
    if (control >= TILES_CONTROL_COUNT) {
        return;
    }
    int32_t t = s_turns[control] + detents;
    s_turns[control] = (int16_t)(t > 1000 ? 1000 : t < -1000 ? -1000 : t);
    if (s_held[TILES_CONTROL_ENC]) {
        s_push_used = true; /* a turn while the push is held: a combo, not a click */
    }
}

void tiles_controls_press(uint8_t control, bool down) {
    if (control >= TILES_CONTROL_COUNT) {
        return;
    }
    if (control == TILES_CONTROL_ENC && down && !s_held[control]) {
        s_push_used = false;
    }
    if (s_held[control] && !down) {
        if (control != TILES_CONTROL_ENC) {
            s_clicked[control] = true;
        } else if (!s_push_used) {
            uint32_t now = to_ms_since_boot(get_absolute_time());
            if (!s_latched) {
                s_latched = true;
                s_latch_ms = now;
            } else {
                if (now - s_latch_ms < DOUBLE_MS) {
                    s_metronome = true;
                }
                s_latched = false;
            }
        }
    }
    s_held[control] = down;
}

int16_t tiles_controls_take_turns(uint8_t control) {
    if (control >= TILES_CONTROL_COUNT) {
        return 0;
    }
    int16_t t = s_turns[control];
    s_turns[control] = 0;
    return t;
}

bool tiles_controls_take_click(uint8_t control) {
    if (control >= TILES_CONTROL_COUNT) {
        return false;
    }
    bool c = s_clicked[control];
    s_clicked[control] = false;
    return c;
}

bool tiles_controls_held(uint8_t control) {
    return control < TILES_CONTROL_COUNT && s_held[control];
}

bool tiles_controls_shift(void) {
    return s_latched || s_held[TILES_CONTROL_ENC] || tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID);
}

void tiles_controls_shift_used(void) {
    s_latched = false;
    if (s_held[TILES_CONTROL_ENC]) {
        s_push_used = true;
    }
}

bool tiles_controls_shift_latched(void) {
    return s_latched;
}

bool tiles_controls_take_metronome(void) {
    bool m = s_metronome;
    s_metronome = false;
    return m;
}
