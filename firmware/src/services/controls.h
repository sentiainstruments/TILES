#pragma once

/* The First Edition's scroll wheel, rotary encoder (with a push) and the
 * click of its volume pot (the pot itself is analog, on the audio out), as
 * turns and presses the screens take. Until that board exists the computer
 * plays them (INPUT, usb_vendor.c; tools/controls/); its drivers will call
 * the same two functions.
 *
 * Shift, the same on every screen (owner, 2026-11-24): circle or the
 * encoder's push held, never latched. Two clicks of the push within
 * DOUBLE_MS are the metronome; a push that did something while held (a
 * turn, a shifted action) isn't a click. */

#include <stdbool.h>
#include <stdint.h>

enum {
    TILES_CONTROL_WHEEL = 0, /* turn: rows, pages; with shift: the track's level (no click) */
    TILES_CONTROL_ENC,       /* turn: tempo, a held step's pitch; push: shift */
    TILES_CONTROL_POT,       /* the volume pot's click: record */
    TILES_CONTROL_COUNT
};

void tiles_controls_turn(uint8_t control, int16_t detents);
void tiles_controls_press(uint8_t control, bool down);

/* Detents turned since the last take (positive: clockwise, or the wheel
 * rolled away from you). */
int16_t tiles_controls_take_turns(uint8_t control);
/* A press-and-release since the last take (not the encoder's: its push is shift). */
bool tiles_controls_take_click(uint8_t control);
bool tiles_controls_held(uint8_t control);

/* Circle or the encoder's push held. */
bool tiles_controls_shift(void);
/* A shifted action happened: the held push won't count as a click. */
void tiles_controls_shift_used(void);
/* The encoder's push double-clicked since the last take: the metronome. */
bool tiles_controls_take_metronome(void);
