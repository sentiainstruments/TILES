#pragma once

/* The Deck: standalone mode's home, a tape recorder of four synth tracks
 * and a drum track (docs/architecture/standalone-recorder.md). The tapes
 * and their playback are deck_core.h; this is the board side: screens,
 * pads and keys, the tracks' notes, the clock, recording from a layout.
 *
 * Home: columns 1-4 the synth tracks, 5 the drums, 6 the scenes; rows are
 * tape slots 1-4 (5-8: no control yet). Tap a tape: it starts or stops at
 * the next bar (nothing playing: the clock starts with it). Hold 1/2 s: its
 * steps. A press selects the slot, and so does the encoder, starting
 * nothing: layouts play its track, the sound menu sets it. Scene pad: the
 * row on every track.
 * Circle + a tape, then another pad: copy; circle + hold 2 s: delete.
 * Steps: columns 1-4 a page's 16 steps, 5-6 the 8 pages;
 * hold a page 2 s: on or off. Press an empty step: its note picker,
 * melodic's layout; a step with notes: a tap clears it,
 * held it opens the picker. There a press picks the note (several together:
 * a chord) and goes back; the encoder turns the step's notes; the step's
 * own pad again: back, nothing changed.
 * Everywhere in standalone: shift + diamond records into the
 * selected tape (the count-in's clicks when stopped, else from the next bar;
 * again: the take ends at that bar), shift + "-" undoes the last take,
 * tape deleted or copied over, or set of sounds (sound_menu.h). "-"/"+"
 * alone stop and start what the screen is about, at once: a tape in its
 * steps, the drums' in theirs, the whole song on Home, Mix, Effects
 * and Clock. The encoder is navigation's (op_mode.c). Every layout plays, and
 * records, the selected synth track.
 * The drum track has one screen, the drum sequencer: columns 5-6 the 8
 * drums (a touch selects, a push plays), 1-4 the selected drum's 16 steps
 * (a touch turns one on or off); shift held, 5-6 are the 8 pages. */

#include "midi_clock.h"

#include <stdbool.h>
#include <stdint.h>

/* Its screens (standalone-recorder.md, "Controls and navigation"): home,
 * a synth tape's steps, the drum sequencer (the drum track's tape), Mix,
 * Clock. */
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
/* A track's volume in the mix, 0-100 (muted or not); set, it is heard. */
uint8_t tiles_deck_mode_level(uint8_t track);
void tiles_deck_mode_set_level(uint8_t track, uint8_t percent);
/* Every scan: saves a changed track once nothing has changed for 2 s, the
 * clock is stopped, nothing sounds and no pad is touched (an erase stalls
 * the sound). */
void tiles_deck_mode_service(uint32_t now_ms);
/* Showing the Deck (op_mode.c). */
void tiles_deck_mode_enter(void);
void tiles_deck_mode_leave(void);

/* Every scan and playback tick, shown or not: the tapes follow the clock. */
void tiles_deck_mode_advance(tiles_midi_clock_state_t clock);

/* What "-"/"+" stop and play: nothing (a layout's, the sounds' own keys),
 * what the shown Deck screen is about, or the whole song (effects menu). */
typedef enum { TILES_DECK_KEYS_OFF = 0, TILES_DECK_KEYS_SCREEN, TILES_DECK_KEYS_SONG } tiles_deck_keys_t;
/* Every scan in standalone mode, whatever is shown: circle + diamond / "-",
 * the count-in, the selected track's routing, and "-"/"+" on `keys`. */
void tiles_deck_mode_keys(uint32_t now_ms, tiles_deck_keys_t keys);
/* Circle is held for the Deck's keys: op_mode and the layouts leave
 * "-"/"+" alone. */
bool tiles_deck_mode_owns_keys(void);

/* Every scan while the Deck is shown. */
void tiles_deck_mode_handle_input(uint32_t now_ms);
void tiles_deck_mode_render(uint32_t now_ms);

/* Back to the home screen (the mode menu's Deck pick). */
void tiles_deck_mode_home(void);
/* Shows a screen (steps: the selected tape's, the drums' in their own); which one shows. */
void tiles_deck_mode_show(uint8_t screen);
uint8_t tiles_deck_mode_screen(void);
/* A screen's colour (Home white, Mix and Clock periwinkle, the drums'). */
void tiles_deck_mode_screen_rgb(uint8_t screen, float rgb[3]);
/* A step's note picker is up: the encoder's turns are its pitch, in the scale. */
bool tiles_deck_mode_step_held(void);
void tiles_deck_mode_turn_step(int16_t detents);
/* Notes sound as a step's are picked or turned (setting steps.hear_pitch; on). */
void tiles_deck_mode_set_hear_pitch(bool on);
bool tiles_deck_mode_hears_pitch(void);
/* The metronome on or off; in a take, that take's. */
void tiles_deck_mode_toggle_metronome(void);
/* Recording's settings: record.count_in, bars of clicks before a take from
 * stopped (1; the clicks sound whatever the metronome);
 * record.time_signature, 4/4, 3/4, 5/8, 6/8 or 7/8 (a new one waits until
 * nothing plays); record.metronome, clicks through a take (on);
 * record.quantize, how much of a played note's distance from its step the
 * tapes take off, 0-100 % (80; heard at once, the takes keep their timing). */
#define TILES_DECK_COUNT_IN_MAX 4u
#define TILES_DECK_SIGNATURES 5u
void tiles_deck_mode_set_count_in(uint8_t bars);
uint8_t tiles_deck_mode_count_in(void);
void tiles_deck_mode_set_signature(uint8_t signature);
uint8_t tiles_deck_mode_signature(void);
void tiles_deck_mode_set_record_metronome(bool on);
bool tiles_deck_mode_record_metronome(void);
void tiles_deck_mode_set_quantize(uint8_t percent);
uint8_t tiles_deck_mode_quantize(void);
/* Clock pulses since the signature's last beat, at the song's pulse. */
uint32_t tiles_deck_mode_since_beat(uint32_t song);
/* The tempo just turned on Clock: its readout shows the digits moving,
 * then the tempo once it settles. */
void tiles_deck_mode_clock_turned(void);

/* Selects track 0-4 (4: the drums), its row as it was; in a tape's steps,
 * that track's tape opens. Home and Mix light its column for a moment. */
void tiles_deck_mode_select_track(uint8_t track);
/* The synth track selected last (0-3), for a layout picked on the drums. */
uint8_t tiles_deck_mode_synth_track(void);
/* A track's colour, the same on every screen; a drum instrument's. */
void tiles_deck_mode_track_rgb(uint8_t track, float rgb[3]);
void tiles_deck_mode_drums_rgb(uint8_t instrument, float rgb[3]);
void tiles_deck_mode_selected_drum_rgb(float rgb[3]);
/* A finger rests on a drum pad: the encoder tunes that drum. */
bool tiles_deck_mode_drum_held(void);
/* "-"'s or "+"'s light where they stop and play the song: "+" lit while it
 * plays, "-" dim while it's stopped. */
float tiles_deck_mode_song_key_led(bool plus);
/* The selected slot's track (0-3 synth, 4 drums): the sound menu's. */
uint8_t tiles_deck_mode_track(void);
/* A take just asked for its track in its layout (once; op_mode.c shows it). */
bool tiles_deck_mode_take_show_request(void);
/* "-"/"+" stopped or played the song (once): what else plays follows. */
typedef enum { TILES_DECK_SONG_NONE = 0, TILES_DECK_SONG_STOP, TILES_DECK_SONG_PLAY } tiles_deck_song_t;
tiles_deck_song_t tiles_deck_mode_take_song_key(void);
/* The last tape just stopped (once): the clock may stop if nothing else
 * plays on it. */
bool tiles_deck_mode_take_idle(void);
/* A tape plays, or a take is on or waiting: the clock is in use. */
bool tiles_deck_mode_playing(void);
/* Recording, or waiting to (count-in or the next bar): the underglow's red;
 * `blink` while waiting. */
bool tiles_deck_mode_recording(bool *blink);

/* Bench (TEST DECK, usb_vendor.c): STEP <track 1-5> <row 1-8> <step 1-128>
 * toggles a step, PLAY <track> <row> launches, REC [<track> <row>] is the
 * record key, CLEAR <track> <row> deletes a tape, NOTE <pitch> <velocity,
 * 0: off> a note played live, STOP stops all, METRONOME turns it on or off,
 * LEVEL <track> <0-100> its place in the mix,
 * HITS <n> the nth last live drum hit as read, STATE says what plays; `out` gets the answer. False: not understood. */
bool tiles_deck_mode_test(const char *what, char *const args[3], char *out, uint32_t size);

/* A note played live (midi_out.c's hook): brushes and takes. */
void tiles_deck_mode_live_note(bool on, uint8_t channel, uint8_t note, uint8_t velocity);
/* A physics mode's or a bouncing ball's note, playing on `track`: a take on
 * that track keeps it; the brush stays what the hand played. */
void tiles_deck_mode_world_note(bool on, uint8_t track, uint8_t note, uint8_t velocity);
