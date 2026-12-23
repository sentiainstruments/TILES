#pragma once

/* Square (SW5): pitch bend, the Settings menu, and MPE on/off.
 *   - Click: pitch bend on/off, or the mode's own switch (op_mode.h).
 *   - Hold 0.4 s: Settings, from any screen but the layout menu.
 *   - Circle + square held 2 s: MPE on/off (square's LED pulses while off).
 * Settings has four pages, turned with "-"/"+" (the top row shows the
 * page's number for a moment); a press past half picks and the menu stays
 * open; triangle or square closes it.
 *   1 Feel: a row each, a bar in its own colour: haptics, bend sensitivity,
 *     pressure sensitivity, LED intensity (column 4 = default, 6 for LEDs;
 *     column 1 of the first and last = off). A new haptics level is felt at
 *     once, a new LED level seen for a second.
 *   2 Scale: the scales (note_map.h); circle + triangle opens here.
 *   3 Notes: melodic mode's note layouts; a resting finger previews.
 *   4 Light: the light effects; a resting finger previews.
 * While it shows, no new strikes start and "-"/"+" aren't octave; what
 * plays goes on. Idle during a game. */

#include <stdbool.h>

void tiles_expression_control_init(void);

/* Square's gestures, the menu and its LED. Every pass after the button and
 * touch scans, before tiles_expression_scan() and lighting. */
void tiles_expression_control_scan(void);

/* Opens Settings on its scales (op_mode.c's circle + triangle). */
void tiles_expression_control_open_scale(void);
void tiles_expression_control_close(void);

/* True while the menu owns the pad grid. main.c
 * skips standby, octave_control.c ignores "-"/"+", and expression.c starts
 * no new strikes. */
bool tiles_expression_control_owns_pad_grid(void);
/* It shows the scales (the app's mirror). */
bool tiles_expression_control_shows_scale(void);
/* A new LED level is being shown: the menu is drawn at it, not in full. */
bool tiles_expression_control_shows_led_level(void);
