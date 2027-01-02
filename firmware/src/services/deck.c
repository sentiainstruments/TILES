#include "deck.h"

#include "board_layout.h"
#include "board_pins.h"
#include "buttons.h"
#include "controls.h"
#include "shift_light.h"
#include "deck_core.h"
#include "drum_kit.h"
#include "drum_pattern.h"
#include "drum_strike.h"
#include "expression.h"
#include "flash_staging.h"
#include "kv_store.h"
#include "storage_flash.h"
#include "hall.h"
#include "haptics.h"
#include "lighting.h"
#include "midi_channels.h"
#include "midi_out.h"
#include "note_map.h"
#include "pixel_font.h"
#include "sample_slot.h"
#include "sound_menu.h"
#include "touch.h"
#include "usb_audio.h"

#include "pico/time.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROWS 4u
#define COLS 6u
/* A press past half travel counts, as in the menus. */
#define PRESS_DEPTH 450.0f
#define OPEN_MS 500u
#define DELETE_MS 2000u
#define PAGE_HOLD_MS 2000u
/* A step with notes held this long opens its picker (first guess). */
#define HOLD_STEP_MS 350u
/* In a tape's steps a pad is let go only once it's well up: one press
 * picks a note, and a wavering finger isn't another. */
#define RELEASE_DEPTH 300.0f
/* Pressing the held step this much deeper than it started sets velocity. */
#define VELOCITY_PUSH 120.0f
/* Dim: a tape that holds something; DIM_EMPTY a page that's off. First guesses. */
#define DIM 0.16f

enum {
    SCREEN_HOME = TILES_DECK_SCREEN_HOME,
    SCREEN_STEPS = TILES_DECK_SCREEN_STEPS,
    SCREEN_DRUMS = TILES_DECK_SCREEN_DRUMS,
    SCREEN_MIX = TILES_DECK_SCREEN_MIX,
    SCREEN_CLOCK = TILES_DECK_SCREEN_CLOCK,
};
enum { REC_IDLE = 0, REC_COUNT_IN, REC_WAIT_BAR, REC_ON };

/* Each track its hue; the drums orange; scenes white. First guesses. */
static const float k_track_rgb[TILES_DECK_TRACKS][3] = {
    {1.0f, 0.0f, 0.5f}, {0.0f, 0.45f, 1.0f}, {0.15f, 1.0f, 0.2f}, {1.0f, 0.75f, 0.0f}, {1.0f, 0.3f, 0.0f},
};
static const float k_white[3] = {1.0f, 1.0f, 1.0f};
static const float k_red[3] = {1.0f, 0.0f, 0.0f};
static const float k_page_rgb[3] = {0.55f, 0.55f, 1.0f};
/* The drum track's kits (TILES_DRUMS_*): the sampler the track's orange, the
 * drum machine's first amber, as in the layout menu; none blue, white or
 * red. The mix rose, its drums their own kits'. */
static const float k_kit_rgb[TILES_DRUMS_COUNT][3] = {
    {1.0f, 0.3f, 0.0f},  {1.0f, 0.62f, 0.0f}, {0.45f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.5f},
    {0.0f, 1.0f, 0.85f}, {0.1f, 1.0f, 0.15f}, {0.62f, 1.0f, 0.0f}, {1.0f, 0.4f, 0.65f},
};
static const float *drums_rgb(void) {
    return k_kit_rgb[tiles_usb_audio_drum_instrument()];
}
static const float k_selected_rgb[3] = {0.0f, 0.3f, 1.0f}; /* the selected drum: drum mode's blue */
static const uint8_t k_lane_channel[4] = {TILES_MIDI_CH_SEQ_LANE_0, TILES_MIDI_CH_SEQ_LANE_1,
                                          TILES_MIDI_CH_SEQ_LANE_2, TILES_MIDI_CH_SEQ_LANE_3};
/* A new tape's first note: the key's root, low for track 1, up for 4. */
static const uint8_t k_track_root[4] = {36u, 48u, 60u, 72u};

static uint8_t s_screen;
static uint8_t s_track = 1u, s_row; /* the selected slot */
static uint8_t s_synth_track = 1u;  /* the synth track selected last */
/* The encoder just changed the track: its column stands out this long. */
#define TRACK_TURN_MS 500u /* first guess */
static uint32_t s_track_turned_ms; /* 0: no */
static uint8_t s_row_base;          /* 0 or 4; no control moves it yet: rows 5-8 wait for one */
static uint8_t s_open = TILES_DECK_NONE;
static uint8_t s_page;
/* The drums' page follows what plays, but holds still this long after a
 * page is picked or a step touched. First guess. */
#define PAGE_STAY_MS 4000u
static uint32_t s_page_stay_until;
static uint8_t s_copy_from = TILES_DECK_NONE;
static uint32_t s_flash_until; /* a delete's red */
static uint8_t s_flash_tape = TILES_DECK_NONE;

static bool s_down[TILES_NUM_PADS], s_used[TILES_NUM_PADS];
static uint32_t s_touched; /* a bit a pad, as touch read it last pass */
static uint32_t s_down_ms[TILES_NUM_PADS];
static bool s_minus_was, s_plus_was;
static bool s_shift_minus_was;
static bool s_diamond_was, s_diamond_armed; /* armed: this press asked for the take */

/* The clock as last seen. */
static bool s_running;
static uint32_t s_last_pulse, s_song;
static uint32_t s_beat_ms; /* when the last beat fell, for the breathing */
static uint32_t s_pulse_us; /* when the last pulse did */

/* A take: waiting (count-in, or the next bar), then on. */
static uint8_t s_rec;
static uint8_t s_rec_tape = TILES_DECK_NONE;
static bool s_show_request; /* a take: its track in its layout, please */
static bool s_played; /* a tape, at the last pulse */
static bool s_went_idle; /* the last tape stopped: the clock may stop */
static tiles_deck_song_t s_song_key;

/* A step's note picker (deck.h, "Steps"): the grid is its layout until a
 * note is picked. Pads pressed together are a chord, the step's once the
 * last is let go. */
#define TURN_HEARD_MS 300u /* a turned note sounds this long (first guess) */
static uint8_t s_edit_step = TILES_DECK_NONE;
static uint8_t s_edit_pad; /* the step's own: pressed again, back unchanged */
static float s_edit_depth;
static uint8_t s_pick_notes[TILES_DECK_BRUSH], s_pick_count;
static float s_pick_depth; /* the deepest press among them: the velocity */
static uint8_t s_preview[TILES_NUM_PADS]; /* the note under a pad down in the picker, or NONE */
static bool s_hear = true; /* notes sound as they're picked (setting steps.hear_pitch) */
static uint32_t s_heard;   /* a bit a pad: its note sounds */
static uint8_t s_turned[TILES_DECK_BRUSH], s_turned_count; /* sounding after a turn */
static uint32_t s_turned_until;
static bool s_metronome; /* clicks while the clock runs */
static bool s_ticks;     /* the same, on the pads */
static uint32_t s_tick_due; /* the beat they were last told of */

/* Recording's settings (record.*). A page of 16 steps holds these bars; a
 * beat is the signature's lower number. */
static const struct {
    uint8_t steps, beat;
} k_signature[TILES_DECK_SIGNATURES] = {{16u, 24u}, {12u, 24u}, {10u, 12u}, {12u, 12u}, {14u, 12u}};
static uint8_t s_signature, s_signature_set; /* the song's; the setting's, once nothing plays */
static uint8_t s_count_in = 1u;              /* bars */
static bool s_rec_metronome = true;          /* takes click */
static bool s_take_click;                    /* this one does */
/* Notes hit just before a take begins: its first step's. */
static struct {
    uint8_t note, velocity;
    bool down;
} s_early[8];
static uint8_t s_early_count;
/* Clock's readout: the tempo scrolls by on arriving and once it settles
 * after a turn or a tap; while the encoder turns, the two digits it
 * moves stand still. */
#define READOUT_COL_MS 70u     /* the scroll, a column at a time (first guess) */
#define READOUT_SETTLE_MS 600u /* after the last turn or tap (first guess) */
enum { TURN_NONE = 0, TURN_ENC, TURN_TAP };
static uint8_t s_turn;
static uint32_t s_turn_ms, s_readout_ms; /* s_readout_ms: the scroll's start, 0 none */
/* A signature just picked is spelled out this long. */
#define METER_MS 800u /* first guess */
static uint32_t s_meter_ms; /* 0: no */

/* Each track's level (the engine's track levels; track 4: the drums). */
static float s_mix_level[TILES_DECK_TRACKS] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
static bool s_muted[TILES_DECK_TRACKS]; /* Mix: shift + a column */
static const float k_mix_rgb[3] = {0.58f, 0.67f, 0.98f}; /* periwinkle: what you see, hear or feel */

/* Clock's blocks, each its colour: on top, two pads by two, tap, the click
 * and the ticks (magenta, as Feel's haptics); under them the bar, a pad a
 * beat, four a row (green, as the shift light on the beat), and the
 * count-in, a pad a bar (orange, as the light counting in). */
enum { CLOCK_TAP = 0, CLOCK_CLICK, CLOCK_TICKS, CLOCK_BAR, CLOCK_COUNT_IN };
static const float k_clock_rgb[5][3] = {
    {1.0f, 1.0f, 1.0f}, {0.0f, 0.35f, 1.0f}, {1.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.1f}, {1.0f, 0.45f, 0.0f},
};
static uint8_t clock_block(uint8_t r, uint8_t c) {
    return r < 2u ? (uint8_t)(c / 2u) : c < 4u ? CLOCK_BAR : CLOCK_COUNT_IN;
}
/* The pad's beat in its bar, or bar of the count-in, from 1. */
static uint8_t clock_number(uint8_t r, uint8_t c) {
    return c < 4u ? (uint8_t)((r - 2u) * 4u + c + 1u) : (uint8_t)((r - 2u) * 2u + c - 3u);
}
static uint8_t beats_of(uint8_t signature) {
    return (uint8_t)(k_signature[signature].steps * TILES_DECK_STEP_PULSES / k_signature[signature].beat);
}

static void apply_level(uint8_t track) {
    (void)tiles_usb_audio_set_level(track, s_muted[track] ? 0.0f : s_mix_level[track]);
}

uint8_t tiles_deck_mode_level(uint8_t track) {
    return (uint8_t)(s_mix_level[track] * 100.0f + 0.5f);
}

void tiles_deck_mode_set_level(uint8_t track, uint8_t percent) {
    s_mix_level[track] = (float)(percent > 100u ? 100u : percent) * 0.01f;
    apply_level(track);
}

/* The drum sequencer: when each drum last sounded, for its flash. */
#define DRUM_FLASH_MS 90u
static uint32_t s_drum_ms[TILES_DRUM_VOICES];
static uint32_t s_drums_seen_ms; /* its pads' last pass: shown, with no menu over it */
static bool s_drums_as_steps;    /* opened as a tape's steps: the encoder's next track opens in its own */

/* Live notes held now, for the brush. */
static uint8_t s_live[TILES_DECK_BRUSH], s_live_count;
static bool s_brush_fresh; /* the brush started over with the first note down */

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

static uint8_t selected_tape(void) {
    return tiles_deck_tape_of(s_track, s_row);
}

/* The tape the drum sequencer shows. */
static uint8_t drum_tape(void) {
    return tiles_deck_tape_of(TILES_DECK_DRUMS, s_row);
}

/* When a finger last landed on each drum's pad or played it. */
static uint32_t s_played_ms[TILES_DRUM_VOICES];
#define RESTS_MS 200u

/* A drum sounds: its pad flashes. A finger resting there feels it; one that
 * plays feels its own hits alone, and with none there the pad is still. */
static void drum_sounds(uint8_t drum, uint8_t velocity) {
    uint8_t pad = tiles_drum_pad_for_voice(drum);
    uint32_t now = now_ms();
    s_drum_ms[drum] = now | 1u;
    if (now - s_drums_seen_ms >= DRUM_FLASH_MS || !tiles_touch_is_touched(pad)) {
        return;
    }
    if (now - s_played_ms[drum] >= RESTS_MS) {
        tiles_haptics_trigger_drum(pad, velocity, drum);
    } else {
        tiles_haptics_drum_replayed(pad);
    }
}

/* ---- The tracks' notes ---- */

static void out_on(uint8_t track, uint8_t pitch, uint8_t velocity) {
    if (track == TILES_DECK_DRUMS) {
        if (pitch >= TILES_DRUM_FIRST_NOTE && pitch - TILES_DRUM_FIRST_NOTE < TILES_SAMPLE_SLOT_COUNT) {
            tiles_usb_audio_drum_hit((uint8_t)(pitch - TILES_DRUM_FIRST_NOTE), velocity);
            drum_sounds((uint8_t)(pitch - TILES_DRUM_FIRST_NOTE), velocity);
        }
        tiles_midi_out_parts_begin();
        tiles_midi_out_drums_begin();
        tiles_midi_note_on(TILES_MIDI_CH_DRUMS, pitch, velocity);
        tiles_midi_out_drums_end();
        tiles_midi_out_parts_end();
        return;
    }
    tiles_midi_out_parts_begin();
    tiles_midi_note_on(k_lane_channel[track], pitch, velocity);
    tiles_midi_out_parts_end();
}

static void out_off(uint8_t track, uint8_t pitch) {
    tiles_midi_out_parts_begin();
    if (track == TILES_DECK_DRUMS) {
        tiles_midi_out_drums_begin();
        tiles_midi_note_off(TILES_MIDI_CH_DRUMS, pitch, 0u);
        tiles_midi_out_drums_end();
    } else {
        tiles_midi_note_off(k_lane_channel[track], pitch, 0u);
    }
    tiles_midi_out_parts_end();
}

static const tiles_deck_out_t k_out = {out_on, out_off};

/* ---- Saving: a track a kv_store group, while quiet ---- */

#define PAYLOAD_VERSION 1u
/* Saves wait this long after the last change, and for quiet. */
#define SAVE_AFTER_MS 2000u

static tiles_kv_t s_store[TILES_DECK_TRACKS];
static bool s_storage;
static uint8_t s_dirty_seen;
static uint32_t s_changed_ms, s_saves, s_save_fails;
static bool s_truncated;

void tiles_deck_mode_init(void) {
    tiles_deck_init(&k_out);
    memset(s_preview, TILES_DECK_NONE, sizeof(s_preview));
    s_storage = tiles_storage_deck_region_safe();
    for (uint8_t t = 0; s_storage && t < TILES_DECK_TRACKS; t++) {
        tiles_kv_init(&s_store[t], tiles_storage_deck_ops(t));
        uint8_t *buf = tiles_flash_staging();
        uint16_t len, version;
        if (tiles_kv_read(&s_store[t], buf, TILES_FLASH_STAGING_BYTES, &len, &version) && version == PAYLOAD_VERSION) {
            (void)tiles_deck_unpack(t, buf, len);
        }
    }
}

static bool any_pad_touched(void) {
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        if (tiles_touch_is_touched(pad)) {
            return true;
        }
    }
    return false;
}

void tiles_deck_mode_service(uint32_t now) {
    uint8_t dirty = tiles_deck_dirty();
    if (dirty & (uint8_t)~s_dirty_seen) {
        s_changed_ms = now; /* a new change: wait again (a save clearing a bit doesn't) */
    }
    s_dirty_seen = dirty;
    /* An erase stalls the sound (storage_flash.h): only stopped and silent. */
    if (!s_storage || dirty == 0u || now - s_changed_ms < SAVE_AFTER_MS || tiles_midi_clock_is_running() ||
        !tiles_usb_audio_is_quiet() || tiles_deck_recording() != TILES_DECK_NONE || any_pad_touched()) {
        return;
    }
    uint8_t t = (uint8_t)__builtin_ctz(dirty); /* a track a pass */
    uint8_t *buf = tiles_flash_staging();
    bool cut;
    uint16_t len = tiles_deck_pack(t, buf, TILES_KV_MAX_PAYLOAD, &cut);
    if (tiles_kv_write(&s_store[t], buf, len, PAYLOAD_VERSION) == TILES_KV_OK) {
        tiles_deck_saved(t);
        s_saves++;
        s_truncated |= cut;
    } else {
        s_save_fails++;
        s_changed_ms = now; /* try again after a while */
    }
}

/* A new tape's brush: its track's root in the key (the drums: the kick). */
static void seed_brush(uint8_t tape) {
    if (tiles_deck_tape(tape)->brush_count > 0u) {
        return;
    }
    uint8_t track = tape / TILES_DECK_ROWS;
    uint8_t pitch = track == TILES_DECK_DRUMS
                        ? (uint8_t)TILES_DRUM_FIRST_NOTE
                        : (uint8_t)(k_track_root[track] + (uint8_t)tiles_note_map_get_key_offset() % 12u);
    tiles_deck_set_brush(tape, &pitch, 1u, 100u);
}

static void select_slot(uint8_t track, uint8_t row) {
    s_track = track;
    s_row = row;
    if (track < TILES_DECK_DRUMS) {
        s_synth_track = track;
        tiles_usb_audio_set_live_track(track); /* the layouts play it */
    }
}

/* ---- The clock ---- */

uint32_t tiles_deck_mode_since_beat(uint32_t song) {
    return song % tiles_deck_bar_pulses() % k_signature[s_signature].beat;
}

/* A new signature waits for the tapes or the clock to stop: bars count from
 * the song's top. */
static void follow_signature(void) {
    if (s_signature != s_signature_set && s_rec == REC_IDLE && (!s_running || !tiles_deck_any_playing())) {
        s_signature = s_signature_set;
        tiles_deck_set_page_steps(k_signature[s_signature].steps);
    }
}

static bool clicking(void) {
    return s_rec != REC_IDLE ? s_take_click : s_metronome;
}

static void start_clock_if_stopped(void);

/* The click or the ticks went on: the beat starts if it's stopped. Off, it
 * stops once nothing else is on it. */
static void beat_switched(bool on) {
    if (on) {
        start_clock_if_stopped();
    } else if (!s_metronome && !s_ticks && !tiles_deck_any_playing() && s_rec == REC_IDLE) {
        s_went_idle = true;
    }
}

static void toggle_metronome(void) {
    if (s_rec != REC_IDLE) {
        s_take_click = !s_take_click; /* this take's only */
    } else {
        s_metronome = !s_metronome;
        beat_switched(s_metronome);
    }
}

/* The take begins within half a step. */
static bool take_near(void) {
    uint32_t bar = tiles_deck_bar_pulses(), next = (s_song / bar + 1u) * bar;
    return (s_rec == REC_WAIT_BAR || (s_rec == REC_COUNT_IN && next >= s_count_in * bar)) &&
           next - s_song <= TILES_DECK_STEP_PULSES / 2u;
}

/* What the take's own track plays goes into it. */
static void take_on(uint8_t track, uint8_t note, uint8_t velocity) {
    if (s_rec == REC_IDLE || s_rec_tape / TILES_DECK_ROWS != track) {
        return;
    }
    if (s_rec == REC_ON) {
        tiles_deck_record_note_on(note, velocity);
    } else if (take_near() && s_early_count < sizeof(s_early) / sizeof(s_early[0])) {
        s_early[s_early_count].note = note;
        s_early[s_early_count].velocity = velocity;
        s_early[s_early_count++].down = true;
    }
}

static void take_off(uint8_t note) {
    if (s_rec == REC_ON) {
        tiles_deck_record_note_off(note);
        return;
    }
    for (uint8_t i = 0; i < s_early_count; i++) {
        s_early[i].down = s_early[i].down && s_early[i].note != note;
    }
}

static void take_early_notes(void) {
    for (uint8_t i = 0; i < s_early_count; i++) {
        tiles_deck_record_note_on(s_early[i].note, s_early[i].velocity);
        if (!s_early[i].down) {
            tiles_deck_record_note_off(s_early[i].note);
        }
    }
    s_early_count = 0u;
}

/* The pads under a finger, bit 0 pad 1. */
static uint32_t fingers(void) {
    uint32_t on = 0u;
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        on |= tiles_touch_is_touched(pad) ? 1u << (pad - 1u) : 0u;
    }
    return on;
}

/* The beat on the pads: told TICK_AHEAD_MS before, as the motors take their
 * time; one nobody saw coming (the clock just started) at once. */
#define TICK_AHEAD_MS 60.0f
static void tick_ahead(uint32_t song) {
    s_tick_due = song == 0u ? UINT32_MAX : s_tick_due; /* from the top */
    float pulse_ms = tiles_midi_clock_get_ms_per_beat() / (4.0f * (float)TILES_DECK_STEP_PULSES);
    uint32_t due = song, bar = tiles_deck_bar_pulses();
    float in_ms = 0.0f;
    while (tiles_deck_mode_since_beat(due) != 0u) {
        due++;
        in_ms += pulse_ms;
    }
    if (due != s_tick_due && in_ms <= TICK_AHEAD_MS + 0.5f * pulse_ms) {
        s_tick_due = due;
        tiles_haptics_beat(fingers(), (uint32_t)in_ms, due % bar == 0u);
    }
}

/* A landing finger clicks, unless the beat is being felt. */
static void touch_clicks(void) {
    tiles_haptics_touch_clicks(!(s_ticks && tiles_midi_clock_is_running()));
}

static void toggle_ticks(void) {
    s_ticks = !s_ticks;
    s_tick_due = UINT32_MAX;
    beat_switched(s_ticks);
    touch_clicks();
}

static void pulse(uint32_t song) {
    s_song = song;
    if (s_ticks) {
        tick_ahead(song);
    }
    s_pulse_us = time_us_32();
    uint32_t bar = tiles_deck_bar_pulses();
    bool beat = tiles_deck_mode_since_beat(song) == 0u;
    if (beat) {
        s_beat_ms = now_ms();
    }
    if (song % bar == 0u && (s_rec == REC_WAIT_BAR || (s_rec == REC_COUNT_IN && song >= s_count_in * bar))) {
        if (tiles_deck_record_start(s_rec_tape)) {
            tiles_sound_menu_forget_set(); /* undo is the take's now */
            s_rec = REC_ON;
        } else {
            s_rec = REC_IDLE;
        }
    }
    if (beat && (s_rec == REC_COUNT_IN || clicking())) {
        tiles_usb_audio_click(s_rec == REC_IDLE ? TILES_CLICK_PLAY
                              : s_rec == REC_ON ? TILES_CLICK_RECORD
                                                : TILES_CLICK_COUNT_IN, /* or waiting for the bar */
                              song % bar == 0u);
    }
    tiles_deck_pulse(song);
    if (s_rec == REC_ON && s_early_count > 0u) {
        take_early_notes(); /* after the first pulse: they've sounded already */
    }
    if (s_rec == REC_ON && tiles_deck_recording() == TILES_DECK_NONE) {
        s_rec = REC_IDLE; /* the take closed at its bar */
    }
    /* Stopped since the last pulse, or deleted, copied over or undone. */
    bool plays = tiles_deck_any_playing();
    s_went_idle |= s_played && !plays && s_rec == REC_IDLE;
    s_played = plays;
}

void tiles_deck_mode_advance(tiles_midi_clock_state_t clock) {
    follow_signature();
    touch_clicks();
    if (clock.start_edge) {
        tiles_deck_halt(); /* from the top: heads back, what played starts again */
        s_running = true;
        s_last_pulse = clock.pulse_count;
        s_played = false;
        pulse(0u);
        return;
    }
    if (!clock.running) {
        s_played = false;
        if (s_running) {
            tiles_deck_halt();
            s_running = false;
            if (s_rec != REC_IDLE) {
                s_rec = REC_IDLE;
            }
        }
        s_last_pulse = clock.pulse_count;
        return;
    }
    if (!s_running) { /* a Continue: carry on from the song's place */
        s_running = true;
        s_last_pulse = clock.pulse_count;
        return;
    }
    uint32_t pending = clock.pulse_count - s_last_pulse;
    for (uint32_t k = 0; k < pending; k++) {
        pulse(clock.song_pulse - (pending - 1u - k));
    }
    s_last_pulse = clock.pulse_count;
    float eighth_us = tiles_midi_clock_get_ms_per_beat() * (1000.0f / (24.0f * 8.0f));
    float eighths = (float)(time_us_32() - s_pulse_us) / (eighth_us > 1.0f ? eighth_us : 1.0f);
    tiles_deck_tick(eighths < 7.0f ? (uint8_t)eighths : 7u);
}

static void start_clock_if_stopped(void) {
    if (!tiles_midi_clock_is_running()) {
        (void)tiles_midi_clock_restart();
    }
}

/* ---- Recording keys ---- */

static void open_tape(uint8_t tape);

static void record_key(void) {
    if (s_rec == REC_ON) {
        tiles_deck_record_stop(true); /* the take ends at this bar */
        return;
    }
    if (s_rec != REC_IDLE) {
        s_rec = REC_IDLE; /* not started yet: called off */
        if (!tiles_deck_any_playing()) {
            s_went_idle = true; /* the count-in's clock stops if nothing else needs it */
        }
        return;
    }
    s_rec_tape = s_open != TILES_DECK_NONE ? s_open : selected_tape();
    seed_brush(s_rec_tape);
    uint8_t track = s_rec_tape / TILES_DECK_ROWS;
    select_slot(track, s_rec_tape % TILES_DECK_ROWS);
    if (track == TILES_DECK_DRUMS) {
        open_tape(s_rec_tape);
    }
    s_show_request = true;
    s_take_click = s_rec_metronome || s_metronome;
    s_early_count = 0u;
    if (tiles_midi_clock_is_running()) {
        s_rec = REC_WAIT_BAR;
    } else {
        s_rec = REC_COUNT_IN; /* its bars of clicks, then the take */
        s_song = 0u;
        (void)tiles_midi_clock_restart();
    }
}

static void transpose_held_step(int16_t detents);
static void edit_end(void);

/* After a stop: a take it ended, and the clock if nothing is left on it. */
static void after_stop(void) {
    if (s_rec == REC_ON && tiles_deck_recording() == TILES_DECK_NONE) {
        s_rec = REC_IDLE;
    }
    if (!tiles_deck_any_playing() && s_rec == REC_IDLE) {
        s_went_idle = true;
    }
}

static void song_stop(void) {
    if (s_rec == REC_COUNT_IN || s_rec == REC_WAIT_BAR) {
        s_rec = REC_IDLE; /* not started yet: called off */
    }
    (void)tiles_deck_song_stop();
    after_stop();
    s_song_key = TILES_DECK_SONG_STOP;
}

static void song_play(void) {
    if (tiles_deck_song_play((uint8_t)(s_row_base + s_row % ROWS)) || s_metronome || s_ticks) {
        start_clock_if_stopped();
    }
    s_song_key = TILES_DECK_SONG_PLAY;
}

/* "+" lit while what they stop and play plays, "-" dim while it's stopped,
 * as in Orbits. */
static float transport_led(bool plus, bool plays) {
    return plus ? (plays ? 1.0f : 0.0f) : plays ? 0.0f : 0.35f;
}

/* The tape "-"/"+" stop and play: the one in its steps; NONE on the
 * screens where it's the whole song. */
static uint8_t key_tape(void) {
    return s_screen == SCREEN_STEPS ? s_open : s_screen == SCREEN_DRUMS ? drum_tape() : TILES_DECK_NONE;
}

void tiles_deck_mode_keys(uint32_t now, tiles_deck_keys_t keys) {
    bool shift = tiles_controls_shift();
    bool minus = tiles_button_is_pressed(TILES_MINUS_BUTTON_ID);
    bool plus = tiles_button_is_pressed(TILES_PLUS_BUTTON_ID);
    bool diamond = tiles_button_is_pressed(TILES_DIAMOND_BUTTON_ID);
    bool other = tiles_button_is_pressed(TILES_TRIANGLE_BUTTON_ID) || tiles_button_is_pressed(TILES_SQUARE_BUTTON_ID);
    /* Shift + diamond: record; shift + "-": undo. */
    if (shift && diamond && !other && !s_diamond_was) {
        tiles_controls_shift_used();
        s_diamond_armed = s_rec == REC_IDLE;
        record_key();
    }
    /* Triangle or square joins: another combo (games, debug), no take. */
    if (s_diamond_armed && diamond && other && (s_rec == REC_COUNT_IN || s_rec == REC_WAIT_BAR)) {
        record_key();
    }
    s_diamond_armed = s_diamond_armed && diamond;
    s_diamond_was = diamond;
    if (shift && minus && !s_shift_minus_was) {
        tiles_controls_shift_used();
        /* The last of a set of sounds, a take, a tape deleted or copied over. */
        if (!tiles_sound_menu_undo_set(now)) {
            (void)tiles_deck_undo();
        }
    }
    if (tiles_controls_take_metronome()) {
        toggle_metronome();
    }

    s_shift_minus_was = shift && minus;
    if (keys != TILES_DECK_KEYS_OFF && !shift) {
        /* "-" stops now and keeps the place, "+" plays from it (playing: over
         * from the top). */
        uint8_t tape = keys == TILES_DECK_KEYS_SONG ? TILES_DECK_NONE : key_tape();
        if (minus && !s_minus_was) {
            if (tape == TILES_DECK_NONE) {
                song_stop();
            } else {
                tiles_deck_stop_now(tape);
                after_stop();
            }
        }
        if (plus && !s_plus_was) {
            if (tape == TILES_DECK_NONE) {
                song_play();
            } else if (tiles_deck_play_soon(tape)) {
                start_clock_if_stopped();
            }
        }
    }
    s_minus_was = minus;
    s_plus_was = plus;
}

bool tiles_deck_mode_owns_keys(void) {
    return tiles_controls_shift();
}

tiles_deck_song_t tiles_deck_mode_take_song_key(void) {
    tiles_deck_song_t k = s_song_key;
    s_song_key = TILES_DECK_SONG_NONE;
    return k;
}

bool tiles_deck_mode_take_idle(void) {
    bool r = s_went_idle;
    s_went_idle = false;
    return r;
}

bool tiles_deck_mode_playing(void) {
    return tiles_deck_any_playing() || s_rec != REC_IDLE;
}

bool tiles_deck_mode_take_show_request(void) {
    bool r = s_show_request;
    s_show_request = false;
    return r;
}

bool tiles_deck_mode_recording(bool *blink) {
    *blink = s_rec == REC_COUNT_IN || s_rec == REC_WAIT_BAR;
    return s_rec != REC_IDLE;
}

uint8_t tiles_deck_mode_track(void) {
    return s_track;
}

uint8_t tiles_deck_mode_synth_track(void) {
    return s_synth_track;
}

/* ---- Live notes: the brush and the take ---- */

void tiles_deck_mode_live_note(bool on, uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    if (s_track == TILES_DECK_DRUMS) {
        return; /* the drum track takes the drum sequencer's pads only */
    }
    /* Only what the take's own track plays goes into it. */
    bool take = s_rec == REC_ON && s_rec_tape / TILES_DECK_ROWS == s_track;
    uint8_t tape = take ? s_rec_tape : selected_tape();
    if (on) {
        if (s_live_count == 0u) {
            s_brush_fresh = true;
        }
        if (s_live_count < TILES_DECK_BRUSH) {
            s_live[s_live_count++] = note;
        }
        if (s_brush_fresh) { /* the chord held so far is the brush */
            tiles_deck_set_brush(tape, s_live, s_live_count, velocity);
        }
        take_on(s_track, note, velocity);
    } else {
        for (uint8_t i = 0; i < s_live_count; i++) {
            if (s_live[i] == note) {
                s_live[i] = s_live[--s_live_count];
                s_brush_fresh = false; /* a note lifted: the brush is the chord as it was */
                break;
            }
        }
        take_off(note);
    }
}

void tiles_deck_mode_world_note(bool on, uint8_t track, uint8_t note, uint8_t velocity) {
    if (on) {
        take_on(track, note, velocity);
    } else if (s_rec_tape / TILES_DECK_ROWS == track) {
        take_off(note);
    }
}

/* ---- Pads ---- */

/* A finger already down does nothing on the screen that comes up. */
static void ignore_held_pads(void) {
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        bool t = tiles_touch_is_touched((uint8_t)(i + 1u));
        s_down[i] = t;
        s_used[i] = t;
        s_touched = t ? s_touched | (1u << i) : s_touched & ~(1u << i);
    }
    for (uint8_t d = 0; d < TILES_DRUM_VOICES; d++) {
        tiles_drum_strike_ignore(d);
    }
}

void tiles_deck_mode_enter(void) {
    ignore_held_pads();
    s_minus_was = tiles_button_is_pressed(TILES_MINUS_BUTTON_ID);
    s_plus_was = tiles_button_is_pressed(TILES_PLUS_BUTTON_ID);
}

void tiles_deck_mode_leave(void) {
    s_copy_from = TILES_DECK_NONE;
    if (s_edit_step != TILES_DECK_NONE) {
        edit_end();
    }
}

/* A tape's steps: a synth track's, or the drum sequencer. */
static void open_tape(uint8_t tape) {
    bool drums = tape / TILES_DECK_ROWS == TILES_DECK_DRUMS;
    seed_brush(tape);
    s_open = drums ? TILES_DECK_NONE : tape;
    s_screen = drums ? SCREEN_DRUMS : SCREEN_STEPS;
    s_drums_as_steps = drums;
    s_page_stay_until = now_ms();
    ignore_held_pads();
    uint8_t head = tiles_deck_head_step(tape / TILES_DECK_ROWS);
    s_page = head != TILES_DECK_NONE && tiles_deck_playing(tape / TILES_DECK_ROWS) == tape % TILES_DECK_ROWS
                 ? head / TILES_DECK_PAGE_STEPS
                 : 0u;
}

static void home_press(uint8_t r, uint8_t c, uint8_t i, uint32_t now, bool shift) {
    if (c < TILES_DECK_TRACKS) {
        uint8_t tape = tiles_deck_tape_of(c, (uint8_t)(s_row_base + r));
        select_slot(c, (uint8_t)(s_row_base + r));
        if (s_copy_from != TILES_DECK_NONE) { /* armed by a shifted tap: the next tape pressed */
            bool over = tiles_deck_tape_exists(tape);
            if (s_copy_from != tape && tiles_deck_copy_tape(s_copy_from, tape)) {
                if (over) {
                    tiles_sound_menu_forget_set(); /* undo is the tape's now */
                }
                s_flash_tape = tape;
                s_flash_until = now + 300u;
            }
            s_copy_from = TILES_DECK_NONE;
            s_used[i] = true;
        }
    }
}

static void home_hold(uint8_t r, uint8_t c, uint8_t i, uint32_t held, uint32_t now, bool shift) {
    if (c >= TILES_DECK_TRACKS) {
        return;
    }
    uint8_t tape = tiles_deck_tape_of(c, (uint8_t)(s_row_base + r));
    if (shift && held >= DELETE_MS) {
        tiles_controls_shift_used();
        if (tiles_deck_tape_exists(tape)) {
            tiles_sound_menu_forget_set(); /* undo is the tape's now */
        }
        tiles_deck_delete_tape(tape);
        s_flash_tape = tape;
        s_flash_until = now + 600u;
        s_copy_from = TILES_DECK_NONE;
        s_used[i] = true;
    } else if (!shift && held >= OPEN_MS) {
        open_tape(tape);
        s_used[i] = true;
    }
}

static void home_tap(uint8_t r, uint8_t c, bool shift) {
    uint8_t row = (uint8_t)(s_row_base + r);
    if (c == COLS - 1u) {
        if (!shift) {
            tiles_deck_launch_scene(row);
            start_clock_if_stopped();
        }
        return;
    }
    uint8_t tape = tiles_deck_tape_of(c, row);
    if (shift) {
        tiles_controls_shift_used();
        s_copy_from = tiles_deck_tape_exists(tape) ? tape : TILES_DECK_NONE; /* then another pad: copy */
        return;
    }
    tiles_deck_launch(tape);
    if (tiles_deck_queued(c) == row) {
        start_clock_if_stopped();
    }
}

static uint8_t velocity_of(float depth) {
    float v = tiles_expression_apply_curve(TILES_CURVE_VELOCITY, (depth - PRESS_DEPTH) / (900.0f - PRESS_DEPTH));
    return (uint8_t)(40.0f + 87.0f * v);
}

static void turned_off(void) {
    for (uint8_t k = 0; k < s_turned_count; k++) {
        out_off(s_open / TILES_DECK_ROWS, s_turned[k]);
    }
    s_turned_count = 0u;
}

/* The step's notes, sounding for a moment. */
static void hear_step(void) {
    turned_off();
    uint8_t vel = 100u;
    uint8_t count = s_hear ? tiles_deck_step_notes(s_open, s_edit_step, s_turned, TILES_DECK_BRUSH, &vel) : 0u;
    for (uint8_t k = 0; k < count; k++) {
        out_on(s_open / TILES_DECK_ROWS, s_turned[k], vel);
    }
    s_turned_count = count;
    s_turned_until = now_ms() + TURN_HEARD_MS;
}

static void pad_off(uint8_t i) {
    if (s_heard & (1u << i)) {
        out_off(s_open / TILES_DECK_ROWS, s_preview[i]);
        s_heard &= ~(1u << i);
    }
    s_preview[i] = TILES_DECK_NONE;
}

static void edit_start(uint8_t step, uint8_t pad_index, float depth) {
    s_edit_step = step;
    s_edit_pad = pad_index;
    s_edit_depth = depth;
    s_used[pad_index] = true;
    hear_step(); /* the notes it has */
}

/* A pad pressed in the picker: its note is picked (up to 4). */
static void edit_press(uint8_t pad, float depth) {
    uint8_t note = tiles_note_map_get_note(pad), i = (uint8_t)(pad - 1u);
    turned_off();
    s_preview[i] = note;
    if (s_hear) {
        out_on(s_open / TILES_DECK_ROWS, note, velocity_of(depth));
        s_heard |= 1u << i;
    }
    bool have = false;
    for (uint8_t k = 0; k < s_pick_count; k++) {
        have |= s_pick_notes[k] == note; /* the same note on two pads */
    }
    if (!have && s_pick_count < TILES_DECK_BRUSH) {
        s_pick_notes[s_pick_count++] = note;
    }
    s_pick_depth = depth > s_pick_depth ? depth : s_pick_depth;
    tiles_haptics_trigger_touch_pulse(pad);
}

static void edit_end(void) {
    turned_off();
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        pad_off(i);
    }
    s_pick_count = 0u;
    s_pick_depth = 0.0f;
    s_edit_step = TILES_DECK_NONE;
}

/* A pad let go in the picker; the last one sets the step. */
static void edit_release(uint8_t i) {
    if (s_preview[i] == TILES_DECK_NONE) {
        return;
    }
    pad_off(i);
    for (uint8_t k = 0; k < TILES_NUM_PADS; k++) {
        if (s_preview[k] != TILES_DECK_NONE) {
            return; /* the chord isn't let go yet */
        }
    }
    uint8_t vel = velocity_of(s_pick_depth);
    (void)tiles_deck_set_step(s_open, s_edit_step, s_pick_notes, s_pick_count, vel);
    tiles_deck_set_brush(s_open, s_pick_notes, s_pick_count, vel);
    edit_end();
}

/* The encoder in the picker: the step's notes up or down the scale. */
static void transpose_held_step(int16_t detents) {
    uint8_t notes[TILES_DECK_BRUSH], vel = 100;
    uint8_t count = tiles_deck_step_notes(s_open, s_edit_step, notes, TILES_DECK_BRUSH, &vel);
    if (count == 0u) {
        return;
    }
    int8_t dir = detents > 0 ? 1 : -1;
    for (int16_t d = 0; d != detents; d = (int16_t)(d + dir)) {
        for (uint8_t k = 0; k < count; k++) {
            int16_t n = notes[k];
            for (uint8_t guard = 0; guard < 12u; guard++) {
                n = (int16_t)(n + dir);
                if (n < 0 || n > 127 || tiles_note_map_quantize_to_scale((uint8_t)n) == (uint8_t)n) {
                    break;
                }
            }
            notes[k] = (uint8_t)(n < 0 ? 0 : n > 127 ? 127 : n);
        }
    }
    (void)tiles_deck_set_step(s_open, s_edit_step, notes, count, vel);
    tiles_deck_set_brush(s_open, notes, count, vel);
    hear_step();
}

/* The step under a pad of columns 1-4, or NONE past the signature's bar. */
static uint8_t step_at(uint8_t r, uint8_t c) {
    uint8_t k = (uint8_t)(r * 4u + c);
    return c < 4u && k < tiles_deck_page_steps() ? (uint8_t)(s_page * TILES_DECK_PAGE_STEPS + k) : TILES_DECK_NONE;
}

static void steps_press(uint8_t r, uint8_t c, uint8_t i, uint8_t pad, float depth) {
    if (s_edit_step == TILES_DECK_NONE) {
        uint8_t step = step_at(r, c);
        if (step != TILES_DECK_NONE && s_open != TILES_DECK_NONE && !tiles_deck_step_on(s_open, step)) {
            edit_start(step, i, depth); /* empty: straight to its picker */
        }
        return;
    }
    s_used[i] = true;
    if (i == s_edit_pad) {
        edit_end(); /* the step again: back, its notes as they were */
    } else {
        edit_press(pad, depth);
    }
}

static void steps_hold(uint8_t r, uint8_t c, uint8_t i, uint32_t held, float depth) {
    uint8_t step = step_at(r, c);
    if (step != TILES_DECK_NONE && held >= HOLD_STEP_MS && s_open != TILES_DECK_NONE &&
        s_edit_step == TILES_DECK_NONE) {
        edit_start(step, i, depth);
        return;
    }
    if (c >= 4u && held >= PAGE_HOLD_MS && s_open != TILES_DECK_NONE) {
        uint8_t page = (uint8_t)(r * 2u + (c - 4u));
        tiles_deck_set_page(s_open, page, !((tiles_deck_tape(s_open)->pages_on >> page) & 1u));
        s_used[i] = true;
    }
}

static void steps_tap(uint8_t r, uint8_t c) {
    if (c >= 4u) {
        s_page = (uint8_t)(r * 2u + (c - 4u));
    } else if (s_open != TILES_DECK_NONE && step_at(r, c) != TILES_DECK_NONE) {
        (void)tiles_deck_set_step(s_open, step_at(r, c), NULL, 0u, 0u); /* off */
    }
}

/* A drum played live, into the take if one is on. */
static void drum_hit(uint8_t drum, uint8_t pad, uint8_t velocity) {
    uint8_t note = (uint8_t)(TILES_DRUM_FIRST_NOTE + drum);
    s_played_ms[drum] = now_ms();
    out_on(TILES_DECK_DRUMS, note, velocity);
    out_off(TILES_DECK_DRUMS, note);
    tiles_deck_set_brush(drum_tape(), &note, 1u, velocity);
    take_on(TILES_DECK_DRUMS, note, velocity);
    take_off(note);
    tiles_haptics_trigger_drum(pad, velocity, drum);
}

/* The drum sequencer's pads. s_down: a drum has hit and its key isn't back
 * up, or the finger is a page's (s_used: that page's hold is spent). */
static uint8_t s_page_pad = TILES_DECK_NONE;
/* A drum's last hit while the finger is still on it (0: none): the steps
 * put in meanwhile, and the drum's from then on, are that strong. */
static uint8_t s_held_hit[TILES_DRUM_VOICES];
static void drums_input(uint32_t now, bool shift) {
    s_drums_seen_ms = now;
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        uint8_t i = (uint8_t)(pad - 1u), drum, local;
        bool t = tiles_touch_is_touched(pad), was = (s_touched >> i) & 1u;
        s_touched = t ? s_touched | (1u << i) : s_touched & ~(1u << i);
        if (!t && s_page_pad == i) {
            s_page_pad = TILES_DECK_NONE;
        }
        if (tiles_drum_step_for_pad(pad, &local)) {
            if (t && !was && !shift && local < tiles_deck_page_steps()) {
                uint8_t sel = tiles_drum_kit_selected(), hit = s_held_hit[sel];
                uint8_t note = (uint8_t)(TILES_DRUM_FIRST_NOTE + sel), step = (uint8_t)(s_page * TILES_DECK_PAGE_STEPS + local);
                if (hit != 0u) {
                    tiles_drum_kit_set_step_velocity(sel, hit);
                }
                /* With a hit held, a step that's on takes its strength; at it already, or without, it goes. */
                if (hit == 0u || !tiles_deck_set_pitch_velocity(drum_tape(), step, note, hit)) {
                    (void)tiles_deck_toggle_pitch(drum_tape(), step, note, tiles_drum_kit_step_velocity(sel));
                }
                s_page_stay_until = now + PAGE_STAY_MS;
                tiles_haptics_trigger_touch_pulse(pad);
            }
            s_down[i] = t;
            continue;
        }
        if (!tiles_drum_voice_for_pad(pad, &drum)) {
            continue;
        }
        if (!t) {
            s_held_hit[drum] = 0u;
            tiles_haptics_drum_over(pad);
        }
        uint8_t page = (uint8_t)(i / COLS * 2u + (i % COLS - 4u));
        if (t && !was) {
            s_down_ms[i] = now;
            s_played_ms[drum] = now_ms();
            s_used[i] = false;
            tiles_haptics_trigger_touch_pulse(pad);
            if (shift) {
                tiles_controls_shift_used();
                s_page = page;
                s_page_stay_until = now + PAGE_STAY_MS;
                s_page_pad = i;
                tiles_drum_strike_ignore(drum);
            } else {
                tiles_drum_kit_select(drum); /* a touch selects, before any hit */
            }
        } else if (s_page_pad == i) {
            if (!s_used[i] && now - s_down_ms[i] >= PAGE_HOLD_MS) {
                tiles_deck_set_page(drum_tape(), page, !((tiles_deck_tape(drum_tape())->pages_on >> page) & 1u));
                s_used[i] = true;
            }
        }
        float peak;
        if (tiles_drum_strike_feed(drum, t, (float)tiles_hall_get_depth(pad), tiles_hall_get_sample(pad).sample_time_ms,
                                   now, tiles_expression_drum_full_depth(), &peak)) {
            uint8_t velocity = tiles_expression_drum_velocity(peak);
            tiles_drum_strike_sent(drum, velocity);
            s_held_hit[drum] = velocity;
            drum_hit(drum, pad, velocity);
        }
        s_down[i] = t && tiles_drum_strike_is_down(drum);
    }
}

/* Mix: a pad sets its column's level, four steps by row (the top full);
 * shift + a column mutes it. */
static void mix_press(uint8_t r, uint8_t c, bool shift) {
    if (c >= TILES_DECK_TRACKS) {
        return;
    }
    if (shift) {
        tiles_controls_shift_used();
        s_muted[c] = !s_muted[c];
    } else {
        s_mix_level[c] = (float)(ROWS - r) / (float)ROWS;
        s_muted[c] = false;
    }
    if (c != s_track) {
        select_slot(c, s_row);
    }
    apply_level(c);
}

/* Clock: taps set the tempo; the click and the ticks on or off; the bar's
 * last beat picks its signature; the count-in's bars, the lit one again for
 * none. */
static void clock_press(uint8_t r, uint8_t c, uint32_t now) {
    uint8_t block = clock_block(r, c);
    s_readout_ms = s_meter_ms = 0u; /* what it does shows at once */
    if (block == CLOCK_TAP) {
        (void)tiles_midi_clock_register_tap(now);
        s_turn = TURN_TAP;
        s_turn_ms = now;
    } else if (block == CLOCK_CLICK) {
        toggle_metronome();
    } else if (block == CLOCK_TICKS) {
        toggle_ticks();
    } else if (block == CLOCK_COUNT_IN) {
        uint8_t bars = clock_number(r, c);
        tiles_deck_mode_set_count_in(bars == s_count_in ? 0u : bars);
    } else {
        for (uint8_t s = 0; s < TILES_DECK_SIGNATURES; s++) {
            if (beats_of(s) == clock_number(r, c)) {
                tiles_deck_mode_set_signature(s);
                s_meter_ms = now | 1u;
            }
        }
    }
}

void tiles_deck_mode_handle_input(uint32_t now) {
    bool shift = tiles_controls_shift();
    if (s_turned_count > 0u && (int32_t)(now - s_turned_until) >= 0) {
        turned_off();
    }
    if (s_screen == SCREEN_DRUMS) {
        drums_input(now, shift);
        return;
    }
    for (uint8_t r = 0; r < ROWS && s_screen != SCREEN_DRUMS; r++) { /* a held tape may open the drums' */
        for (uint8_t c = 0; c < COLS && s_screen != SCREEN_DRUMS; c++) {
            uint8_t pad = board_pad_for_row_col((uint8_t)(r + 1u), (uint8_t)(c + 1u));
            uint8_t i = (uint8_t)(pad - 1u);
            bool touched = tiles_touch_is_touched(pad);
            s_touched = touched ? s_touched | (1u << i) : s_touched & ~(1u << i);
            float depth = touched ? (float)tiles_hall_get_depth(pad) : 0.0f;
            bool down = depth >= (s_down[i] && s_screen == SCREEN_STEPS ? RELEASE_DEPTH : PRESS_DEPTH);
            if (down && !s_down[i]) {
                s_down[i] = true;
                s_used[i] = false;
                s_down_ms[i] = now;
                if (s_screen == SCREEN_HOME) {
                    home_press(r, c, i, now, shift);
                } else if (s_screen == SCREEN_STEPS) {
                    steps_press(r, c, i, pad, depth);
                } else if (s_screen == SCREEN_MIX) {
                    mix_press(r, c, shift);
                    s_used[i] = true;
                } else if (s_screen == SCREEN_CLOCK) {
                    clock_press(r, c, now);
                    s_used[i] = true;
                }
            } else if (down && !s_used[i]) {
                uint32_t held = now - s_down_ms[i];
                if (s_screen == SCREEN_HOME) {
                    home_hold(r, c, i, held, now, shift);
                } else if (s_screen == SCREEN_STEPS) {
                    steps_hold(r, c, i, held, depth);
                }
            } else if (down && s_edit_step != TILES_DECK_NONE && s_preview[i] != TILES_DECK_NONE) {
                s_pick_depth = depth > s_pick_depth ? depth : s_pick_depth;
            } else if (down && s_edit_step != TILES_DECK_NONE && i == s_edit_pad && depth > s_edit_depth + VELOCITY_PUSH) {
                tiles_deck_set_step_velocity(s_open, s_edit_step, velocity_of(depth - VELOCITY_PUSH));
            } else if (!down && s_down[i]) {
                s_down[i] = false;
                if (s_edit_step != TILES_DECK_NONE && i != s_edit_pad) {
                    edit_release(i); /* the step's own pad lets go: the picker stays */
                }
                if (!s_used[i]) {
                    if (s_screen == SCREEN_HOME) {
                        home_tap(r, c, shift);
                    } else if (s_screen == SCREEN_STEPS) {
                        steps_tap(r, c);
                    }
                }
            }
        }
    }
}

/* Back to the Deck's home (the mode menu's Deck pick). */
static void go_home(void) {
    if (s_edit_step != TILES_DECK_NONE) {
        edit_end();
    }
    s_screen = SCREEN_HOME;
    s_open = TILES_DECK_NONE;
}

/* ---- Lights ---- */

static float breathe(uint32_t now) {
    uint32_t since = now - s_beat_ms;
    float x = since < 500u ? 1.0f - (float)since / 500.0f : 0.0f;
    return 0.7f + 0.3f * x;
}

static void set_px(float frame[][3], uint8_t r, uint8_t c, const float *rgb, float level) {
    float *px = frame[board_pad_for_row_col((uint8_t)(r + 1u), (uint8_t)(c + 1u)) - 1u];
    px[0] = rgb[0] * level;
    px[1] = rgb[1] * level;
    px[2] = rgb[2] * level;
}

/* The encoder just changed the track. */
static bool track_turned(uint32_t now) {
    if (s_track_turned_ms != 0u && now - s_track_turned_ms >= TRACK_TURN_MS) {
        s_track_turned_ms = 0u;
    }
    return s_track_turned_ms != 0u;
}
#define TURNED_AWAY 0.25f /* the other columns meanwhile */

static void render_home(float frame[][3], uint32_t now) {
    bool blink = (now / 150u) % 2u == 0u, turned = track_turned(now);
    for (uint8_t r = 0; r < ROWS; r++) {
        uint8_t row = (uint8_t)(s_row_base + r);
        bool row_plays = false;
        for (uint8_t c = 0; c < TILES_DECK_TRACKS; c++) {
            uint8_t tape = tiles_deck_tape_of(c, row);
            bool playing = tiles_deck_playing(c) == row, queued = tiles_deck_queued(c) == row;
            bool stopping = playing && tiles_deck_queued(c) == TILES_DECK_STOP;
            row_plays |= playing;
            const float *rgb = k_track_rgb[c];
            float level = 0.0f;
            if (s_flash_tape == tape && (int32_t)(s_flash_until - now) > 0) {
                rgb = blink ? k_red : k_white;
                level = 1.0f;
            } else if (tiles_deck_recording() == tape || (s_rec != REC_IDLE && s_rec_tape == tape)) {
                rgb = k_red;
                level = s_rec == REC_ON ? 1.0f : (blink ? 1.0f : 0.2f);
            } else if (queued || stopping) {
                level = blink ? 1.0f : DIM;
            } else if (playing) {
                level = breathe(now);
            } else if (tiles_deck_tape_exists(tape)) {
                level = DIM;
            }
            if (s_copy_from == tape) {
                rgb = k_white;
                level = blink ? 1.0f : 0.3f;
            }
            set_px(frame, r, c, rgb, turned && c != s_track ? level * TURNED_AWAY : level);
            if (c == s_track && row == s_row) {
                /* the selected slot: a white touch over it, more over a bright
                 * one, and all white as the encoder lands on it */
                float white = turned ? 0.8f : level < 0.5f ? 0.12f : 0.35f;
                float *px = frame[board_pad_for_row_col((uint8_t)(r + 1u), (uint8_t)(c + 1u)) - 1u];
                for (uint8_t k = 0; k < 3u; k++) {
                    px[k] = px[k] + white < 1.0f ? px[k] + white : 1.0f;
                }
            }
        }
        set_px(frame, r, COLS - 1u, k_white, row_plays ? 0.6f : 0.12f);
    }
}

/* A step's picker: melodic's grid, lit as melodic lights it (the colour
 * scheme, the roots, the gaps); the step's notes a softer white than pads
 * held down. */
static void render_edit(float frame[][3]) {
    uint8_t notes[TILES_DECK_BRUSH], vel = 100u;
    uint8_t count = tiles_deck_step_notes(s_open, s_edit_step, notes, TILES_DECK_BRUSH, &vel);
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        uint8_t r = (uint8_t)((pad - 1u) / COLS), c = (uint8_t)((pad - 1u) % COLS);
        uint8_t note = tiles_note_map_get_note(pad);
        if (pad - 1u == s_edit_pad) {
            set_px(frame, r, c, k_white, 0.3f + 0.7f * (float)vel / 127.0f);
            continue;
        }
        bool in_step = false;
        for (uint8_t k = 0; k < count; k++) {
            in_step |= notes[k] == note;
        }
        if (s_preview[pad - 1u] != TILES_DECK_NONE) {
            set_px(frame, r, c, k_white, 1.0f);
        } else if (in_step) {
            set_px(frame, r, c, k_white, 0.45f);
        } else {
            tiles_lighting_melodic_rest_rgb(pad, frame[pad - 1u]);
        }
    }
}

/* A tape's 8 pages on columns 5-6: the one shown, those that play, and the
 * one the head is on, pulsing. */
static void render_pages(float frame[][3], uint8_t pages_on, uint8_t head, uint32_t now) {
    for (uint8_t page = 0; page < TILES_DECK_PAGES; page++) {
        float level = page == s_page ? 1.0f : (pages_on >> page) & 1u ? 0.3f : 0.04f;
        if (head != TILES_DECK_NONE && head / TILES_DECK_PAGE_STEPS == page && page != s_page) {
            level = 0.45f * breathe(now);
        }
        set_px(frame, page / 2u, (uint8_t)(4u + page % 2u), k_page_rgb, level);
    }
}

static void render_steps(float frame[][3], uint32_t now) {
    if (s_open == TILES_DECK_NONE) {
        return;
    }
    if (s_edit_step != TILES_DECK_NONE) {
        render_edit(frame);
        return;
    }
    uint8_t track = s_open / TILES_DECK_ROWS;
    const tiles_deck_tape_t *t = tiles_deck_tape(s_open);
    bool page_on = (t->pages_on >> s_page) & 1u;
    bool mine = tiles_deck_playing(track) == s_open % TILES_DECK_ROWS;
    uint8_t head = mine ? tiles_deck_head_step(track) : TILES_DECK_NONE;
    uint8_t kept = mine ? TILES_DECK_NONE : tiles_deck_paused_step(s_open); /* where play picks up */
    for (uint8_t r = 0; r < ROWS; r++) {
        for (uint8_t c = 0; c < 4u; c++) {
            uint8_t step = step_at(r, c);
            if (step == TILES_DECK_NONE) {
                continue; /* past the bar: dark */
            }
            bool on = tiles_deck_step_on(s_open, step);
            float level = on ? (page_on ? 1.0f : 0.25f) : 0.0f;
            level = step == head ? 0.5f : step == kept ? 0.2f : level;
            set_px(frame, r, c, step == head || step == kept ? k_white : k_track_rgb[track], level);
        }
    }
    render_pages(frame, t->pages_on, head, now);
}

/* The drum sequencer: the selected drum's steps (the head blue on one that
 * sounds), an empty one a faint glow; the drums in amber (orange beside a kit
 * near it; in the mix, each its own kit's colour) so the two sides read
 * apart, brighter with steps on the tape, the selected one blue (held, the
 * encoder tunes it), white as they sound. */
static void render_drums(float frame[][3], uint32_t now, bool shift) {
    const tiles_deck_tape_t *t = tiles_deck_tape(drum_tape());
    bool mine = tiles_deck_playing(TILES_DECK_DRUMS) == s_row;
    uint8_t head = mine ? tiles_deck_head_step(TILES_DECK_DRUMS) : TILES_DECK_NONE;
    uint8_t place = mine ? head : tiles_deck_paused_step(drum_tape()); /* where it is, or picks up */
    if (head != TILES_DECK_NONE &&
        ((int32_t)(now - s_page_stay_until) >= 0 || tiles_deck_recording() == drum_tape())) {
        s_page = head / TILES_DECK_PAGE_STEPS;
    }
    uint16_t steps[TILES_DRUM_VOICES];
    uint8_t used = tiles_deck_page_pitches(drum_tape(), s_page, TILES_DRUM_FIRST_NOTE, steps);
    bool page_on = (t->pages_on >> s_page) & 1u;
    uint8_t selected = tiles_drum_kit_selected(), kit = tiles_usb_audio_drum_instrument();
    for (uint8_t k = 0; k < tiles_deck_page_steps(); k++) {
        bool on = (steps[selected] >> k) & 1u, here = place == s_page * TILES_DECK_PAGE_STEPS + k;
        const float *rgb = !here ? drums_rgb() : on ? k_selected_rgb : k_white;
        float level = here ? (on ? 1.0f : mine ? 0.5f : 0.2f) : on ? (page_on ? 1.0f : 0.25f) : 0.05f;
        set_px(frame, k / 4u, k % 4u, rgb, level);
    }
    if (shift) {
        render_pages(frame, t->pages_on, head, now);
        return;
    }
    bool near_amber = kit == TILES_DRUMS_MACHINE || kit == TILES_DRUMS_MACHINE + TILES_DRUM_KIT_HARD;
    const float *side = k_kit_rgb[near_amber ? TILES_DRUMS_SAMPLER : TILES_DRUMS_MACHINE];
    for (uint8_t d = 0; d < TILES_DRUM_VOICES; d++) {
        uint8_t i = (uint8_t)(tiles_drum_pad_for_voice(d) - 1u);
        bool lit = s_down[i] || (s_drum_ms[d] != 0u && now - s_drum_ms[d] < DRUM_FLASH_MS);
        const float *own = kit == TILES_DRUMS_MIX ? k_kit_rgb[tiles_drum_kit_mix(d)] : side;
        const float *rgb = lit ? k_white : d == selected ? k_selected_rgb : own;
        set_px(frame, i / COLS, i % COLS, rgb, lit ? 0.8f : d == selected ? 1.0f : (used >> d) & 1u ? 0.4f : 0.12f);
    }
}

/* Mix: each column its level as a bar from the bottom (the selected one
 * brighter), muted ones a dim red. */
static void render_mix(float frame[][3], uint32_t now) {
    bool turned = track_turned(now);
    for (uint8_t c = 0; c < TILES_DECK_TRACKS; c++) {
        float level = s_mix_level[c];
        for (uint8_t r = 0; r < ROWS; r++) {
            float top = (float)(ROWS - r) / (float)ROWS, bottom = top - 1.0f / (float)ROWS;
            float fill = level >= top ? 1.0f : level > bottom ? (level - bottom) * (float)ROWS : 0.0f;
            if (s_muted[c]) {
                set_px(frame, r, c, k_red, fill > 0.0f ? 0.18f : 0.0f);
            } else {
                float k = c == s_track ? 1.0f : turned ? TURNED_AWAY : 0.45f;
                set_px(frame, r, c, k_track_rgb[c], fill * k);
            }
        }
    }
}

static void draw_glyph(float frame[][3], const tiles_glyph_t *g, int32_t x, const float *rgb) {
    for (uint8_t i = 0; i < g->width; i++) {
        int32_t c = x + (int32_t)i;
        for (uint8_t r = 0; c >= 0 && c < (int32_t)COLS && r < ROWS; r++) {
            if ((g->cols[i] >> r) & 1u) {
                set_px(frame, r, (uint8_t)c, rgb, 1.0f);
            }
        }
    }
}

/* The tempo in tenths, as shown. */
static uint32_t tempo_tenths(void) {
    return (uint32_t)(600000.0f / tiles_midi_clock_get_ms_per_beat() + 0.5f);
}

/* The tempo ("128", "128.5") from the right edge leftwards; false once by. */
static bool draw_readout(float frame[][3], uint32_t since) {
    uint32_t t = tempo_tenths();
    const tiles_glyph_t *g[6];
    uint8_t n = 0;
    uint32_t whole = t / 10u;
    for (uint32_t div = 100u; div >= 1u; div /= 10u) {
        if (whole >= div || div == 1u) {
            g[n++] = tiles_pixel_font_digit((uint8_t)(whole / div % 10u));
        }
    }
    if (t % 10u != 0u) {
        g[n++] = &TILES_GLYPH_DOT;
        g[n++] = tiles_pixel_font_digit((uint8_t)(t % 10u));
    }
    int32_t x = (int32_t)COLS - (int32_t)(since / READOUT_COL_MS);
    int32_t width = 0;
    for (uint8_t i = 0; i < n; i++) {
        draw_glyph(frame, g[i], x + width, k_mix_rgb);
        width += (int32_t)g[i]->width + 1;
    }
    return x + width > 0;
}

/* While the encoder turns: the tempo's tens and units (white). */
static void draw_turned(float frame[][3]) {
    uint32_t t = tempo_tenths();
    draw_glyph(frame, tiles_pixel_font_digit((uint8_t)(t / 100u % 10u)), 0, k_mix_rgb);
    draw_glyph(frame, tiles_pixel_font_digit((uint8_t)(t / 10u % 10u)), 3, k_white);
}

/* Since a stamp, which may be a little ahead of this pass's `now`. */
static uint32_t since_stamp(uint32_t now, uint32_t stamp) {
    return (int32_t)(now - stamp) > 0 ? now - stamp : 0u;
}

/* Clock: the tempo's readout when due, or the signature just picked; else
 * its blocks (k_clock_rgb): what's on bright and flashing with the beat, the
 * beat of the bar it's at the brightest, a signature still waiting for the
 * tapes to stop blinking. */
static void render_clock(float frame[][3], uint32_t now) {
    if (s_turn != TURN_NONE && since_stamp(now, s_turn_ms) >= READOUT_SETTLE_MS) {
        s_turn = TURN_NONE;
        s_readout_ms = now | 1u;
    }
    if (s_turn == TURN_ENC) {
        draw_turned(frame);
        return;
    }
    if (s_readout_ms != 0u) {
        if (draw_readout(frame, since_stamp(now, s_readout_ms))) {
            return;
        }
        s_readout_ms = 0u;
    }
    uint8_t beats = beats_of(s_signature_set);
    if (s_meter_ms != 0u && since_stamp(now, s_meter_ms) < METER_MS) {
        draw_glyph(frame, tiles_pixel_font_digit(beats), 0, k_clock_rgb[CLOCK_BAR]);
        draw_glyph(frame, tiles_pixel_font_digit((uint8_t)(96u / k_signature[s_signature_set].beat)), 3, k_white);
        return;
    }
    s_meter_ms = 0u;
    uint32_t beat = s_song % tiles_deck_bar_pulses() / k_signature[s_signature].beat; /* from 0 */
    uint32_t since = s_running ? since_stamp(now, s_beat_ms) : UINT32_MAX;
    float pulse = since < 120u ? (1.0f - (float)since / 120.0f) * (beat == 0u ? 1.0f : 0.5f) : 0.0f;
    uint32_t tapped = s_turn == TURN_TAP ? since_stamp(now, s_turn_ms) : UINT32_MAX;
    float tap = tapped < 120u ? 1.0f - (float)tapped / 120.0f : 0.0f;
    bool waits = s_signature != s_signature_set;
    for (uint8_t r = 0; r < ROWS; r++) {
        for (uint8_t c = 0; c < COLS; c++) {
            uint8_t block = clock_block(r, c);
            float level = DIM;
            if (block == CLOCK_TAP) {
                level = 0.35f + 0.65f * (tap > pulse ? tap : pulse);
            } else if (block == CLOCK_CLICK || block == CLOCK_TICKS) {
                level = (block == CLOCK_CLICK ? clicking() : s_ticks) ? 0.7f + 0.3f * pulse : DIM;
            } else if (block == CLOCK_COUNT_IN) {
                level = clock_number(r, c) <= s_count_in ? 0.7f : DIM;
            } else {
                uint8_t n = clock_number(r, c);
                bool here = s_running && !waits && n == beat + 1u;
                level = n > 7u    ? 0.0f
                        : n > beats ? 0.5f * DIM
                        : waits   ? ((now / 200u) % 2u ? 0.7f : DIM)
                        : here    ? 1.0f
                                  : 0.35f;
            }
            set_px(frame, r, c, k_clock_rgb[block], level);
        }
    }
}

void tiles_deck_mode_render(uint32_t now) {
    float frame[TILES_NUM_PADS][3];
    memset(frame, 0, sizeof(frame));
    if (s_screen == SCREEN_HOME) {
        render_home(frame, now);
    } else if (s_screen == SCREEN_STEPS) {
        render_steps(frame, now);
    } else if (s_screen == SCREEN_MIX) {
        render_mix(frame, now);
    } else if (s_screen == SCREEN_CLOCK) {
        render_clock(frame, now);
    } else {
        render_drums(frame, now, tiles_controls_shift());
    }
    tiles_lighting_set_standby_frame(frame, 6u);
    bool blink_wait;
    bool rec = tiles_deck_mode_recording(&blink_wait);
    const float *u = rec                                                ? k_red
                     : s_screen == SCREEN_HOME                            ? k_white
                     : s_screen == SCREEN_MIX || s_screen == SCREEN_CLOCK ? k_mix_rgb
                     : s_open != TILES_DECK_NONE                          ? k_track_rgb[s_open / TILES_DECK_ROWS]
                                                                          : drums_rgb();
    float level = rec && blink_wait ? ((now / 200u) % 2u ? 1.0f : 0.1f) : s_screen == SCREEN_HOME && !rec ? 0.3f : 1.0f;
    for (uint8_t a = 0; a < TILES_NUM_UNDERGLOW_ANCHORS; a++) {
        tiles_lighting_set_standby_underglow_rgb(a, u[0] * level, u[1] * level, u[2] * level);
    }
    /* "-"/"+" for what they stop and play here; the other keys dark. */
    uint8_t tape = key_tape();
    bool plays = tape == TILES_DECK_NONE ? tiles_deck_any_playing()
                                         : tiles_deck_playing(tape / TILES_DECK_ROWS) == tape % TILES_DECK_ROWS;
    tiles_buttons_set_standby_led(TILES_PLUS_BUTTON_ID, transport_led(true, plays));
    tiles_buttons_set_standby_led(TILES_MINUS_BUTTON_ID, transport_led(false, plays));
    tiles_buttons_set_standby_led(TILES_TRIANGLE_BUTTON_ID, 0.0f);
    tiles_buttons_set_standby_led(TILES_DIAMOND_BUTTON_ID, 0.0f);
}

void tiles_deck_mode_home(void) {
    go_home();
}

void tiles_deck_mode_show(uint8_t screen) {
    if (s_edit_step != TILES_DECK_NONE) {
        edit_end();
    }
    if (screen == SCREEN_STEPS) {
        if (s_open == TILES_DECK_NONE) {
            open_tape(selected_tape());
        }
        return;
    }
    if (screen == SCREEN_DRUMS) {
        if (s_screen != SCREEN_DRUMS) {
            open_tape(drum_tape());
        }
        s_drums_as_steps = false;
        return;
    }
    if (screen != s_screen) {
        ignore_held_pads();
    }
    s_screen = screen <= SCREEN_CLOCK ? screen : SCREEN_HOME;
    if (screen == SCREEN_CLOCK) {
        s_turn = TURN_NONE;
        s_readout_ms = now_ms() | 1u; /* arriving: the tempo goes by once */
    }
    s_open = TILES_DECK_NONE;
}

uint8_t tiles_deck_mode_screen(void) {
    return s_screen;
}

void tiles_deck_mode_select_track(uint8_t track) {
    if (s_edit_step != TILES_DECK_NONE) {
        edit_end();
    }
    select_slot((uint8_t)(track % TILES_DECK_TRACKS), s_row);
    if (s_screen == SCREEN_STEPS || (s_screen == SCREEN_DRUMS && s_drums_as_steps)) {
        open_tape(selected_tape());
    } else {
        s_open = TILES_DECK_NONE; /* the last track's tape isn't this one's to record into */
    }
    s_track_turned_ms = now_ms() | 1u;
}

void tiles_deck_mode_track_rgb(uint8_t track, float rgb[3]) {
    memcpy(rgb, k_track_rgb[track < TILES_DECK_TRACKS ? track : TILES_DECK_DRUMS], sizeof(k_track_rgb[0]));
}

void tiles_deck_mode_selected_drum_rgb(float rgb[3]) {
    memcpy(rgb, k_selected_rgb, sizeof(k_selected_rgb));
}

void tiles_deck_mode_drums_rgb(uint8_t instrument, float rgb[3]) {
    memcpy(rgb, k_kit_rgb[instrument < TILES_DRUMS_COUNT ? instrument : 0u], sizeof(k_kit_rgb[0]));
}

float tiles_deck_mode_song_key_led(bool plus) {
    return transport_led(plus, tiles_deck_any_playing());
}

bool tiles_deck_mode_drum_held(void) {
    for (uint8_t d = 0; s_screen == SCREEN_DRUMS && d < TILES_DRUM_VOICES; d++) {
        if (tiles_touch_is_touched(tiles_drum_pad_for_voice(d))) {
            return true;
        }
    }
    return false;
}

void tiles_deck_mode_screen_rgb(uint8_t screen, float rgb[3]) {
    const float *c = screen == SCREEN_HOME                            ? k_white
                     : screen == SCREEN_MIX || screen == SCREEN_CLOCK ? k_mix_rgb
                                                                      : drums_rgb();
    rgb[0] = c[0];
    rgb[1] = c[1];
    rgb[2] = c[2];
}

bool tiles_deck_mode_step_held(void) {
    return s_edit_step != TILES_DECK_NONE;
}

void tiles_deck_mode_turn_step(int16_t detents) {
    transpose_held_step(detents);
}

void tiles_deck_mode_set_hear_pitch(bool on) {
    s_hear = on;
}

bool tiles_deck_mode_hears_pitch(void) {
    return s_hear;
}

void tiles_deck_mode_clock_turned(void) {
    s_turn = TURN_ENC;
    s_turn_ms = now_ms();
    s_readout_ms = 0u;
}

void tiles_deck_mode_toggle_metronome(void) {
    toggle_metronome();
}

void tiles_deck_mode_set_count_in(uint8_t bars) {
    s_count_in = bars < TILES_DECK_COUNT_IN_MAX ? bars : TILES_DECK_COUNT_IN_MAX;
}

uint8_t tiles_deck_mode_count_in(void) {
    return s_count_in;
}

void tiles_deck_mode_set_signature(uint8_t signature) {
    s_signature_set = signature < TILES_DECK_SIGNATURES ? signature : 0u;
    follow_signature();
}

uint8_t tiles_deck_mode_signature(void) {
    return s_signature_set;
}

void tiles_deck_mode_set_record_metronome(bool on) {
    s_rec_metronome = on;
}

void tiles_deck_mode_set_quantize(uint8_t percent) {
    tiles_deck_set_quantize(percent);
}

uint8_t tiles_deck_mode_quantize(void) {
    return tiles_deck_quantize();
}

bool tiles_deck_mode_record_metronome(void) {
    return s_rec_metronome;
}

bool tiles_deck_mode_test(const char *what, char *const args[3], char *out, uint32_t size) {
    int a = args[0] != NULL ? atoi(args[0]) : 0, b = args[1] != NULL ? atoi(args[1]) : 0;
    int c = args[2] != NULL ? atoi(args[2]) : 0;
    if (strcmp(what, "STEP") == 0 && a >= 1 && a <= (int)TILES_DECK_TRACKS && b >= 1 && b <= (int)TILES_DECK_ROWS &&
        c >= 1 && c <= (int)TILES_DECK_STEPS) {
        uint8_t tape = tiles_deck_tape_of((uint8_t)(a - 1), (uint8_t)(b - 1));
        seed_brush(tape);
        bool ok = tiles_deck_toggle_step(tape, (uint8_t)(c - 1));
        snprintf(out, size, ok ? "OK %s" : "ERR full", tiles_deck_step_on(tape, (uint8_t)(c - 1)) ? "on" : "off");
        return true;
    }
    if (strcmp(what, "PLAY") == 0 && a >= 1 && a <= (int)TILES_DECK_TRACKS && b >= 1 && b <= (int)TILES_DECK_ROWS) {
        select_slot((uint8_t)(a - 1), (uint8_t)(b - 1));
        tiles_deck_launch(tiles_deck_tape_of((uint8_t)(a - 1), (uint8_t)(b - 1)));
        start_clock_if_stopped();
        snprintf(out, size, "OK");
        return true;
    }
    if (strcmp(what, "CLEAR") == 0 && a >= 1 && a <= (int)TILES_DECK_TRACKS && b >= 1 && b <= (int)TILES_DECK_ROWS) {
        tiles_deck_delete_tape(tiles_deck_tape_of((uint8_t)(a - 1), (uint8_t)(b - 1)));
        snprintf(out, size, "OK");
        return true;
    }
    if (strcmp(what, "LEVEL") == 0 && a >= 1 && a <= (int)TILES_DECK_TRACKS && b >= 0 && b <= 100) {
        tiles_deck_mode_set_level((uint8_t)(a - 1), (uint8_t)b);
        snprintf(out, size, "OK");
        return true;
    }
    if (strcmp(what, "REC") == 0) {
        if (a >= 1 && a <= (int)TILES_DECK_TRACKS && b >= 1 && b <= (int)TILES_DECK_ROWS) {
            select_slot((uint8_t)(a - 1), (uint8_t)(b - 1));
        }
        record_key();
        snprintf(out, size, "OK");
        return true;
    }
    if (strcmp(what, "NOTE") == 0 && a >= 0 && a <= 127) {
        tiles_deck_mode_live_note(b > 0, 0u, (uint8_t)a, (uint8_t)(b > 0 ? b : 0));
        snprintf(out, size, "OK");
        return true;
    }
    if (strcmp(what, "KIT") == 0) { /* the drum track's kit, by its pad in the sound menu; none: which */
        if (a >= 1 && a <= (int)TILES_DRUMS_COUNT) {
            tiles_drum_kit_use((uint8_t)(a - 1));
        }
        snprintf(out, size, "OK kit=%u", (unsigned)tiles_usb_audio_drum_instrument() + 1u);
        return true;
    }
    if (strcmp(what, "MIX") == 0 && a >= 1 && a <= (int)TILES_DRUM_KIT_DRUMS) { /* a drum's kit in the mix */
        if (b >= 1 && b <= (int)TILES_DRUMS_MIX) {
            tiles_drum_kit_set_mix((uint8_t)(a - 1), (uint8_t)(b - 1));
        }
        snprintf(out, size, "OK kit=%u", (unsigned)tiles_drum_kit_mix((uint8_t)(a - 1)) + 1u);
        return true;
    }
    /* A drum's own effect: DRUMFX <drum><effect>, two digits from 1; 0 the kit's, else 1 + its 200ths. */
    if (strcmp(what, "DRUMFX") == 0 && a >= 11 && a / 10 <= (int)TILES_DRUM_KIT_DRUMS && a % 10 >= 1 &&
        a % 10 <= (int)TILES_DRUM_FX_COUNT) {
        uint8_t drum = (uint8_t)(a / 10 - 1), which = (uint8_t)(a % 10 - 1);
        if (args[1] != NULL && b >= 0 && b <= (int)TILES_DRUM_FX_FULL) {
            tiles_audio_engine_set_drum_fx(drum, which, (uint8_t)b);
        }
        snprintf(out, size, "OK fx=%u", (unsigned)tiles_audio_engine_drum_fx(drum, which));
        return true;
    }
    if (strcmp(what, "STOP") == 0) {
        tiles_deck_stop_all();
        snprintf(out, size, "OK");
        return true;
    }
    if (strcmp(what, "STATE") == 0) {
        int n = snprintf(out, size, "playing");
        for (uint8_t t = 0; t < TILES_DECK_TRACKS && n > 0 && (uint32_t)n < size; t++) {
            uint8_t row = tiles_deck_playing(t), q = tiles_deck_queued(t);
            n += snprintf(out + n, size - (uint32_t)n, " %c", row == TILES_DECK_NONE ? '-' : (char)('1' + row));
            if (q != TILES_DECK_NONE && (uint32_t)n < size) {
                n += snprintf(out + n, size - (uint32_t)n, "%s", q == TILES_DECK_STOP ? ">stop" : ">next");
            }
        }
        if (n > 0 && (uint32_t)n < size) {
            unsigned bpm10 = (unsigned)(600000.0f / tiles_midi_clock_get_ms_per_beat() + 0.5f);
            snprintf(out + n, size - (uint32_t)n,
                     " free=%u rec=%u step=%u saves=%lu fails=%lu dirty=%02x%s rows=%u page=%u screen=%u bpm=%u.%u"
                     " metronome=%u shift=%u light=%06lx levels=%u,%u,%u,%u,%u",
                     (unsigned)tiles_deck_notes_free(), (unsigned)s_rec, (unsigned)tiles_deck_head_step(s_track),
                     (unsigned long)s_saves, (unsigned long)s_save_fails, (unsigned)tiles_deck_dirty(),
                     s_truncated ? " truncated" : "", (unsigned)s_row_base + 1u, (unsigned)s_page + 1u,
                     (unsigned)s_screen, bpm10 / 10u, bpm10 % 10u,
                     clicking() ? 1u : 0u, tiles_controls_shift() ? 1u : 0u,
                     (unsigned long)tiles_shift_light_rgb(), tiles_deck_mode_level(0u), tiles_deck_mode_level(1u),
                     tiles_deck_mode_level(2u), tiles_deck_mode_level(3u), tiles_deck_mode_level(4u));
        }
        return true;
    }
    if (strcmp(what, "HITS") == 0) { /* a live drum hit, HITS 1 the last: what was read, what it became */
        tiles_drum_strike_log_t l;
        if (args[0] == NULL || !tiles_drum_strike_log((uint8_t)(atoi(args[0]) - 1), &l)) {
            snprintf(out, size, "OK none");
            return true;
        }
        int n = snprintf(out, size, "OK drum=%u velocity=%u deepest=%u depths=", (unsigned)l.drum + 1u,
                         (unsigned)l.velocity, (unsigned)l.deepest);
        for (uint8_t k = 0; k < l.count && n > 0 && (uint32_t)n < size; k++) {
            n += snprintf(out + n, size - (uint32_t)n, "%s%u", k > 0u ? "," : "", (unsigned)l.depth[k]);
        }
        return true;
    }
    if (strcmp(what, "METRONOME") == 0) { /* the push's double click, without one */
        toggle_metronome();
        snprintf(out, size, "OK %s", clicking() ? "on" : "off");
        return true;
    }
    if (strcmp(what, "TICKS") == 0) { /* as on the Clock screen */
        toggle_ticks();
        snprintf(out, size, "OK %s", s_ticks ? "on" : "off");
        return true;
    }
    return false;
}
