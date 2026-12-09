#pragma once

/* The Deck: standalone mode's home, a tape recorder of four synth tracks
 * and a drum track (docs/architecture/standalone-recorder.md). The tapes
 * and their playback are deck_core.h; this is the board side: screens,
 * pads and keys, the tracks' notes, the clock, recording from a layout.
 *
 * Home: columns 1-4 the synth tracks, 5 the drums, 6 the scenes; rows are
 * tape slots 1-4 (the wheel in Select: 5-8). Tap a tape: it starts or stops at the
 * next bar (nothing playing: the clock starts with it). Hold 1/2 s: its
 * steps. A touch selects the slot: layouts play its track, the sound menu
 * sets it. Scene pad: the row on every track; circle + scene: all stop.
 * Circle + a tape, then another pad: copy; circle + hold 2 s: delete.
 * Steps: columns 1-4 a page's 16 steps, 5-6 the 8 pages ("-"/"+" too);
 * tap a step on or off; hold a page 2 s: on or off.
 * Everywhere in standalone: shift + "+" records into the selected tape
 * (one bar of count-in clicks when stopped, else from the next bar; again:
 * the take ends at that bar), shift + "-" undoes the last take; in a
 * tape's steps "-"/"+" stop and start its head. The wheel and the encoder
 * are navigation's (op_mode.c). Layouts (melodic, Duet, bass guitar, Prism) play
 * the selected synth track; the drum track records from the Deck's drum
 * pads. */

#include "midi_clock.h"

#include <stdbool.h>
#include <stdint.h>

/* Its screens (standalone-recorder.md, "Controls and navigation"): home,
 * a tape's steps, the drum pads (a take on the drum track), Mix, Clock. */
enum {
    TILES_DECK_SCREEN_HOME = 0,
    TILES_DECK_SCREEN_STEPS,
    TILES_DECK_SCREEN_DRUMS,
    TILES_DECK_SCREEN_MIX,
    TILES_DECK_SCREEN_CLOCK,
};

/* The mode's colour (menu pad, underglow): white, a blank tape. */
#define TILES_DECK_COLOR_R 0.85f
#define TILES_DECK_COLOR_G 0.85f
#define TILES_DECK_COLOR_B 0.85f

/* Loads the saved Deck (flash, a track a group). */
void tiles_deck_mode_init(void);
/* Every scan: saves a changed track once nothing has changed for 2 s, the
 * clock is stopped, nothing sounds and no pad is touched (an erase stalls
 * the sound). */
void tiles_deck_mode_service(uint32_t now_ms);
/* Showing the Deck (op_mode.c): home, a tape's steps, or the drum pads. */
void tiles_deck_mode_enter(void);
void tiles_deck_mode_leave(void);

/* Every scan and playback tick, shown or not: the tapes follow the clock. */
void tiles_deck_mode_advance(tiles_midi_clock_state_t clock);

/* Every scan in standalone mode, whatever is shown: circle + "+" / "-",
 * the count-in, the selected track's routing. `deck_shown`: the Deck is on
 * the pads (its own "-"/"+"). */
void tiles_deck_mode_keys(uint32_t now_ms, bool deck_shown);
/* Circle is held for the Deck's keys: op_mode and the layouts leave
 * "-"/"+" alone. */
bool tiles_deck_mode_owns_keys(void);

/* Every scan while the Deck is shown. */
void tiles_deck_mode_handle_input(uint32_t now_ms);
void tiles_deck_mode_render(uint32_t now_ms);

/* Back to the home screen (the mode menu's Deck pick). */
void tiles_deck_mode_home(void);
/* Shows a screen (steps: the selected tape's); which one shows. */
void tiles_deck_mode_show(uint8_t screen);
uint8_t tiles_deck_mode_screen(void);
/* The wheel's Select: home's rows (four at a time) and a tape's pages
 * while `shown`, else the selected track (wrapping; the layouts play it). */
void tiles_deck_mode_select(int16_t detents, bool shown);
/* Select is on: Home's row column, the open page or Mix's track blinks. */
void tiles_deck_mode_set_select(bool on);
/* The screen shows Select's cursor itself (else the underglow blinks). */
bool tiles_deck_mode_draws_cursor(void);
/* A screen's colour (Home white, Mix and Clock periwinkle, the drums'). */
void tiles_deck_mode_screen_rgb(uint8_t screen, float rgb[3]);
/* Macro 2's default: the selected track's level, `step` a detent. */
void tiles_deck_mode_nudge_level(int16_t detents, float step);
/* A held step's grid is up (latched): the encoder's turns are its pitch, in the scale. */
bool tiles_deck_mode_step_held(void);
void tiles_deck_mode_turn_step(int16_t detents);
void tiles_deck_mode_toggle_metronome(void);
/* The tempo just turned on Clock (`fine`: the wheel's 0.1 BPM): its
 * readout shows the digits moving, then the tempo once it settles. */
void tiles_deck_mode_clock_turned(bool fine);

/* Selects track 0-4 (4: the drums), its row as it was. */
void tiles_deck_mode_select_track(uint8_t track);
/* The selected slot's track (0-3 synth, 4 drums): the sound menu's. */
uint8_t tiles_deck_mode_track(void);
/* What a take asks op_mode.c to show: a layout for a synth track, the
 * Deck (its drum pads) for the drum track, or nothing. */
typedef enum { TILES_DECK_SHOW_NONE = 0, TILES_DECK_SHOW_LAYOUT, TILES_DECK_SHOW_DECK } tiles_deck_show_t;
tiles_deck_show_t tiles_deck_mode_take_show_request(void);
/* The last tape just stopped (once): the clock may stop if nothing else
 * plays on it. */
bool tiles_deck_mode_take_idle(void);
/* A tape plays, or a take is on or waiting: the clock is in use. */
bool tiles_deck_mode_playing(void);
/* Recording, or waiting to (count-in or the next bar): the underglow's red;
 * `blink` while waiting. */
bool tiles_deck_mode_recording(bool *blink);

/* Bench (TEST DECK, usb_vendor.c): STEP <track 1-5> <row 1-8> <step 1-128>
 * toggles a step, PLAY <track> <row> launches, REC [<track> <row>] is
 * circle + "+", NOTE <pitch> <velocity, 0: off> a note played live, STOP
 * stops all, METRONOME turns it on or off, STATE says what plays; `out`
 * gets the answer. False: not understood. */
bool tiles_deck_mode_test(const char *what, char *const args[3], char *out, uint32_t size);

/* A note played live (midi_out.c's hook): brushes and takes. */
void tiles_deck_mode_live_note(bool on, uint8_t channel, uint8_t note, uint8_t velocity);
