#include "deck_core.h"

#include <string.h>

#define SOUNDING 16u   /* notes held on at once per track */
#define UNDO_NOTES 256u
#define HELD 16u       /* notes held at once while recording */
#define STEP_EIGHTHS (TILES_DECK_STEP_PULSES * 8u)

static tiles_deck_tape_t s_tape[TILES_DECK_TAPES];
static tiles_deck_note_t s_note[TILES_DECK_NOTES];
_Static_assert(sizeof(tiles_deck_note_t) == 6u, "a note in six bytes");
static uint16_t s_used;
static const tiles_deck_out_t *s_out;
static uint32_t s_abs; /* pulses played since init */
static uint8_t s_dirty; /* a bit a track */
static uint8_t s_page_steps = TILES_DECK_PAGE_STEPS;
static uint8_t s_quantize = 80u; /* % */
static uint8_t s_eighth;         /* into the pulse last played */
/* Notes recorded early, their steps still to come: the player has just heard
 * them, so that pulse doesn't play them again. */
static struct {
    uint32_t at;
    uint16_t note;
} s_heard[HELD];
static uint8_t s_heard_next;
/* This pulse's notes that fall after it, at their eighth. */
static struct {
    uint16_t note;
    uint8_t track, eighth;
} s_late[32];
static uint8_t s_late_count;

static void touched(uint8_t tape) {
    s_dirty |= (uint8_t)(1u << (tape / TILES_DECK_ROWS));
}

typedef struct {
    uint8_t pitch;
    uint8_t struck; /* pulses since, up to 7, x 8, + the eighth it came on */
    uint16_t left;  /* 0: ended, kept a moment to know a double */
} sounding_t;

static struct {
    uint8_t row, queued;
    uint8_t paused; /* the row stopped mid-loop, its place in from */
    bool soon;      /* the queued row starts at the next step, at from */
    uint32_t head;  /* the next pulse to play, in the loop */
    sounding_t on[SOUNDING];
    uint8_t on_count;
    uint16_t from;
} s_track[TILES_DECK_TRACKS];

static struct {
    uint8_t tape;
    bool growing, end_at_bar;
    struct {
        uint8_t pitch;
        uint16_t note;
        uint32_t start;
    } held[HELD];
    uint8_t held_count;
    tiles_deck_note_t undo[UNDO_NOTES];
    uint16_t undo_count;
    uint8_t undo_tape, undo_pages;
    bool undo_valid;
} s_rec;

/* What the last song stop stopped, a row a track; a launch forgets it. */
static uint8_t s_song_row[TILES_DECK_TRACKS];

static void forget_song(void) {
    memset(s_song_row, TILES_DECK_NONE, sizeof(s_song_row));
}

/* A tape deleted, for undo: its notes stay in the pool under BIN, counted as
 * free, until their room is needed. */
#define BIN 0xFEu
static uint8_t s_bin_of; /* the tape, or NONE */
static tiles_deck_tape_t s_bin;

static void empty_bin(void) {
    for (uint16_t i = 0; s_bin_of != TILES_DECK_NONE && i < TILES_DECK_NOTES; i++) {
        if (s_note[i].tape == BIN) {
            s_note[i].tape = TILES_DECK_NONE;
        }
    }
    s_bin_of = TILES_DECK_NONE;
}

static uint32_t pages_count(uint8_t pages) {
    return (uint32_t)__builtin_popcount(pages);
}

static uint32_t loop_pulses(const tiles_deck_tape_t *t) {
    return pages_count(t->pages_on) * tiles_deck_bar_pulses();
}

/* A step's place among those that play (its page must be on, the step in the bar). */
static uint32_t logical_step(uint8_t pages, uint8_t step) {
    uint32_t page = step / TILES_DECK_PAGE_STEPS;
    return pages_count((uint8_t)(pages & ((1u << page) - 1u))) * s_page_steps + step % TILES_DECK_PAGE_STEPS;
}

/* The step at a place among those that play. */
static uint8_t actual_step(uint8_t pages, uint32_t logical) {
    uint32_t k = logical / s_page_steps;
    for (uint32_t page = 0; page < TILES_DECK_PAGES; page++) {
        if ((pages >> page) & 1u) {
            if (k == 0u) {
                return (uint8_t)(page * TILES_DECK_PAGE_STEPS + logical % s_page_steps);
            }
            k--;
        }
    }
    return 0u;
}

static void free_note(uint16_t i) {
    tiles_deck_tape_t *t = &s_tape[s_note[i].tape];
    t->notes--;
    s_note[i].tape = TILES_DECK_NONE;
    s_used--;
}

static tiles_deck_note_t *add_note(uint8_t tape, uint8_t step, int8_t offset, uint8_t pitch, uint8_t velocity,
                                   uint16_t length, uint16_t *index) {
    if (s_used >= TILES_DECK_NOTES) {
        return NULL;
    }
    if (s_bin_of != TILES_DECK_NONE && s_used + s_bin.notes >= TILES_DECK_NOTES) {
        empty_bin();
    }
    for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
        if (s_note[i].tape == TILES_DECK_NONE) {
            tiles_deck_note_t *n = &s_note[i];
            *n = (tiles_deck_note_t){.tape = tape,
                                     .step = step,
                                     .pitch = pitch,
                                     .velocity = velocity,
                                     .length = length < TILES_DECK_NOTE_LENGTH_MAX ? length : TILES_DECK_NOTE_LENGTH_MAX,
                                     .offset = offset};
            s_tape[tape].notes++;
            s_used++;
            if (index != NULL) {
                *index = i;
            }
            return n;
        }
    }
    return NULL;
}

static void all_off(uint8_t track) {
    for (uint8_t i = 0; i < s_track[track].on_count; i++) {
        if (s_track[track].on[i].left > 0u && s_out != NULL && s_out->note_off != NULL) {
            s_out->note_off(track, s_track[track].on[i].pitch);
        }
    }
    s_track[track].on_count = 0u;
    for (uint8_t i = 0; i < s_late_count;) {
        if (s_late[i].track == track) {
            s_late[i] = s_late[--s_late_count];
        } else {
            i++;
        }
    }
}

/* Within this of each other, two of the same pitch are one strike: takes
 * played over each other, or a pad that bounced. A thirty-second's roll is
 * twice as far apart. */
#define DOUBLE_EIGHTHS 12u

static uint32_t eighths_since(const sounding_t *s, uint8_t eighth) {
    return (s->struck & ~7u) + eighth - (s->struck & 7u);
}

static void fire(uint8_t track, const tiles_deck_note_t *n, uint8_t eighth) {
    sounding_t *on = s_track[track].on;
    uint8_t count = s_track[track].on_count;
    for (uint8_t i = 0; i < count; i++) {
        if (on[i].pitch == n->pitch) { /* the same pitch again: end it first */
            if (eighths_since(&on[i], eighth) < DOUBLE_EIGHTHS) {
                if (on[i].left > 0u && n->length > on[i].left) {
                    on[i].left = n->length;
                }
                return;
            }
            if (on[i].left > 0u && s_out != NULL && s_out->note_off != NULL) {
                s_out->note_off(track, n->pitch);
            }
            on[i] = on[--count];
            break;
        }
    }
    if (count == SOUNDING) { /* full: the oldest goes */
        if (on[0].left > 0u && s_out != NULL && s_out->note_off != NULL) {
            s_out->note_off(track, on[0].pitch);
        }
        memmove(&on[0], &on[1], (SOUNDING - 1u) * sizeof(on[0]));
        count--;
    }
    /* It ends on a pulse: the nearest to its length from here. */
    on[count++] = (sounding_t){n->pitch, eighth, (uint16_t)((n->length > 0u ? n->length : 1u) + (eighth >= 4u ? 1u : 0u))};
    s_track[track].on_count = count;
    if (s_out != NULL && s_out->note_on != NULL) {
        s_out->note_on(track, n->pitch, n->velocity);
    }
}

void tiles_deck_init(const tiles_deck_out_t *out) {
    s_out = out;
    memset(s_tape, 0, sizeof(s_tape));
    for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
        s_note[i].tape = TILES_DECK_NONE;
    }
    s_used = 0u;
    s_abs = 0u;
    s_eighth = 0u;
    s_late_count = 0u;
    s_dirty = 0u;
    s_bin_of = TILES_DECK_NONE;
    memset(s_heard, 0xFF, sizeof(s_heard));
    forget_song();
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        s_track[t].row = TILES_DECK_NONE;
        s_track[t].queued = TILES_DECK_NONE;
        s_track[t].paused = TILES_DECK_NONE;
        s_track[t].soon = false;
        s_track[t].head = 0u;
        s_track[t].on_count = 0u;
    }
    memset(&s_rec, 0, sizeof(s_rec));
    s_rec.tape = TILES_DECK_NONE;
}

/* ---- Tapes ---- */

const tiles_deck_tape_t *tiles_deck_tape(uint8_t tape) {
    return &s_tape[tape < TILES_DECK_TAPES ? tape : 0u];
}

bool tiles_deck_tape_exists(uint8_t tape) {
    return tape < TILES_DECK_TAPES && (s_tape[tape].pages_on != 0u || s_tape[tape].notes != 0u);
}

bool tiles_deck_step_on(uint8_t tape, uint8_t step) {
    for (uint16_t i = 0; tape < TILES_DECK_TAPES && i < TILES_DECK_NOTES; i++) {
        if (s_note[i].tape == tape && s_note[i].step == step) {
            return true;
        }
    }
    return false;
}

bool tiles_deck_toggle_step(uint8_t tape, uint8_t step) {
    if (tape >= TILES_DECK_TAPES || step >= TILES_DECK_STEPS) {
        return false;
    }
    if (tiles_deck_step_on(tape, step)) {
        for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
            if (s_note[i].tape == tape && s_note[i].step == step) {
                free_note(i);
            }
        }
        touched(tape);
        return true;
    }
    tiles_deck_tape_t *t = &s_tape[tape];
    uint8_t count = t->brush_count > 0u ? t->brush_count : 1u;
    if (TILES_DECK_NOTES - s_used < count) {
        return false;
    }
    for (uint8_t k = 0; k < count; k++) {
        uint8_t pitch = t->brush_count > 0u ? t->brush[k] : 60u;
        uint8_t velocity = t->brush_velocity > 0u ? t->brush_velocity : 100u;
        (void)add_note(tape, step, 0, pitch, velocity, TILES_DECK_STEP_PULSES, NULL);
    }
    t->pages_on |= (uint8_t)(1u << (step / TILES_DECK_PAGE_STEPS)); /* writing on a page switches it on */
    touched(tape);
    return true;
}

uint8_t tiles_deck_step_notes(uint8_t tape, uint8_t step, uint8_t *pitches, uint8_t cap, uint8_t *velocity) {
    uint8_t n = 0;
    for (uint16_t i = 0; tape < TILES_DECK_TAPES && i < TILES_DECK_NOTES && n < cap; i++) {
        if (s_note[i].tape == tape && s_note[i].step == step && !s_note[i].held) {
            if (n == 0u && velocity != NULL) {
                *velocity = s_note[i].velocity;
            }
            pitches[n++] = s_note[i].pitch;
        }
    }
    return n;
}

bool tiles_deck_set_step(uint8_t tape, uint8_t step, const uint8_t *pitches, uint8_t count, uint8_t velocity) {
    if (tape >= TILES_DECK_TAPES || step >= TILES_DECK_STEPS) {
        return false;
    }
    uint16_t had = 0;
    for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
        had += s_note[i].tape == tape && s_note[i].step == step ? 1u : 0u;
    }
    if (TILES_DECK_NOTES - s_used + had < count) {
        return false;
    }
    for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
        if (s_note[i].tape == tape && s_note[i].step == step) {
            free_note(i);
        }
    }
    for (uint8_t k = 0; k < count; k++) {
        (void)add_note(tape, step, 0, pitches[k], velocity, TILES_DECK_STEP_PULSES, NULL);
    }
    if (count > 0u) {
        s_tape[tape].pages_on |= (uint8_t)(1u << (step / TILES_DECK_PAGE_STEPS));
    }
    touched(tape);
    return true;
}

bool tiles_deck_toggle_pitch(uint8_t tape, uint8_t step, uint8_t pitch, uint8_t velocity) {
    if (tape >= TILES_DECK_TAPES || step >= TILES_DECK_STEPS) {
        return false;
    }
    bool was = false;
    for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
        if (s_note[i].tape == tape && s_note[i].step == step && s_note[i].pitch == pitch) {
            free_note(i);
            was = true;
        }
    }
    if (!was) {
        if (add_note(tape, step, 0, pitch, velocity, TILES_DECK_STEP_PULSES, NULL) == NULL) {
            return false;
        }
        s_tape[tape].pages_on |= (uint8_t)(1u << (step / TILES_DECK_PAGE_STEPS));
    }
    touched(tape);
    return true;
}

bool tiles_deck_set_pitch_velocity(uint8_t tape, uint8_t step, uint8_t pitch, uint8_t velocity) {
    bool changed = false;
    for (uint16_t i = 0; tape < TILES_DECK_TAPES && i < TILES_DECK_NOTES; i++) {
        if (s_note[i].tape == tape && s_note[i].step == step && s_note[i].pitch == pitch && s_note[i].velocity != velocity) {
            s_note[i].velocity = velocity;
            changed = true;
        }
    }
    if (changed) {
        touched(tape);
    }
    return changed;
}

uint8_t tiles_deck_page_pitches(uint8_t tape, uint8_t page, uint8_t first, uint16_t steps[8]) {
    uint8_t found = 0u;
    memset(steps, 0, 8u * sizeof(steps[0]));
    for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
        uint8_t k = (uint8_t)(s_note[i].pitch - first);
        if (s_note[i].tape != tape || k >= 8u) {
            continue;
        }
        found |= (uint8_t)(1u << k);
        if (s_note[i].step / TILES_DECK_PAGE_STEPS == page) {
            steps[k] |= (uint16_t)(1u << (s_note[i].step % TILES_DECK_PAGE_STEPS));
        }
    }
    return found;
}

void tiles_deck_set_step_velocity(uint8_t tape, uint8_t step, uint8_t velocity) {
    for (uint16_t i = 0; tape < TILES_DECK_TAPES && i < TILES_DECK_NOTES; i++) {
        if (s_note[i].tape == tape && s_note[i].step == step) {
            s_note[i].velocity = velocity;
            touched(tape);
        }
    }
}

static void loop_changed(uint8_t tape) {
    uint8_t track = tape / TILES_DECK_ROWS;
    if (s_track[track].row == tape % TILES_DECK_ROWS) {
        uint32_t loop = loop_pulses(&s_tape[tape]);
        s_track[track].head = loop > 0u ? s_track[track].head % loop : 0u;
    }
}

void tiles_deck_set_page(uint8_t tape, uint8_t page, bool on) {
    if (tape >= TILES_DECK_TAPES || page >= TILES_DECK_PAGES) {
        return;
    }
    uint8_t bit = (uint8_t)(1u << page);
    s_tape[tape].pages_on = on ? (uint8_t)(s_tape[tape].pages_on | bit) : (uint8_t)(s_tape[tape].pages_on & ~bit);
    loop_changed(tape);
    touched(tape);
}

void tiles_deck_set_brush(uint8_t tape, const uint8_t *pitches, uint8_t count, uint8_t velocity) {
    if (tape >= TILES_DECK_TAPES) {
        return;
    }
    tiles_deck_tape_t *t = &s_tape[tape];
    t->brush_count = count < TILES_DECK_BRUSH ? count : TILES_DECK_BRUSH;
    memcpy(t->brush, pitches, t->brush_count);
    t->brush_velocity = velocity; /* not a change to save by itself: it moves with every chord played */
}

void tiles_deck_set_layout(uint8_t tape, uint8_t layout) {
    if (tape < TILES_DECK_TAPES) {
        s_tape[tape].layout = layout;
        touched(tape);
    }
}

static void stop_track_now(uint8_t track) {
    all_off(track);
    s_track[track].row = TILES_DECK_NONE;
    s_track[track].queued = TILES_DECK_NONE;
    s_track[track].paused = TILES_DECK_NONE;
    s_track[track].soon = false;
    s_track[track].head = 0u;
}

static void free_notes_of(uint8_t tape) {
    for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
        if (s_note[i].tape == tape) {
            free_note(i);
        }
    }
}

void tiles_deck_clear_tape(uint8_t tape) {
    if (tape >= TILES_DECK_TAPES) {
        return;
    }
    if (s_rec.tape == tape) {
        tiles_deck_record_stop(false);
    }
    uint8_t track = tape / TILES_DECK_ROWS;
    if (s_track[track].row == tape % TILES_DECK_ROWS || s_track[track].paused == tape % TILES_DECK_ROWS) {
        stop_track_now(track);
    }
    free_notes_of(tape);
    memset(&s_tape[tape], 0, sizeof(s_tape[tape]));
    touched(tape);
}

void tiles_deck_delete_tape(uint8_t tape) {
    if (tiles_deck_tape_exists(tape)) {
        if (s_rec.tape == tape) {
            tiles_deck_record_stop(false);
        }
        empty_bin();
        s_rec.undo_valid = false;
        s_bin = s_tape[tape];
        s_bin_of = tape;
        for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
            if (s_note[i].tape == tape) {
                s_note[i].tape = BIN;
                s_used--;
            }
        }
        s_tape[tape].notes = 0u;
    }
    tiles_deck_clear_tape(tape);
}

bool tiles_deck_copy_tape(uint8_t from, uint8_t to) {
    if (from >= TILES_DECK_TAPES || to >= TILES_DECK_TAPES || from == to) {
        return from == to;
    }
    if (TILES_DECK_NOTES - s_used + s_tape[to].notes < s_tape[from].notes) {
        return false;
    }
    tiles_deck_delete_tape(to);
    s_tape[to] = s_tape[from];
    s_tape[to].notes = 0u;
    for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
        const tiles_deck_note_t n = s_note[i];
        if (n.tape == from && !n.held) {
            (void)add_note(to, n.step, n.offset, n.pitch, n.velocity, n.length, NULL);
        }
    }
    return true;
}

uint16_t tiles_deck_notes_free(void) {
    return (uint16_t)(TILES_DECK_NOTES - s_used);
}

/* ---- Playback ---- */

uint32_t tiles_deck_bar_pulses(void) {
    return s_page_steps * TILES_DECK_STEP_PULSES;
}

uint8_t tiles_deck_page_steps(void) {
    return s_page_steps;
}

void tiles_deck_set_quantize(uint8_t percent) {
    s_quantize = percent < 100u ? percent : 100u;
}

uint8_t tiles_deck_quantize(void) {
    return s_quantize;
}

/* What the quantize leaves of an offset, in eighths. */
static int32_t played_offset(int32_t offset) {
    int32_t x = offset * (100 - (int32_t)s_quantize);
    return (x + (x >= 0 ? 50 : -50)) / 100;
}

static bool just_heard(uint16_t note) {
    for (uint8_t i = 0; i < HELD; i++) {
        if (s_heard[i].at == s_abs && s_heard[i].note == note) {
            return true;
        }
    }
    return false;
}

void tiles_deck_set_page_steps(uint8_t steps) {
    if (steps == 0u || steps > TILES_DECK_PAGE_STEPS || s_rec.tape != TILES_DECK_NONE) {
        return;
    }
    s_page_steps = steps;
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        if (s_track[t].row != TILES_DECK_NONE) {
            loop_changed(tiles_deck_tape_of(t, s_track[t].row));
        }
    }
}

static void finish_take(void) {
    uint8_t tape = s_rec.tape;
    touched(tape);
    for (uint8_t i = 0; i < s_rec.held_count; i++) {
        tiles_deck_note_t *n = &s_note[s_rec.held[i].note];
        uint32_t len = s_abs - s_rec.held[i].start;
        n->length = (uint16_t)(len > 0u ? (len < TILES_DECK_NOTE_LENGTH_MAX ? len : TILES_DECK_NOTE_LENGTH_MAX) : 1u);
        n->held = 0u;
    }
    s_rec.held_count = 0u;
    s_rec.growing = false;
    s_rec.end_at_bar = false;
    s_rec.tape = TILES_DECK_NONE;
    (void)tape;
}

static void play_pulse(uint8_t track) {
    if (s_track[track].row == TILES_DECK_NONE) {
        return;
    }
    /* Notes due to end. */
    sounding_t *on = s_track[track].on;
    for (uint8_t i = 0; i < s_track[track].on_count;) {
        on[i].struck = (uint8_t)(on[i].struck < 56u ? on[i].struck + 8u : on[i].struck);
        if (on[i].left > 0u && --on[i].left == 0u && s_out != NULL && s_out->note_off != NULL) {
            s_out->note_off(track, on[i].pitch);
        }
        if (on[i].left == 0u && (on[i].struck & ~7u) >= DOUBLE_EIGHTHS + 7u) {
            on[i] = on[--s_track[track].on_count];
        } else {
            i++;
        }
    }
    uint8_t tape = tiles_deck_tape_of(track, s_track[track].row);
    tiles_deck_tape_t *t = &s_tape[tape];
    uint32_t loop = loop_pulses(t);
    if (loop == 0u) {
        return;
    }
    uint32_t head = s_track[track].head;
    for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
        const tiles_deck_note_t *n = &s_note[i];
        if (n->tape != tape || n->held || !((t->pages_on >> (n->step / TILES_DECK_PAGE_STEPS)) & 1u) ||
            n->step % TILES_DECK_PAGE_STEPS >= s_page_steps) {
            continue;
        }
        int32_t start = (int32_t)(logical_step(t->pages_on, n->step) * STEP_EIGHTHS) + played_offset(n->offset);
        int32_t around = (int32_t)(loop * 8u);
        start = (start + around) % around;
        if ((uint32_t)start / 8u != head || just_heard(i)) {
            continue;
        }
        uint8_t eighth = (uint8_t)(start % 8);
        if (eighth > 0u && s_late_count < sizeof(s_late) / sizeof(s_late[0])) {
            s_late[s_late_count].note = i;
            s_late[s_late_count].track = track;
            s_late[s_late_count++].eighth = eighth;
        } else {
            fire(track, n, 0u);
        }
    }
    head++;
    if (s_rec.tape == tape && head % tiles_deck_bar_pulses() == 0u) {
        if (s_rec.end_at_bar) {
            finish_take(); /* the loop closes at the end of this bar */
        } else if (s_rec.growing && head == loop && pages_count(t->pages_on) < TILES_DECK_PAGES) {
            t->pages_on |= (uint8_t)(1u << pages_count(t->pages_on)); /* grows: the next page comes on */
            loop = loop_pulses(t);
        }
    }
    s_track[track].head = head >= loop ? 0u : head;
}

/* The queued row takes the track: from its top, or a soon start's place. */
static void take_queued(uint8_t track) {
    uint8_t q = s_track[track].queued;
    if (q == TILES_DECK_STOP) {
        stop_track_now(track);
        return;
    }
    all_off(track);
    uint32_t loop = loop_pulses(&s_tape[tiles_deck_tape_of(track, q)]);
    s_track[track].row = q;
    s_track[track].head = s_track[track].soon && s_track[track].from < loop ? s_track[track].from : 0u;
    s_track[track].queued = TILES_DECK_NONE;
    s_track[track].paused = TILES_DECK_NONE;
    s_track[track].soon = false;
}

void tiles_deck_tick(uint8_t eighth) {
    s_eighth = eighth < 7u ? eighth : 7u;
    for (uint8_t i = 0; i < s_late_count;) {
        if (s_late[i].eighth > s_eighth) {
            i++;
            continue;
        }
        const tiles_deck_note_t *n = &s_note[s_late[i].note];
        uint8_t track = s_late[i].track, at = s_late[i].eighth;
        s_late[i] = s_late[--s_late_count];
        if (n->tape == tiles_deck_tape_of(track, s_track[track].row)) { /* not cleared since */
            fire(track, n, at);
        }
    }
}

void tiles_deck_pulse(uint32_t song_pulse) {
    tiles_deck_tick(7u);
    s_eighth = 0u;
    bool bar = song_pulse % tiles_deck_bar_pulses() == 0u;
    if (song_pulse % TILES_DECK_SNAP_PULSES == 0u) {
        for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
            if (s_track[t].queued != TILES_DECK_NONE && (bar || s_track[t].soon)) {
                take_queued(t);
            }
        }
    }
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        play_pulse(t);
    }
    s_abs++;
}

void tiles_deck_halt(void) {
    if (s_rec.tape != TILES_DECK_NONE) {
        finish_take();
    }
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        all_off(t);
        s_track[t].head = 0u;
        if (s_track[t].queued != TILES_DECK_NONE) {
            take_queued(t);
        }
    }
}

void tiles_deck_launch(uint8_t tape) {
    if (tape >= TILES_DECK_TAPES) {
        return;
    }
    uint8_t track = tape / TILES_DECK_ROWS, row = tape % TILES_DECK_ROWS;
    forget_song();
    if (s_track[track].queued == row) {
        s_track[track].queued = TILES_DECK_NONE; /* a second tap takes the launch back */
    } else if (s_track[track].row == row || !tiles_deck_tape_exists(tape)) {
        s_track[track].queued = s_track[track].row == TILES_DECK_NONE ? TILES_DECK_NONE : TILES_DECK_STOP;
    } else {
        s_track[track].queued = row;
    }
    s_track[track].soon = false;
}

void tiles_deck_launch_scene(uint8_t row) {
    forget_song();
    for (uint8_t t = 0; t < TILES_DECK_TRACKS && row < TILES_DECK_ROWS; t++) {
        if (tiles_deck_tape_exists(tiles_deck_tape_of(t, row))) {
            s_track[t].queued = s_track[t].row == row ? TILES_DECK_NONE : row;
        } else {
            s_track[t].queued = s_track[t].row == TILES_DECK_NONE ? TILES_DECK_NONE : TILES_DECK_STOP;
        }
        s_track[t].soon = false;
    }
}

void tiles_deck_stop_all(void) {
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        s_track[t].queued = s_track[t].row == TILES_DECK_NONE ? TILES_DECK_NONE : TILES_DECK_STOP;
        s_track[t].soon = false;
    }
}

void tiles_deck_stop_now(uint8_t tape) {
    if (tape >= TILES_DECK_TAPES) {
        return;
    }
    uint8_t track = tape / TILES_DECK_ROWS, row = tape % TILES_DECK_ROWS;
    if (s_track[track].row != row) {
        if (s_track[track].queued == row) {
            s_track[track].queued = TILES_DECK_NONE; /* a start called off: the place kept */
            s_track[track].soon = false;
        } else if (s_track[track].paused == row) {
            s_track[track].paused = TILES_DECK_NONE; /* stopped twice: the top */
        }
        return;
    }
    if (s_rec.tape == tape) {
        finish_take();
    }
    uint32_t loop = loop_pulses(&s_tape[tape]);
    /* From the next thirty-second: what already played isn't played twice. */
    uint32_t from = (s_track[track].head + TILES_DECK_SNAP_PULSES - 1u) / TILES_DECK_SNAP_PULSES *
                    TILES_DECK_SNAP_PULSES;
    stop_track_now(track);
    if (from > 0u && from < loop) {
        s_track[track].paused = row;
        s_track[track].from = (uint16_t)from;
    }
}

bool tiles_deck_play_soon(uint8_t tape) {
    if (tape >= TILES_DECK_TAPES || !tiles_deck_tape_exists(tape)) {
        return false;
    }
    uint8_t track = tape / TILES_DECK_ROWS, row = tape % TILES_DECK_ROWS;
    if (s_rec.tape != TILES_DECK_NONE && s_rec.tape / TILES_DECK_ROWS == track) {
        return false; /* a take keeps its track */
    }
    if (s_track[track].paused != row || s_track[track].row != TILES_DECK_NONE) {
        s_track[track].from = 0u; /* playing: it starts over */
    }
    s_track[track].queued = row;
    s_track[track].soon = true;
    return true;
}

bool tiles_deck_song_stop(void) {
    bool on = false;
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        on |= s_track[t].row != TILES_DECK_NONE || s_track[t].queued != TILES_DECK_NONE;
    }
    if (!on) {
        for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
            s_track[t].paused = TILES_DECK_NONE;
        }
        return false;
    }
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        uint8_t row = s_track[t].row, q = s_track[t].queued;
        /* A launch still waiting is what the player wants next; a stop, nothing. */
        s_song_row[t] = q == TILES_DECK_STOP ? TILES_DECK_NONE : q != TILES_DECK_NONE ? q : row;
        s_track[t].queued = TILES_DECK_NONE;
        s_track[t].soon = false;
        if (row != TILES_DECK_NONE) {
            tiles_deck_stop_now(tiles_deck_tape_of(t, row));
        }
    }
    return true;
}

bool tiles_deck_song_play(uint8_t row) {
    bool playing = tiles_deck_any_playing(), stopped = false, any = false;
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        stopped |= s_song_row[t] != TILES_DECK_NONE && tiles_deck_tape_exists(tiles_deck_tape_of(t, s_song_row[t]));
    }
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        uint8_t r = playing ? s_track[t].row : stopped ? s_song_row[t] : row;
        any |= r < TILES_DECK_ROWS && tiles_deck_play_soon(tiles_deck_tape_of(t, r));
    }
    return any;
}

uint8_t tiles_deck_paused_step(uint8_t tape) {
    if (tape >= TILES_DECK_TAPES) {
        return TILES_DECK_NONE;
    }
    uint8_t track = tape / TILES_DECK_ROWS;
    const tiles_deck_tape_t *t = &s_tape[tape];
    if (s_track[track].paused != tape % TILES_DECK_ROWS || s_track[track].row != TILES_DECK_NONE ||
        s_track[track].from >= loop_pulses(t)) {
        return TILES_DECK_NONE;
    }
    return actual_step(t->pages_on, s_track[track].from / TILES_DECK_STEP_PULSES);
}

uint8_t tiles_deck_playing(uint8_t track) {
    return track < TILES_DECK_TRACKS ? s_track[track].row : TILES_DECK_NONE;
}

uint8_t tiles_deck_queued(uint8_t track) {
    return track < TILES_DECK_TRACKS ? s_track[track].queued : TILES_DECK_NONE;
}

bool tiles_deck_any_playing(void) {
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        if (s_track[t].row != TILES_DECK_NONE) {
            return true;
        }
    }
    return false;
}

uint8_t tiles_deck_head_step(uint8_t track) {
    if (track >= TILES_DECK_TRACKS || s_track[track].row == TILES_DECK_NONE) {
        return TILES_DECK_NONE;
    }
    const tiles_deck_tape_t *t = &s_tape[tiles_deck_tape_of(track, s_track[track].row)];
    if (t->pages_on == 0u) {
        return TILES_DECK_NONE;
    }
    uint32_t loop = loop_pulses(t);
    uint32_t now = (s_track[track].head + loop - 1u) % loop; /* the pulse last played */
    return actual_step(t->pages_on, now / TILES_DECK_STEP_PULSES);
}

/* ---- Recording ---- */

bool tiles_deck_record_start(uint8_t tape) {
    if (tape >= TILES_DECK_TAPES || s_rec.tape != TILES_DECK_NONE) {
        return false;
    }
    empty_bin(); /* undo is this take's now */
    s_rec.undo_tape = tape;
    s_rec.undo_pages = s_tape[tape].pages_on;
    s_rec.undo_count = 0u;
    s_rec.undo_valid = s_tape[tape].notes <= UNDO_NOTES;
    for (uint16_t i = 0; s_rec.undo_valid && i < TILES_DECK_NOTES; i++) {
        if (s_note[i].tape == tape) {
            s_rec.undo[s_rec.undo_count++] = s_note[i];
        }
    }
    s_rec.growing = !tiles_deck_tape_exists(tape);
    if (s_rec.growing) {
        s_tape[tape].pages_on = 1u;
    }
    s_rec.end_at_bar = false;
    s_rec.held_count = 0u;
    s_rec.tape = tape;
    uint8_t track = tape / TILES_DECK_ROWS;
    all_off(track);
    s_track[track].row = tape % TILES_DECK_ROWS;
    s_track[track].queued = TILES_DECK_NONE;
    s_track[track].paused = TILES_DECK_NONE;
    s_track[track].soon = false;
    s_track[track].head = 0u;
    return true;
}

void tiles_deck_record_note_on(uint8_t pitch, uint8_t velocity) {
    uint8_t tape = s_rec.tape;
    if (tape == TILES_DECK_NONE || s_rec.held_count == HELD) {
        return;
    }
    tiles_deck_tape_t *t = &s_tape[tape];
    uint32_t loop = loop_pulses(t);
    if (loop == 0u) {
        return;
    }
    /* Between the pulse last played and the next: on the nearest step, the
     * rest as its offset. */
    uint32_t now = (s_track[tape / TILES_DECK_ROWS].head + loop - 1u) % loop;
    uint32_t place = now * 8u + s_eighth;
    uint32_t logical = (place + STEP_EIGHTHS / 2u) / STEP_EIGHTHS;
    int32_t offset = (int32_t)place - (int32_t)(logical * STEP_EIGHTHS);
    if (logical * TILES_DECK_STEP_PULSES >= loop) {
        if (s_rec.growing && !s_rec.end_at_bar && pages_count(t->pages_on) < TILES_DECK_PAGES) {
            t->pages_on |= (uint8_t)(1u << pages_count(t->pages_on)); /* early on the page about to grow */
        } else {
            logical = 0u; /* just before the loop's start: the first step, early */
        }
    }
    uint16_t index;
    tiles_deck_note_t *n =
        add_note(tape, actual_step(t->pages_on, logical), (int8_t)offset, pitch, velocity, 0u, &index);
    if (n == NULL) {
        return;
    }
    n->held = 1u;
    int32_t wait = ((int32_t)s_eighth + played_offset(offset) - offset) / 8; /* pulses until it plays */
    if (wait > 0) {
        s_heard[s_heard_next].at = s_abs - 1u + (uint32_t)wait;
        s_heard[s_heard_next].note = index;
        s_heard_next = (uint8_t)((s_heard_next + 1u) % HELD);
    }
    s_rec.held[s_rec.held_count].pitch = pitch;
    s_rec.held[s_rec.held_count].note = index;
    s_rec.held[s_rec.held_count].start = s_abs;
    s_rec.held_count++;
}

void tiles_deck_record_note_off(uint8_t pitch) {
    for (uint8_t i = 0; i < s_rec.held_count; i++) {
        if (s_rec.held[i].pitch == pitch) {
            tiles_deck_note_t *n = &s_note[s_rec.held[i].note];
            uint32_t len = s_abs - s_rec.held[i].start;
            n->length = (uint16_t)(len > 0u ? (len < TILES_DECK_NOTE_LENGTH_MAX ? len : TILES_DECK_NOTE_LENGTH_MAX) : 1u);
            n->held = 0u;
            s_rec.held[i] = s_rec.held[--s_rec.held_count];
            return;
        }
    }
}

void tiles_deck_record_stop(bool at_bar_end) {
    if (s_rec.tape == TILES_DECK_NONE) {
        return;
    }
    if (at_bar_end) {
        s_rec.end_at_bar = true;
    } else {
        finish_take();
    }
}

uint8_t tiles_deck_recording(void) {
    return s_rec.tape;
}

bool tiles_deck_undo(void) {
    bool deleted = s_bin_of != TILES_DECK_NONE;
    if (!deleted && !s_rec.undo_valid) {
        return false;
    }
    uint8_t tape = deleted ? s_bin_of : s_rec.undo_tape;
    if (s_rec.tape == tape) {
        finish_take();
    }
    all_off(tape / TILES_DECK_ROWS);
    free_notes_of(tape);
    if (deleted) {
        s_tape[tape] = s_bin;
        s_used = (uint16_t)(s_used + s_bin.notes);
        for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
            if (s_note[i].tape == BIN) {
                s_note[i].tape = tape;
            }
        }
        s_bin_of = TILES_DECK_NONE;
        loop_changed(tape);
        touched(tape);
        return true;
    }
    for (uint16_t i = 0; i < s_rec.undo_count; i++) {
        const tiles_deck_note_t n = s_rec.undo[i];
        (void)add_note(tape, n.step, n.offset, n.pitch, n.velocity, n.length, NULL);
    }
    s_tape[tape].pages_on = s_rec.undo_pages;
    loop_changed(tape);
    s_rec.undo_valid = false;
    touched(tape);
    return true;
}

/* ---- Saving ---- */

uint8_t tiles_deck_dirty(void) {
    return s_dirty;
}

void tiles_deck_saved(uint8_t track) {
    s_dirty &= (uint8_t)~(1u << track);
}

uint16_t tiles_deck_pack(uint8_t track, uint8_t *out, uint16_t cap, bool *truncated) {
    *truncated = false;
    if (track >= TILES_DECK_TRACKS || cap < TILES_DECK_PACK_HEADER) {
        return 0u;
    }
    uint8_t *p = out;
    for (uint8_t row = 0; row < TILES_DECK_ROWS; row++) {
        const tiles_deck_tape_t *t = &s_tape[tiles_deck_tape_of(track, row)];
        *p++ = t->pages_on;
        *p++ = t->layout;
        *p++ = t->brush_count;
        *p++ = t->brush_velocity;
        memcpy(p, t->brush, TILES_DECK_BRUSH);
        p += TILES_DECK_BRUSH;
    }
    uint8_t *count_at = p;
    p += 2;
    uint16_t count = 0;
    for (uint16_t i = 0; i < TILES_DECK_NOTES; i++) {
        const tiles_deck_note_t *n = &s_note[i];
        if (n->tape == TILES_DECK_NONE || n->tape / TILES_DECK_ROWS != track || n->held) {
            continue;
        }
        if ((uint16_t)(p - out) + TILES_DECK_PACK_NOTE > cap) {
            *truncated = true;
            break;
        }
        uint64_t v = (uint64_t)(n->tape % TILES_DECK_ROWS) | (uint64_t)(n->step & 0x7Fu) << 3 |
                     (uint64_t)(((n->offset >> 3) + 3) & 7) << 10 | (uint64_t)(n->offset & 7) << 37 |
                     (uint64_t)(n->pitch & 0x7Fu) << 13 |
                     (uint64_t)(n->velocity & 0x7Fu) << 20 | (uint64_t)(n->length < 1023u ? n->length : 1023u) << 27;
        for (uint8_t b = 0; b < TILES_DECK_PACK_NOTE; b++) {
            *p++ = (uint8_t)(v >> (8u * b));
        }
        count++;
    }
    count_at[0] = (uint8_t)count;
    count_at[1] = (uint8_t)(count >> 8);
    return (uint16_t)(p - out);
}

bool tiles_deck_unpack(uint8_t track, const uint8_t *in, uint16_t len) {
    if (track >= TILES_DECK_TRACKS || len < TILES_DECK_PACK_HEADER) {
        return false;
    }
    for (uint8_t row = 0; row < TILES_DECK_ROWS; row++) {
        tiles_deck_clear_tape(tiles_deck_tape_of(track, row));
    }
    s_dirty &= (uint8_t)~(1u << track); /* emptied to load, not changed: nothing to save over the flash */
    uint16_t count = (uint16_t)(in[TILES_DECK_ROWS * 8u] | in[TILES_DECK_ROWS * 8u + 1u] << 8);
    if (TILES_DECK_PACK_HEADER + (uint32_t)count * TILES_DECK_PACK_NOTE > len || count > tiles_deck_notes_free()) {
        return false;
    }
    for (uint8_t row = 0; row < TILES_DECK_ROWS; row++) {
        const uint8_t *h = &in[row * 8u];
        tiles_deck_tape_t *t = &s_tape[tiles_deck_tape_of(track, row)];
        t->pages_on = h[0];
        t->layout = h[1];
        t->brush_count = h[2] <= TILES_DECK_BRUSH ? h[2] : TILES_DECK_BRUSH;
        t->brush_velocity = h[3];
        memcpy(t->brush, &h[4], TILES_DECK_BRUSH);
    }
    const uint8_t *p = &in[TILES_DECK_PACK_HEADER];
    for (uint16_t k = 0; k < count; k++, p += TILES_DECK_PACK_NOTE) {
        uint64_t v = 0;
        for (uint8_t b = 0; b < TILES_DECK_PACK_NOTE; b++) {
            v |= (uint64_t)p[b] << (8u * b);
        }
        uint8_t row = (uint8_t)(v & 7u);
        (void)add_note(tiles_deck_tape_of(track, row), (uint8_t)((v >> 3) & 0x7Fu), (int8_t)(((int)((v >> 10) & 7u) - 3) * 8 + (int)((v >> 37) & 7u)),
                       (uint8_t)((v >> 13) & 0x7Fu), (uint8_t)((v >> 20) & 0x7Fu), (uint16_t)((v >> 27) & 0x3FFu), NULL);
    }
    s_dirty &= (uint8_t)~(1u << track);
    return true;
}
