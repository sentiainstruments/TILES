/* services/deck_core.c: steps play on their pulses and loop over the pages
 * that are on; launches and stops land on the bar; scenes; a take lands
 * notes on the nearest step with their offset and length, grows a new tape
 * a page at a time and closes at the bar; quantize; time signatures; undo; copy; the steps' own stop
 * and play on thirty-seconds. Run with test/run.sh. */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "deck_core.h"

typedef struct {
    uint32_t at;
    uint8_t track, pitch, velocity;
    bool on;
    uint8_t eighth;
} event_t;

static event_t s_ev[4096];
static uint32_t s_n, s_now;
static uint8_t s_eighth;

static void on(uint8_t track, uint8_t pitch, uint8_t velocity) {
    s_ev[s_n++] = (event_t){s_now, track, pitch, velocity, true, s_eighth};
}
static void off(uint8_t track, uint8_t pitch) {
    s_ev[s_n++] = (event_t){s_now, track, pitch, 0u, false, s_eighth};
}
static const tiles_deck_out_t OUT = {on, off};

/* Runs pulses from song pulse s_now. */
static void run(uint32_t pulses) {
    for (uint32_t i = 0; i < pulses; i++, s_now++) {
        s_eighth = 0;
        tiles_deck_pulse(s_now);
        while (s_eighth < 7u) {
            tiles_deck_tick(++s_eighth);
        }
        tiles_deck_tick(0); /* a note recorded now lands on the pulse */
    }
    s_eighth = 0;
}

static uint32_t count_on(uint8_t pitch, uint32_t from, uint32_t to) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < s_n; i++) {
        n += s_ev[i].on && s_ev[i].pitch == pitch && s_ev[i].at >= from && s_ev[i].at < to ? 1u : 0u;
    }
    return n;
}

static int32_t first_on(uint8_t pitch) {
    for (uint32_t i = 0; i < s_n; i++) {
        if (s_ev[i].on && s_ev[i].pitch == pitch) {
            return (int32_t)s_ev[i].at;
        }
    }
    return -1;
}

static void reset(void) {
    tiles_deck_init(&OUT);
    tiles_deck_set_quantize(0);
    s_n = 0;
    s_now = 0;
}

static void test_steps_and_pages(void) {
    reset();
    uint8_t tape = tiles_deck_tape_of(1, 0);
    uint8_t c4 = 60;
    tiles_deck_set_brush(tape, &c4, 1, 100);
    assert(!tiles_deck_tape_exists(tape));
    assert(tiles_deck_toggle_step(tape, 0));
    assert(tiles_deck_toggle_step(tape, 4));
    assert(tiles_deck_tape_exists(tape) && tiles_deck_tape(tape)->pages_on == 1u);
    tiles_deck_launch(tape);
    run(2 * TILES_DECK_BAR_PULSES);
    /* Steps 0 and 4 of a one-page tape, twice: pulses 0, 24, 96, 120. */
    assert(count_on(60, 0, 2 * TILES_DECK_BAR_PULSES) == 4);
    assert(s_ev[0].at == 0 && s_ev[0].on);
    assert(count_on(60, 24, 25) == 1 && count_on(60, 96, 97) == 1);
    /* Page 3 on (its step 0 written): the loop is two pages, page 3 second. */
    assert(tiles_deck_toggle_step(tape, 2 * 16 + 0));
    assert(tiles_deck_tape(tape)->pages_on == 0x05u);
    s_n = 0;
    uint32_t t0 = s_now; /* a bar boundary, the head back at 0 */
    run(2 * TILES_DECK_BAR_PULSES);
    assert(count_on(60, t0, t0 + 2 * TILES_DECK_BAR_PULSES) == 3);
    assert(count_on(60, t0 + 96, t0 + 97) == 1); /* page 3's step 0 plays as the second bar's first */
    /* Page 3 off: it keeps its note, the loop is one page again. */
    tiles_deck_set_page(tape, 2, false);
    assert(tiles_deck_step_on(tape, 32));
    s_n = 0;
    t0 = s_now;
    run(TILES_DECK_BAR_PULSES);
    assert(count_on(60, t0, t0 + TILES_DECK_BAR_PULSES) == 2);
    /* A step off takes its notes. */
    assert(tiles_deck_toggle_step(tape, 4) && !tiles_deck_step_on(tape, 4));
    printf("  steps play on their pulses; pages off keep their notes and drop out of the loop\n");
}

static void test_launch_and_scenes(void) {
    reset();
    uint8_t a = tiles_deck_tape_of(0, 0), b = tiles_deck_tape_of(0, 1), d = tiles_deck_tape_of(4, 1);
    uint8_t p1 = 40, p2 = 41, p3 = 36;
    tiles_deck_set_brush(a, &p1, 1, 100);
    tiles_deck_set_brush(b, &p2, 1, 100);
    tiles_deck_set_brush(d, &p3, 1, 100);
    tiles_deck_toggle_step(a, 0);
    tiles_deck_toggle_step(b, 0);
    tiles_deck_toggle_step(d, 8);
    tiles_deck_launch(a);
    run(1);
    assert(tiles_deck_playing(0) == 0);
    run(10);
    tiles_deck_launch(b); /* mid-bar: waits for the bar */
    assert(tiles_deck_queued(0) == 1 && tiles_deck_playing(0) == 0);
    run(TILES_DECK_BAR_PULSES - 11);
    assert(tiles_deck_queued(0) == 1);
    run(1); /* the bar: b takes over */
    assert(tiles_deck_playing(0) == 1 && tiles_deck_queued(0) == TILES_DECK_NONE);
    assert(count_on(41, 96, 97) == 1);
    /* Scene 2: track 1 keeps b, the drums start d; tap b to stop it. */
    tiles_deck_launch_scene(1);
    assert(tiles_deck_queued(4) == 1 && tiles_deck_queued(0) == TILES_DECK_NONE);
    run(TILES_DECK_BAR_PULSES);
    assert(tiles_deck_playing(4) == 1);
    tiles_deck_launch(b);
    assert(tiles_deck_queued(0) == TILES_DECK_STOP);
    tiles_deck_launch(b); /* a second tap: the launch... */
    assert(tiles_deck_queued(0) == TILES_DECK_STOP); /* a stop isn't a launch: still stops */
    tiles_deck_stop_all();
    run(TILES_DECK_BAR_PULSES);
    assert(!tiles_deck_any_playing());
    printf("  launches and stops land on the bar; scenes start a row, stop the rest\n");
}

static void test_recording(void) {
    reset();
    uint8_t tape = tiles_deck_tape_of(2, 3);
    assert(tiles_deck_record_start(tape));
    assert(tiles_deck_tape(tape)->pages_on == 1u && tiles_deck_playing(2) == 3);
    /* A note 2 pulses after step 2 (pulse 14), held 10 pulses; another 2
     * pulses before step 5 (pulse 28): steps 2 (+2) and 5 (-2). */
    run(15);
    tiles_deck_record_note_on(64, 90);
    run(10);
    tiles_deck_record_note_off(64);
    run(4);
    tiles_deck_record_note_on(67, 80);
    run(3);
    tiles_deck_record_note_off(67);
    /* Grows: page 2 comes on when the head reaches page 1's end. */
    run(TILES_DECK_BAR_PULSES - 32);
    assert(tiles_deck_tape(tape)->pages_on == 0x03u);
    tiles_deck_record_stop(true); /* closes at the end of bar 2 */
    run(TILES_DECK_BAR_PULSES);
    assert(tiles_deck_recording() == TILES_DECK_NONE && tiles_deck_tape(tape)->pages_on == 0x03u);
    assert(tiles_deck_step_on(tape, 2) && tiles_deck_step_on(tape, 5) && tiles_deck_tape(tape)->notes == 2);
    /* The loop plays them back: two bars, at pulses 14 and 28 of each pass. */
    s_n = 0;
    uint32_t t0 = s_now;
    run(2 * TILES_DECK_BAR_PULSES);
    assert(count_on(64, t0 + 14, t0 + 15) == 1 && count_on(67, t0 + 28, t0 + 29) == 1);
    for (uint32_t i = 0; i < s_n; i++) {
        if (!s_ev[i].on && s_ev[i].pitch == 64) {
            assert(s_ev[i].at - (t0 + 14) == 10); /* its length */
        }
    }
    /* Overdub a third note, then undo the take. */
    assert(tiles_deck_record_start(tape));
    run(40);
    tiles_deck_record_note_on(71, 100);
    run(2);
    tiles_deck_record_note_off(71);
    tiles_deck_record_stop(false);
    assert(tiles_deck_tape(tape)->notes == 3);
    assert(tiles_deck_undo() && tiles_deck_tape(tape)->notes == 2 && !tiles_deck_undo());
    /* Undo of the first take empties it again. */
    printf("  a take lands on the nearest step with its offset and length, grows a page at a time, undo\n");
}

static void test_copy_clear_pool(void) {
    reset();
    uint8_t a = tiles_deck_tape_of(1, 0), b = tiles_deck_tape_of(1, 5);
    uint8_t chord[3] = {60, 64, 67};
    tiles_deck_set_brush(a, chord, 3, 90);
    for (uint8_t s = 0; s < 16; s += 2) {
        assert(tiles_deck_toggle_step(a, s));
    }
    assert(tiles_deck_tape(a)->notes == 24);
    assert(tiles_deck_copy_tape(a, b) && tiles_deck_tape(b)->notes == 24 && tiles_deck_tape(b)->pages_on == 1u);
    tiles_deck_clear_tape(a);
    assert(!tiles_deck_tape_exists(a) && tiles_deck_notes_free() == TILES_DECK_NOTES - 24);
    /* Fill the pool: a toggle that can't fit says so. */
    uint8_t one = 50;
    tiles_deck_set_brush(a, &one, 1, 100);
    uint32_t added = 0;
    for (uint8_t t = 0; t < TILES_DECK_TAPES && tiles_deck_notes_free() > 0; t++) {
        tiles_deck_set_brush(t, &one, 1, 100);
        for (uint8_t s = 0; s < TILES_DECK_STEPS && tiles_deck_notes_free() > 0; s++) {
            if (!tiles_deck_step_on(t, s)) {
                assert(tiles_deck_toggle_step(t, s));
                added++;
            }
        }
    }
    assert(tiles_deck_notes_free() == 0 && !tiles_deck_toggle_step(tiles_deck_tape_of(4, 7), 127));
    printf("  copy, clear, and a full pool refuses (%u notes)\n", (unsigned)(added + 24));
}

static int32_t sounding(uint8_t pitch) {
    int32_t n = 0;
    for (uint32_t i = 0; i < s_n; i++) {
        n += s_ev[i].pitch == pitch ? (s_ev[i].on ? 1 : -1) : 0;
    }
    return n;
}

static void test_step_transport(void) {
    reset();
    uint8_t tape = tiles_deck_tape_of(1, 2), p = 50;
    tiles_deck_set_brush(tape, &p, 1, 100);
    for (uint8_t step = 0; step < 16u; step += 2u) {
        tiles_deck_toggle_step(tape, step);
    }
    assert(tiles_deck_play_soon(tape));
    run(31); /* from pulse 0; the head is in step 5 */
    assert(tiles_deck_playing(1) == 2);
    tiles_deck_stop_now(tape); /* at once, its notes ended */
    assert(tiles_deck_playing(1) == TILES_DECK_NONE && sounding(50) == 0);
    assert(tiles_deck_paused_step(tape) == 5); /* picks up at the next thirty-second, 33 */
    run(19);
    assert(count_on(50, 31, s_now) == 0);
    assert(tiles_deck_play_soon(tape)); /* pulse 50: waits for the thirty-second at 51 */
    run(1);
    assert(tiles_deck_playing(1) == TILES_DECK_NONE);
    run(1);
    assert(tiles_deck_playing(1) == 2 && tiles_deck_head_step(1) == 5);
    run(3);
    assert(tiles_deck_head_step(1) == 6 && count_on(50, 54, 55) == 1); /* step 6 on its time */
    assert(tiles_deck_play_soon(tape)); /* 55: playing, it starts over at 57 */
    run(2);
    assert(tiles_deck_head_step(1) == 6);
    run(1);
    assert(tiles_deck_head_step(1) == 0 && count_on(50, 57, 58) == 1);
    run(7); /* stop twice: back to the top */
    tiles_deck_stop_now(tape);
    assert(tiles_deck_paused_step(tape) == 1);
    tiles_deck_stop_now(tape);
    assert(tiles_deck_paused_step(tape) == TILES_DECK_NONE);
    assert(tiles_deck_play_soon(tape));
    run(2);
    assert(tiles_deck_head_step(1) == 0);
    /* The clock stopping keeps the place; starting, play picks it up. */
    run(40);
    tiles_deck_stop_now(tape);
    uint8_t kept = tiles_deck_paused_step(tape);
    assert(kept == 7);
    tiles_deck_halt();
    assert(tiles_deck_paused_step(tape) == kept);
    assert(tiles_deck_play_soon(tape));
    tiles_deck_halt(); /* the clock starts: from its top, this tape from its place */
    s_n = 0;
    s_now = 0;
    run(1);
    assert(tiles_deck_head_step(1) == kept);
    /* A bar launch from Home plays from the top. */
    tiles_deck_stop_now(tape);
    assert(tiles_deck_paused_step(tape) != TILES_DECK_NONE);
    tiles_deck_launch(tape);
    run(TILES_DECK_BAR_PULSES);
    assert(tiles_deck_playing(1) == 2 && tiles_deck_head_step(1) == 0 &&
           tiles_deck_paused_step(tape) == TILES_DECK_NONE);
    /* An empty tape doesn't start. */
    assert(!tiles_deck_play_soon(tiles_deck_tape_of(1, 3)));
    printf("  in the steps: stop at once and keep the place, play on the thirty-second from it, again from the top\n");
}

static void test_song_transport(void) {
    reset();
    uint8_t a = tiles_deck_tape_of(0, 1), b = tiles_deck_tape_of(4, 0), c = tiles_deck_tape_of(2, 3), p = 40, q = 36, r = 60;
    tiles_deck_set_brush(a, &p, 1, 100);
    tiles_deck_set_brush(b, &q, 1, 100);
    tiles_deck_set_brush(c, &r, 1, 100);
    for (uint8_t step = 0; step < 16u; step += 4u) {
        tiles_deck_toggle_step(a, step);
        tiles_deck_toggle_step(b, step);
        tiles_deck_toggle_step(c, step);
    }
    assert(!tiles_deck_song_stop() && !tiles_deck_song_play(5u)); /* nothing plays; row 6 is empty */
    tiles_deck_launch(a);
    tiles_deck_launch(b);
    run(31);
    assert(tiles_deck_song_stop() && !tiles_deck_any_playing() && sounding(40) == 0 && sounding(36) == 0);
    run(10);
    /* Play brings back those two, from their place and in step; not the third. */
    assert(tiles_deck_song_play(3u));
    run(3);
    assert(tiles_deck_playing(0) == 1 && tiles_deck_playing(4) == 0 && tiles_deck_playing(2) == TILES_DECK_NONE);
    assert(tiles_deck_head_step(0) == 5 && tiles_deck_head_step(4) == 5);
    /* Playing: over from the top. */
    assert(tiles_deck_song_play(3u));
    run(3);
    assert(tiles_deck_head_step(0) == 0 && tiles_deck_head_step(4) == 0);
    run(40);
    /* Stopped twice: the top. */
    assert(tiles_deck_song_stop() && !tiles_deck_song_stop() && tiles_deck_song_play(3u));
    run(3);
    assert(tiles_deck_head_step(0) == 0 && tiles_deck_playing(4) == 0);
    /* A launch waiting for its bar is what plays next; one stopping stays out. */
    tiles_deck_launch(b);
    tiles_deck_launch(c);
    assert(tiles_deck_song_stop() && tiles_deck_queued(2) == TILES_DECK_NONE && tiles_deck_song_play(0u));
    run(3);
    assert(tiles_deck_playing(2) == 3 && tiles_deck_playing(4) == TILES_DECK_NONE && tiles_deck_playing(0) == 1);
    /* A stop ends a take; after a launch, a stop before it is forgotten. */
    assert(tiles_deck_song_stop() && tiles_deck_record_start(a) && tiles_deck_song_stop());
    assert(tiles_deck_recording() == TILES_DECK_NONE);
    tiles_deck_launch(c);
    tiles_deck_launch(c); /* taken back */
    assert(tiles_deck_song_play(0u)); /* so: the row asked for, the drums' tape */
    run(3);
    assert(tiles_deck_playing(4) == 0 && tiles_deck_playing(0) == TILES_DECK_NONE);
    printf("  the song: stops and plays together, places kept, twice to the top\n");
}

static void test_undo_deleted(void) {
    reset();
    uint8_t a = tiles_deck_tape_of(1, 0), b = tiles_deck_tape_of(1, 1), c = tiles_deck_tape_of(2, 0), chord[4] = {60, 64, 67, 71};
    tiles_deck_set_brush(a, chord, 4, 90);
    for (uint8_t step = 0; step < 128u; step += 2u) {
        assert(tiles_deck_toggle_step(a, step));
    }
    tiles_deck_toggle_step(a, 1);
    tiles_deck_set_layout(a, 3);
    tiles_deck_set_page(a, 5, false);
    uint16_t notes = tiles_deck_tape(a)->notes, left = tiles_deck_notes_free();
    uint8_t pages = tiles_deck_tape(a)->pages_on, got[4], velocity = 0;
    assert(notes == 260u); /* more than a take's undo holds */
    /* Deleted while it plays: gone, its room free; undo: all of it back. */
    tiles_deck_launch(a);
    run(100);
    tiles_deck_delete_tape(a);
    assert(!tiles_deck_tape_exists(a) && tiles_deck_playing(1) == TILES_DECK_NONE && sounding(60) == 0);
    assert(tiles_deck_notes_free() == TILES_DECK_NOTES);
    assert(tiles_deck_undo() && !tiles_deck_undo());
    assert(tiles_deck_tape(a)->notes == notes && tiles_deck_notes_free() == left && tiles_deck_tape(a)->pages_on == pages);
    assert(tiles_deck_tape(a)->layout == 3 && tiles_deck_tape(a)->brush_count == 4);
    assert(tiles_deck_step_notes(a, 126, got, 4, &velocity) == 4 && got[3] == 71 && velocity == 90);
    /* What was made in its place goes with the undo. */
    tiles_deck_delete_tape(a);
    tiles_deck_toggle_step(a, 9);
    assert(tiles_deck_undo() && tiles_deck_tape(a)->notes == notes && !tiles_deck_step_on(a, 9));
    /* Copied over: undo brings back what was there. */
    tiles_deck_toggle_step(b, 7);
    assert(tiles_deck_copy_tape(a, b) && tiles_deck_tape(b)->notes == notes);
    assert(tiles_deck_undo() && tiles_deck_tape(b)->notes == 1 && tiles_deck_step_on(b, 7) && tiles_deck_tape(a)->notes == notes);
    /* An empty slot deleted, or copied to, leaves the last undo. */
    tiles_deck_delete_tape(b);
    tiles_deck_delete_tape(c);
    assert(tiles_deck_copy_tape(a, c) && tiles_deck_undo() && tiles_deck_step_on(b, 7));
    /* A newer take takes undo over. */
    tiles_deck_delete_tape(b);
    assert(tiles_deck_record_start(tiles_deck_tape_of(3, 0)));
    tiles_deck_record_stop(false);
    assert(tiles_deck_undo() && !tiles_deck_tape_exists(b) && !tiles_deck_undo());
    /* The pool filling up takes the deleted tape's room, all of it usable. */
    tiles_deck_delete_tape(a);
    uint8_t d = tiles_deck_tape_of(4, 0);
    uint32_t added = 0;
    for (uint8_t row = 0; row < TILES_DECK_ROWS; row++) {
        tiles_deck_set_brush((uint8_t)(d + row), chord, 4, 100);
        for (uint8_t step = 0; step < 128u && tiles_deck_toggle_step((uint8_t)(d + row), step); step++) {
            added += 4u;
        }
    }
    assert(tiles_deck_notes_free() == 0u && added + tiles_deck_tape(c)->notes == TILES_DECK_NOTES);
    assert(!tiles_deck_undo() && !tiles_deck_tape_exists(a));
    printf("  undo: a deleted tape and one copied over come back whole; a take or a full pool ends that\n");
}

static void test_halt(void) {
    reset();
    uint8_t tape = tiles_deck_tape_of(3, 0), p = 72;
    tiles_deck_set_brush(tape, &p, 1, 100);
    tiles_deck_toggle_step(tape, 0);
    tiles_deck_launch(tape);
    run(3); /* the note is on */
    tiles_deck_halt();
    assert(!s_ev[s_n - 1].on && s_ev[s_n - 1].pitch == 72); /* ended */
    assert(tiles_deck_playing(3) == 0 && tiles_deck_head_step(3) != TILES_DECK_NONE);
    (void)first_on;
    printf("  the clock stopping ends every note; what played starts again with it\n");
}

static void test_pack(void) {
    reset();
    uint8_t a = tiles_deck_tape_of(2, 0), b = tiles_deck_tape_of(2, 6), chord[3] = {60, 63, 67};
    tiles_deck_set_brush(a, chord, 3, 88);
    tiles_deck_toggle_step(a, 0);
    tiles_deck_toggle_step(a, 37); /* page 3 */
    tiles_deck_set_page(a, 1, true);
    assert(tiles_deck_record_start(b));
    run(20);
    tiles_deck_record_note_on(72, 101);
    run(300);
    tiles_deck_record_note_off(72);
    tiles_deck_record_stop(false);
    assert(tiles_deck_dirty() == (1u << 2));
    static uint8_t buf[4096];
    bool cut;
    uint16_t len = tiles_deck_pack(2, buf, sizeof(buf), &cut);
    assert(!cut && len == TILES_DECK_PACK_HEADER + 7u * TILES_DECK_PACK_NOTE);
    tiles_deck_saved(2);
    assert(tiles_deck_dirty() == 0u);
    tiles_deck_init(&OUT); /* a restart */
    assert(tiles_deck_unpack(2, buf, len) && tiles_deck_dirty() == 0u);
    const tiles_deck_tape_t *t = tiles_deck_tape(a);
    assert(t->pages_on == 0x07u && t->notes == 6 && t->brush_count == 3 && t->brush_velocity == 88 && t->brush[2] == 67);
    assert(tiles_deck_step_on(a, 0) && tiles_deck_step_on(a, 37));
    assert(tiles_deck_tape(b)->notes == 1 && tiles_deck_tape(b)->pages_on != 0u);
    /* Too short for its count: refused, the track left empty but not to be saved. */
    buf[TILES_DECK_ROWS * 8u] = 200u;
    assert(!tiles_deck_unpack(2, buf, len) && !tiles_deck_tape_exists(a) && tiles_deck_dirty() == 0u);
    /* A small buffer: the notes that fit, and it says so. */
    len = tiles_deck_pack(2, buf, TILES_DECK_PACK_HEADER + 2u * TILES_DECK_PACK_NOTE, &cut);
    assert(len == TILES_DECK_PACK_HEADER + 2u * TILES_DECK_PACK_NOTE || len == TILES_DECK_PACK_HEADER);
    printf("  a track packs and unpacks (pages, brush, steps, a take's length), bad bytes refused\n");
}

static void test_set_step(void) {
    reset();
    uint8_t tape = tiles_deck_tape_of(0, 2), chord[3] = {48, 52, 55}, got[4], vel = 0;
    assert(tiles_deck_set_step(tape, 20, chord, 3, 70)); /* page 2 */
    assert(tiles_deck_tape(tape)->pages_on == 0x02u);
    assert(tiles_deck_step_notes(tape, 20, got, 4, &vel) == 3 && vel == 70 && got[0] == 48 && got[2] == 55);
    uint8_t one = 60;
    assert(tiles_deck_set_step(tape, 20, &one, 1, 100) && tiles_deck_tape(tape)->notes == 1);
    tiles_deck_set_step_velocity(tape, 20, 30);
    assert(tiles_deck_step_notes(tape, 20, got, 4, &vel) == 1 && got[0] == 60 && vel == 30);
    assert(tiles_deck_set_step(tape, 20, NULL, 0, 0) && !tiles_deck_step_on(tape, 20));
    printf("  a step's notes set, read back, re-voiced and cleared\n");
}

static void test_drum_steps(void) {
    reset();
    uint8_t tape = tiles_deck_tape_of(TILES_DECK_DRUMS, 1), kick = 36, hat = 38;
    uint16_t steps[8];
    assert(tiles_deck_toggle_pitch(tape, 0, kick, 100) && tiles_deck_toggle_pitch(tape, 0, hat, 90));
    assert(tiles_deck_toggle_pitch(tape, 18, hat, 90)); /* page 2 */
    assert(tiles_deck_tape(tape)->pages_on == 0x03u && tiles_deck_dirty() == 1u << TILES_DECK_DRUMS);
    assert(tiles_deck_page_pitches(tape, 0, 36, steps) == 0x05u && steps[0] == 1u && steps[2] == 1u && steps[1] == 0u);
    assert(tiles_deck_page_pitches(tape, 1, 36, steps) == 0x05u && steps[0] == 0u && steps[2] == 1u << 2);
    /* Off takes that drum only. */
    assert(tiles_deck_toggle_pitch(tape, 0, kick, 100) && tiles_deck_step_on(tape, 0));
    assert(tiles_deck_page_pitches(tape, 0, 36, steps) == 0x04u && tiles_deck_tape(tape)->notes == 2);
    assert(!tiles_deck_toggle_pitch(tape, TILES_DECK_STEPS, kick, 100));
    printf("  the drums' steps, a drum at a time\n");
}

/* 3/4: a page plays 12 of its 16 steps, launches and takes on its bar; back
 * in 4/4 the others play again. */
static void test_signature(void) {
    reset();
    uint8_t tape = tiles_deck_tape_of(0, 0), other = tiles_deck_tape_of(1, 0);
    uint8_t p = 60, q = 64, r = 67;
    assert(tiles_deck_page_steps() == 16 && tiles_deck_bar_pulses() == 96);
    tiles_deck_set_page_steps(0), tiles_deck_set_page_steps(17);
    assert(tiles_deck_page_steps() == 16);
    assert(tiles_deck_set_step(tape, 0, &p, 1, 100) && tiles_deck_set_step(tape, 14, &q, 1, 100));
    assert(tiles_deck_set_step(tape, 16, &r, 1, 100)); /* page 2's first */
    tiles_deck_set_page_steps(12);
    assert(tiles_deck_bar_pulses() == 72);
    tiles_deck_launch(tape);
    run(288);
    assert(count_on(60, 0, 288) == 2 && count_on(64, 0, 288) == 0 && count_on(67, 0, 288) == 2);
    assert(first_on(60) == 0 && first_on(67) == 72);
    run(73);
    assert(tiles_deck_head_step(0) == 16);

    /* A launch waits for the next bar of three. */
    assert(tiles_deck_set_step(other, 0, &q, 1, 100));
    tiles_deck_launch(other);
    run(70);
    assert(tiles_deck_playing(1) == TILES_DECK_NONE);
    run(2);
    assert(s_now == 433 && tiles_deck_playing(1) == 0 && count_on(64, 432, 433) == 1);

    /* A new tape grows by bars of three; a note on beat 1 of bar 2 is page 2's step 1; no change mid-take. */
    uint8_t take = tiles_deck_tape_of(2, 0);
    run(71);
    assert(tiles_deck_record_start(take));
    tiles_deck_set_page_steps(16);
    assert(tiles_deck_page_steps() == 12);
    run(73);
    tiles_deck_record_note_on(72, 90);
    run(6);
    tiles_deck_record_note_off(72);
    tiles_deck_record_stop(true);
    run(65);
    assert(tiles_deck_recording() == TILES_DECK_NONE);
    assert(tiles_deck_tape(take)->pages_on == 3 && tiles_deck_step_on(take, 16) && tiles_deck_tape(take)->notes == 1);

    /* 4/4 again: the kept step sounds. */
    tiles_deck_halt();
    tiles_deck_set_page_steps(16);
    uint32_t from = s_now = 0;
    s_n = 0;
    run(192);
    assert(count_on(64, from + 84, from + 85) == 1 && count_on(67, from + 96, from + 97) == 1);
}

static bool at(uint8_t pitch, uint32_t pulse, uint8_t eighth) {
    for (uint32_t i = 0; i < s_n; i++) {
        if (s_ev[i].on && s_ev[i].pitch == pitch && s_ev[i].at == pulse && s_ev[i].eighth == eighth) {
            return true;
        }
    }
    return false;
}

/* The quantize takes its share of a note's offset off as it plays; an early
 * one, just heard, isn't played again as its place comes. The offsets are kept. */
/* A note recorded over itself is one strike; a roll of thirty-seconds stays. */
static void test_doubles(void) {
    for (uint32_t gap = 1u; gap < 25u; gap++) { /* eighths of a pulse */
        reset();
        uint8_t tape = tiles_deck_tape_of(1, 0);
        assert(tiles_deck_record_start(tape));
        run(24u);
        s_n = 0;
        for (uint32_t k = 0; k < 2u; k++) {
            uint32_t at = 24u * 8u + k * gap;
            run(at / 8u - s_now); /* to that pulse, then into it */
            tiles_deck_pulse(s_now++);
            for (uint8_t e = 1u; e <= at % 8u; e++) {
                tiles_deck_tick(e);
            }
            tiles_deck_record_note_on(43u, 100u);
            tiles_deck_record_note_off(43u);
            if (at / 8u == (at + (k == 0u ? gap : 0u)) / 8u && k == 0u) { /* the second in the same pulse */
                for (uint8_t e = (uint8_t)(at % 8u + 1u); e <= at % 8u + gap; e++) {
                    tiles_deck_tick(e);
                }
                tiles_deck_record_note_on(43u, 100u);
                tiles_deck_record_note_off(43u);
                break;
            }
        }
        tiles_deck_record_stop(true);
        run(96u * 2u - s_now);
        assert(tiles_deck_tape(tape)->notes == 2u);
        s_n = 0;
        uint32_t from = s_now, bar = tiles_deck_bar_pulses();
        run(bar);
        uint32_t ons = count_on(43u, from, from + bar), offs = 0;
        for (uint32_t i = 0; i < s_n; i++) {
            offs += !s_ev[i].on && s_ev[i].pitch == 43u ? 1u : 0u;
        }
        assert(ons == offs);
        assert(ons == (gap < 12u ? 1u : 2u));
    }
}

static void test_quantize(void) {
    assert(tiles_deck_quantize() == 80);
    reset();
    tiles_deck_set_quantize(100);
    uint8_t tape = tiles_deck_tape_of(0, 0);
    assert(tiles_deck_record_start(tape));
    run(23); /* pulse 22 played: step 4 is at 24 */
    tiles_deck_record_note_on(60, 100);
    run(1);
    tiles_deck_record_note_off(60); /* let go before its step */
    run(20); /* 43 played: step 7 is at 42 */
    tiles_deck_record_note_on(62, 100);
    run(4);
    tiles_deck_record_note_off(62);
    tiles_deck_record_stop(true);
    run(47); /* 94 played: the loop's first step is next, after the take has closed */
    tiles_deck_record_note_on(64, 100);
    tiles_deck_record_note_off(64);
    run(1);
    assert(tiles_deck_recording() == TILES_DECK_NONE && s_now == 96 && s_n == 0);
    run(96);
    assert(count_on(60, 0, 192) == 1 && at(60, 96 + 24, 0) && count_on(62, 0, 192) == 1 && at(62, 96 + 42, 0));
    assert(count_on(64, 0, 192) == 0); /* heard just before 96 */
    run(96);
    assert(at(64, 192, 0) && count_on(60, 192, 288) == 1);

    /* The same tape as it was played, then half way, then 80 %. */
    tiles_deck_set_quantize(0);
    run(96);
    assert(at(60, 288 + 22, 0) && at(62, 288 + 43, 0) && at(64, 288 + 94, 0));
    tiles_deck_set_quantize(50);
    run(96);
    assert(at(60, 384 + 23, 0) && at(62, 384 + 42, 4) && at(64, 384 + 95, 0));
    tiles_deck_set_quantize(80);
    run(96);
    assert(at(60, 480 + 23, 5) && at(62, 480 + 42, 2) && at(64, 480 + 95, 5));

    /* A note between pulses keeps its place, saved and loaded; an older save has none. */
    reset();
    assert(tiles_deck_record_start(tape));
    run(11);
    tiles_deck_tick(5); /* 10 5/8: step 2 is at 12 */
    tiles_deck_record_note_on(60, 100);
    run(1);
    tiles_deck_record_note_off(60);
    tiles_deck_record_stop(true);
    run(84 + 96);
    assert(count_on(60, 0, 192) == 1 && at(60, 96 + 10, 5));
    static uint8_t buf[256];
    bool cut;
    uint16_t len = tiles_deck_pack(0, buf, sizeof(buf), &cut);
    for (uint8_t old = 0; old < 2; old++) {
        reset();
        buf[TILES_DECK_PACK_HEADER + 4u] &= old ? 0x1Fu : 0xFFu;
        assert(tiles_deck_unpack(0, buf, len));
        tiles_deck_launch(tape);
        run(96);
        assert(count_on(60, 0, 96) == 1 && at(60, 10, old ? 0 : 5));
    }

    /* Stopped between its pulse and its place: not played. */
    reset();
    buf[TILES_DECK_PACK_HEADER + 4u] |= 5u << 5;
    assert(tiles_deck_unpack(0, buf, len));
    tiles_deck_launch(tape);
    run(10);
    tiles_deck_pulse(s_now++);
    tiles_deck_stop_now(tape);
    run(20);
    assert(s_n == 0);
}

int main(void) {
    test_quantize();
    test_doubles();
    test_signature();
    test_set_step();
    test_drum_steps();
    test_pack();
    test_steps_and_pages();
    test_launch_and_scenes();
    test_recording();
    test_copy_clear_pool();
    test_halt();
    test_step_transport();
    test_song_transport();
    test_undo_deleted();
    printf("test_deck_core: ok\n");
    return 0;
}
