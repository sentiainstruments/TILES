#pragma once

/* The encoder (its turn; its push is shift), the side wheel (its turn and
 * its click) and the volume knob (a level), as the screens take them. The
 * First Edition reads them itself (PIO, its key expander, ADC1); Rev A0
 * gets them from the computer (INPUT, usb_vendor.c; tools/controls/).
 * The design: docs/architecture/standalone-recorder.md, "Controls and
 * navigation".
 *
 * Shift is the push held, never latched: the encoder's (circle on Rev A0)
 * or the computer's. Two clicks of it within DOUBLE_MS are the metronome;
 * a push that did something while held (a turn, a shifted action) isn't a
 * click. */

#include <stdbool.h>
#include <stdint.h>

enum {
    TILES_CONTROL_WHEEL = 0, /* turn, click */
    TILES_CONTROL_ENC,       /* turn; push: shift */
    TILES_CONTROL_COUNT
};

/* The First Edition's encoder, wheel and knob (after tiles_pedal_init(),
 * which starts the ADC); nothing on Rev A0. */
void tiles_controls_init(void);
/* Every main-loop pass: the turns and the knob read, the push's edges. */
void tiles_controls_poll(void);

void tiles_controls_turn(uint8_t control, int16_t detents);
void tiles_controls_press(uint8_t control, bool down);
/* The computer's knob (Rev A0), 0-1. */
void tiles_controls_set_volume(float knob);

/* Detents turned since the last take (positive: clockwise, or the wheel
 * rolled toward you). */
int16_t tiles_controls_take_turns(uint8_t control);
/* A press-and-release since the last take (not the encoder's: its push is shift). */
bool tiles_controls_take_click(uint8_t control);
bool tiles_controls_held(uint8_t control);

/* The push held: shift. */
bool tiles_controls_shift(void);
/* A shifted action happened: the held push won't count as a click. */
void tiles_controls_shift_used(void);
/* The push double-clicked since the last take: the metronome. */
bool tiles_controls_take_metronome(void);

/* The volume knob, 0-1 (1 until a knob is read or set). */
float tiles_controls_volume(void);
/* Bring-up (PROBE): the encoder's and the wheel's detents since boot and
 * whether each got its PIO; zeros and false on Rev A0. */
void tiles_controls_raw(int32_t *enc, int32_t *wheel, bool *enc_ok, bool *wheel_ok);
