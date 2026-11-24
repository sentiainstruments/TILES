#include "controls.h"

#include "board_layout.h"
#include "buttons.h"

static int16_t s_turns[TILES_CONTROL_COUNT];
static bool s_held[TILES_CONTROL_COUNT], s_clicked[TILES_CONTROL_COUNT];

void tiles_controls_turn(uint8_t control, int16_t detents) {
    if (control < TILES_CONTROL_COUNT) {
        int32_t t = s_turns[control] + detents;
        s_turns[control] = (int16_t)(t > 1000 ? 1000 : t < -1000 ? -1000 : t);
    }
}

void tiles_controls_press(uint8_t control, bool down) {
    if (control >= TILES_CONTROL_COUNT) {
        return;
    }
    if (s_held[control] && !down) {
        s_clicked[control] = true;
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
    return tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID);
}
