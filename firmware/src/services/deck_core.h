#pragma once

/* The Deck's tapes and their playback (docs/architecture/standalone-
 * recorder.md): no hardware, tested on the computer (test/test_deck_core.c).
 * deck.c draws it and plays it on the board.
 *
 * Five tracks (synth tracks 1-4, then drums), eight tape slots each. A tape
 * is 8 pages of 16 steps; only the pages that are on play, in order, so a
 * page switched off keeps its notes. A note sits on a step with an offset
 * (pulses either side), a length and a velocity. Time is MIDI clock pulses
 * (24 a quarter): a step is a sixteenth, a page is a bar, its steps past the
 * time signature's bar silent. Each track plays one
 * tape at a time, its head running on its own; launches and stops land on
 * the next bar. Recording adds what is played to a tape, growing a new one
 * a page at a time. */

#include <stdbool.h>
#include <stdint.h>

#define TILES_DECK_TRACKS 5u
#define TILES_DECK_DRUMS 4u /* the drum track */
#define TILES_DECK_ROWS 8u
#define TILES_DECK_TAPES (TILES_DECK_TRACKS * TILES_DECK_ROWS)
#define TILES_DECK_PAGES 8u
#define TILES_DECK_PAGE_STEPS 16u
#define TILES_DECK_STEPS (TILES_DECK_PAGES * TILES_DECK_PAGE_STEPS)
#define TILES_DECK_STEP_PULSES 6u
#define TILES_DECK_SNAP_PULSES 3u /* the steps' stop and play: a thirty-second */
#define TILES_DECK_BAR_PULSES 96u /* 4/4's, the longest: tiles_deck_bar_pulses() is the song's */
/* Every tape's notes share one pool (9 KB). */
#define TILES_DECK_NOTES 1536u
#define TILES_DECK_BRUSH 4u
#define TILES_DECK_NONE 0xFFu

static inline uint8_t tiles_deck_tape_of(uint8_t track, uint8_t row) {
    return (uint8_t)(track * TILES_DECK_ROWS + row);
}

/* Six bytes: the pool is RAM's biggest list outside the sound. */
#define TILES_DECK_NOTE_LENGTH_MAX 4095u /* pulses, ~42 bars (a save keeps 1,023) */
typedef struct __attribute__((packed, aligned(2))) {
    uint8_t tape;          /* the tape it belongs to; TILES_DECK_NONE: free */
    uint8_t step : 7;      /* page * 16 + step */
    uint8_t held : 1;      /* being recorded: not played until it ends */
    uint32_t pitch : 7;
    uint32_t velocity : 7;
    uint32_t length : 12;  /* pulses */
    int32_t offset : 6;    /* eighths of a pulse from the step, -24..23 */
} tiles_deck_note_t;

typedef struct {
    uint8_t pages_on; /* a bit a page */
    uint8_t layout;   /* deck.c's: what the tape opens in */
    uint8_t brush[TILES_DECK_BRUSH];
    uint8_t brush_count, brush_velocity;
    uint16_t notes;
} tiles_deck_tape_t;

typedef struct {
    void (*note_on)(uint8_t track, uint8_t pitch, uint8_t velocity);
    void (*note_off)(uint8_t track, uint8_t pitch);
} tiles_deck_out_t;

/* Empties the Deck. `out` plays the notes (NULL: silent). */
void tiles_deck_init(const tiles_deck_out_t *out);

/* ---- Tapes ---- */
const tiles_deck_tape_t *tiles_deck_tape(uint8_t tape);
/* Holds notes or a page that's on (a slot with something in it). */
bool tiles_deck_tape_exists(uint8_t tape);
/* A note starts on the step. */
bool tiles_deck_step_on(uint8_t tape, uint8_t step);
/* On: the brush's notes, a step long (the step's page comes on); off:
 * every note on it. False if the pool is full. */
bool tiles_deck_toggle_step(uint8_t tape, uint8_t step);
void tiles_deck_set_page(uint8_t tape, uint8_t page, bool on);
/* The step's notes (up to `cap` pitches, in the order played) and the
 * first one's velocity; 0 if it's off. */
uint8_t tiles_deck_step_notes(uint8_t tape, uint8_t step, uint8_t *pitches, uint8_t cap, uint8_t *velocity);
/* Its notes become these, a step long at `velocity` (none: off); its page
 * comes on. False if the pool can't hold them. */
bool tiles_deck_set_step(uint8_t tape, uint8_t step, const uint8_t *pitches, uint8_t count, uint8_t velocity);
/* The drum track's steps, a pitch at a time. On, a step long at `velocity`
 * (its page comes on), or off again; false if the pool is full. */
bool tiles_deck_toggle_pitch(uint8_t tape, uint8_t step, uint8_t pitch, uint8_t velocity);
/* The steps of a page that each of 8 pitches from `first` is on, a bit a
 * step; returns a bit for each pitch found anywhere on the tape. */
uint8_t tiles_deck_page_pitches(uint8_t tape, uint8_t page, uint8_t first, uint16_t steps[8]);
/* That pitch on the step at this velocity: false if it isn't there, or is
 * at it already. */
bool tiles_deck_set_pitch_velocity(uint8_t tape, uint8_t step, uint8_t pitch, uint8_t velocity);
/* Every note on the step at this velocity. */
void tiles_deck_set_step_velocity(uint8_t tape, uint8_t step, uint8_t velocity);
/* What a new step plays: up to 4 pitches at one velocity. */
void tiles_deck_set_brush(uint8_t tape, const uint8_t *pitches, uint8_t count, uint8_t velocity);
void tiles_deck_set_layout(uint8_t tape, uint8_t layout);
/* Empties it (stopping it if it plays). */
void tiles_deck_clear_tape(uint8_t tape);
/* The same, for undo to bring back (until the next take or deletion, or
 * until its notes' room is needed). */
void tiles_deck_delete_tape(uint8_t tape);
/* Over `to` (its own notes go); false if the pool can't hold them. */
bool tiles_deck_copy_tape(uint8_t from, uint8_t to);
uint16_t tiles_deck_notes_free(void);

/* ---- Playback ---- */
/* The time signature: the steps of every page that play (1-16), its bar. The
 * rest keep their notes. Not while a take is on. */
void tiles_deck_set_page_steps(uint8_t steps);
uint8_t tiles_deck_page_steps(void);
uint32_t tiles_deck_bar_pulses(void);
/* How much of a note's offset is taken off as it plays, 0-100 % (80). The
 * tapes keep the offsets. */
void tiles_deck_set_quantize(uint8_t percent);
uint8_t tiles_deck_quantize(void);
/* Between pulses, how far into this one the song is, 0-7 eighths: plays the
 * notes that fall there, and is where a recorded one lands. */
void tiles_deck_tick(uint8_t eighth);
/* Each clock pulse while the clock runs, `song_pulse` the song's (bars
 * count from 0): queued launches and stops land on a bar, then each
 * playing track plays its pulse. */
void tiles_deck_pulse(uint32_t song_pulse);
/* The clock stopped: every note off, nothing queued, heads back to the
 * start; what played is still marked to start again. */
void tiles_deck_halt(void);
/* At the next bar: plays the tape on its track (its other tape stops);
 * the tape already playing stops instead; an empty one stops the track. */
void tiles_deck_launch(uint8_t tape);
/* At the next bar, every track plays its tape in the row; a track with
 * nothing there stops. */
void tiles_deck_launch_scene(uint8_t row);
/* At the next bar, everything stops. */
void tiles_deck_stop_all(void);
/* The sequencer's transport, on thirty-seconds. Stop: the tape stops now and
 * keeps its place (the next thirty-second); stopped, it goes back to its
 * top; starting, the start is called off. */
void tiles_deck_stop_now(uint8_t tape);
/* On the next thirty-second the tape plays from its kept place or its top;
 * playing, it starts over from its top. False if it's empty or its track records. */
bool tiles_deck_play_soon(uint8_t tape);
/* The same for every track at once. Stop: each playing tape keeps its place;
 * nothing playing: all back to their tops, and false. */
bool tiles_deck_song_stop(void);
/* Plays what the last song stop stopped, else row `row` on every track;
 * playing: it all starts over. False: nothing to play. */
bool tiles_deck_song_play(uint8_t row);
/* The step a stopped tape picks up from, or TILES_DECK_NONE at its top. */
uint8_t tiles_deck_paused_step(uint8_t tape);
/* The row playing on a track, or TILES_DECK_NONE. */
uint8_t tiles_deck_playing(uint8_t track);
/* What the next bar brings a track: a row, TILES_DECK_STOP, or NONE. */
#define TILES_DECK_STOP 0xFEu
uint8_t tiles_deck_queued(uint8_t track);
bool tiles_deck_any_playing(void);
/* The step the track's head is on (0-127, as the tape's pages number
 * them), or TILES_DECK_NONE when it isn't playing. */
uint8_t tiles_deck_head_step(uint8_t track);

/* ---- Recording ---- */
/* Records into the tape from now (the caller lines it up with a bar): it
 * plays on its track at once, from its start. An empty tape grows: page 1
 * comes on, and the next as the head reaches its end, up to 8. Keeps the
 * tape as it was for undo. False if a take is on already. */
bool tiles_deck_record_start(uint8_t tape);
/* What is played, as it is played, on the recording track. */
void tiles_deck_record_note_on(uint8_t pitch, uint8_t velocity);
void tiles_deck_record_note_off(uint8_t pitch);
/* Ends the take at the end of the bar the head is in (the loop closes
 * there), or now. Notes still held end there. */
void tiles_deck_record_stop(bool at_bar_end);
/* The tape being recorded, or NONE. */
uint8_t tiles_deck_recording(void);
/* Puts back the tape the last take, tiles_deck_delete_tape() or copy over
 * it changed, as it was; false if none. */
bool tiles_deck_undo(void);

/* ---- Saving ---- */
/* A bit a track whose tapes changed since tiles_deck_saved(track) (a
 * brush alone doesn't count: it is saved with the next change). */
uint8_t tiles_deck_dirty(void);
void tiles_deck_saved(uint8_t track);
/* A track's 8 tapes as bytes (version 1, little-endian): per tape pages,
 * layout, brush count, velocity, 4 brush pitches; u16 note count; each
 * note 5 bytes: row 3 bits, step 7, offset + 3 3 (pulses), pitch 7,
 * velocity 7, length 10 (pulses, up to 1023), the offset's eighths 3 (0 in
 * older saves), from bit 0. A note held mid-take isn't
 * kept. Notes past `cap` are left out (`truncated`). Returns the length. */
#define TILES_DECK_PACK_HEADER (TILES_DECK_ROWS * 8u + 2u)
#define TILES_DECK_PACK_NOTE 5u
uint16_t tiles_deck_pack(uint8_t track, uint8_t *out, uint16_t cap, bool *truncated);
/* Replaces the track's tapes with packed ones (stopping it); false if the
 * bytes don't make sense or the pool can't hold them (the track is left
 * empty then). */
bool tiles_deck_unpack(uint8_t track, const uint8_t *in, uint16_t len);
