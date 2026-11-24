#pragma once

/* The First Edition's scroll wheel, rotary encoder and the click of its
 * volume pot (the pot itself is analog, on the audio out), as turns and
 * presses the screens take. Until that board exists the computer plays
 * them (INPUT, usb_vendor.c; tools/controls/); its drivers will call the
 * same two functions. Shift is circle held. */

#include <stdbool.h>
#include <stdint.h>

enum {
    TILES_CONTROL_WHEEL = 0, /* turn: rows, pages (no click) */
    TILES_CONTROL_ENC,       /* turn: tempo, a held step's pitch */
    TILES_CONTROL_POT,       /* the volume pot's click: record */
    TILES_CONTROL_COUNT
};

void tiles_controls_turn(uint8_t control, int16_t detents);
void tiles_controls_press(uint8_t control, bool down);

/* Detents turned since the last take (positive: clockwise, or the wheel
 * rolled away from you). */
int16_t tiles_controls_take_turns(uint8_t control);
/* A press-and-release since the last take. */
bool tiles_controls_take_click(uint8_t control);
bool tiles_controls_held(uint8_t control);

/* Circle held. */
bool tiles_controls_shift(void);
