#pragma once

/* The encoder (its turn; its push is shift) and the volume knob (a level),
 * as the screens take them. The First Edition reads them itself (PIO, its
 * key expander, ADC1); Rev A0 gets them from the computer (INPUT,
 * usb_vendor.c; tools/controls/). The side wheel isn't read.
 * The design: docs/architecture/standalone-recorder.md, "Controls and
 * navigation".
 *
 * Shift is the push held, never latched: the encoder's (circle on Rev A0)
 * or the computer's. A click of it (short, nothing done while held: a turn,
 * a key, a shifted action) confirms what the encoder picks; two within
 * DOUBLE_MS, where there is nothing to confirm, are the metronome. */

#include <stdbool.h>
#include <stdint.h>

enum {
    TILES_CONTROL_ENC = 0, /* turn; push: shift */
    TILES_CONTROL_COUNT
};

/* The First Edition's encoder and knob (after tiles_pedal_init(),
 * which starts the ADC); nothing on Rev A0. */
void tiles_controls_init(void);
/* Every main-loop pass: the turns and the knob read, the push's edges. */
void tiles_controls_poll(void);

void tiles_controls_turn(uint8_t control, int16_t detents);
void tiles_controls_press(uint8_t control, bool down);
/* The computer's knob (Rev A0), 0-1. */
void tiles_controls_set_volume(float knob);

/* Detents turned since the last take (positive: clockwise). */
int16_t tiles_controls_take_turns(uint8_t control);

/* The push held: shift. */
bool tiles_controls_shift(void);
/* A shifted action happened: the held push won't count as a click. */
void tiles_controls_shift_used(void);
/* The push clicked since the last take. */
bool tiles_controls_take_click(void);
/* The click taken confirmed something: it isn't the metronome's. */
void tiles_controls_click_used(void);
/* Nothing to confirm now, nor when the push still held lets go. */
void tiles_controls_void_click(void);
/* The push double-clicked since the last take: the metronome. */
bool tiles_controls_take_metronome(void);

/* The volume knob, 0-1 (1 until a knob is read or set). */
float tiles_controls_volume(void);
/* Bring-up (PROBE): the encoder's detents since boot and whether it got
 * its PIO; zero and false on Rev A0. */
void tiles_controls_raw(int32_t *enc, bool *enc_ok);
