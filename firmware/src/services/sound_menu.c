#include "sound_menu.h"

#include "audio_engine.h"
#include "board_layout.h"
#include "buttons.h"
#include "controls.h"
#include "deck.h"
#include "drum_kit.h"
#include "hall.h"
#include "haptics.h"
#include "lighting.h"
#include "menu_order.h"
#include "midi_channels.h"
#include "presets.h"
#include "touch.h"
#include "usb_audio.h"

#include <string.h>

/* A press past half travel picks, as in the mode menu (op_mode.c); deeper
 * fine-tunes an effect up to the next level at full travel (~900). */
#define PICK_DEPTH 450.0f
#define FULL_DEPTH 900.0f
#define PREVIEW_MS 600u
/* A sound whose wavetable is being built previews once it plays (~0.3 s). */
#define PREVIEW_WAIT_MS 2000u
/* A set's sounds wait for one another's wavetables (one is freed as another
 * switches): given up after this. */
#define SET_WAIT_MS 3000u
/* Turning past sounds, one loads once the encoder rests this long. */
#define TURN_SETTLE_MS 90u /* first guess */
#define FX_SEND_MS 20u
/* A sound that isn't the track's, a level an effect hasn't reached: first
 * guesses. */
#define DIM 0.18f
#define KEY_DIM 0.4f
#define MIXED 0.4f /* the mix's drums */
#define ROWS 4u
#define COLS 6u
#define PAGES (TILES_PRESET_SLOTS / (ROWS * COLS))
/* After a page change the top row shows its number this long. */
#define PAGE_FLASH_MS 500u

/* A sound shows its group's colour and previews on its group's note
 * (presets.h tags) wherever the menu's order puts it (menu_order.h). */

/* An effect a column; its amount as a meter from the bottom row (off) up. */
static const uint8_t k_fx_param[COLS] = {TILES_FX_TRACK_REVERB, TILES_FX_TRACK_DELAY, TILES_FX_TRACK_CHORUS,
                                         TILES_FX_TRACK_DRIVE,  TILES_FX_TRACK_CRUSH, TILES_FX_TRACK_PUMP};
static const float k_fx_rgb[COLS][3] = {
    {0.2f, 0.4f, 1.0f}, /* reverb */
    {0.0f, 0.8f, 0.8f}, /* delay */
    {0.6f, 0.3f, 1.0f}, /* chorus */
    {1.0f, 0.35f, 0.0f}, /* drive */
    {0.7f, 1.0f, 0.0f}, /* crush */
    {1.0f, 0.0f, 0.6f}, /* pump */
};

#define TRACKS 5u
#define DRUMS TILES_AUDIO_TRACK_DRUMS
#define NO_DRUM TILES_SOUND_MENU_NO_DRUM
/* A drum's menu: what it takes from the kit, against its own. First guess. */
#define FROM_KIT 0.3f
/* The mix's drums: this row's and the next's first four pads. */
#define MIX_ROW 2u
#define MIX_COLS 4u

/* A lane's channel plays its track (audio_engine.h). */
static const uint8_t k_track_channel[4] = {TILES_MIDI_CH_SEQ_LANE_0, TILES_MIDI_CH_SEQ_LANE_1,
                                           TILES_MIDI_CH_SEQ_LANE_2, TILES_MIDI_CH_SEQ_LANE_3};

static bool s_open, s_effects;
static uint8_t s_track;
static uint8_t s_page;
static uint32_t s_page_flash_until;
static bool s_page_flash;
static int16_t s_patch_at[ROWS][COLS]; /* -1: none */
static uint8_t s_tag_at[ROWS][COLS];
static uint8_t s_patch;                /* the track's, as picked here */
static bool s_turned;                  /* s_patch turned to, not loading yet */
static uint32_t s_turned_ms;
static float s_fx[COLS];               /* the track's amounts, as set here */
static uint32_t s_fx_sent_ms[COLS];
static bool s_fx_off[COLS];            /* its off pad is pressed */
static uint8_t s_drum = NO_DRUM;       /* whose effects show; none: the track's */
static uint8_t s_mix_held = NO_DRUM;   /* the mix's drum under a finger */
static bool s_prev_touched[ROWS * COLS];
static bool s_picked[ROWS * COLS]; /* this touch has picked already */
static uint8_t s_fx_pad[COLS];     /* the pad setting a drum's effect; 0: none */
static bool s_confirming, s_confirmed; /* the track's own sound pressed; and let go */
static bool s_minus_was, s_plus_was;
/* Previews, a bit a track: the picked sound's, or a set's four at once. */
static uint8_t s_preview_note[4], s_preview_slot[4];
static uint8_t s_preview_on, s_preview_wait;
static uint32_t s_preview_until;
static int16_t s_set_slot[4] = {-1, -1, -1, -1}; /* a set's sound still to load on each track */
static uint32_t s_set_until;
/* What the last set replaced, for undo; a bit a track in s_before_of. */
static uint8_t s_before_of, s_before_slot[4];
static float s_before_fx[4][TILES_FX_TRACK_PARAMS];
static uint8_t s_fx_back; /* a bit a track: its effects go back once its sound plays */

static void preview_off(void) {
    s_preview_wait = 0u;
    for (uint8_t t = 0; t < 4u; t++) {
        if ((s_preview_on >> t) & 1u) {
            tiles_usb_audio_midi((uint8_t)(0x80u | k_track_channel[t]), s_preview_note[t], 0u);
        }
    }
    s_preview_on = 0u;
}

/* Track t previews slot's note once it plays it. */
static void preview_when_ready(uint8_t t, uint8_t slot) {
    char name[TILES_PRESET_NAME_MAX + 1u];
    s_preview_note[t] = tiles_tag_preview_note(tiles_preset_name(slot, name));
    s_preview_slot[t] = slot;
    s_preview_wait |= (uint8_t)(1u << t);
}

static void load_turned(uint32_t now_ms, bool leaving);

/* The page's sounds, by the menu's order (menu_order.h). */
static bool load_page(uint8_t page) {
    bool any = false;
    const uint8_t *order = tiles_menu_order_sounds();
    for (uint32_t r = 0; r < ROWS; r++) {
        for (uint32_t c = 0; c < COLS; c++) {
            char name[TILES_PRESET_NAME_MAX + 1u] = "";
            uint8_t slot = order[page * ROWS * COLS + r * COLS + c];
            s_tag_at[r][c] = slot != TILES_MENU_ORDER_EMPTY ? tiles_preset_name(slot, name) : TILES_TAG_NONE;
            s_patch_at[r][c] = name[0] != '\0' ? (int16_t)slot : -1;
            any |= name[0] != '\0';
        }
    }
    return any;
}

/* The track's sound, its effects, and the page its sound is on. */
static void load_track(void) {
    for (uint32_t c = 0; c < COLS; c++) {
        s_fx[c] = tiles_audio_engine_fx(s_track, k_fx_param[c]);
        s_fx_sent_ms[c] = 0u;
        s_fx_off[c] = false;
    }
    s_turned = false;
    if (s_track == DRUMS) {
        return;
    }
    s_patch = tiles_audio_engine_patch(s_track);
    uint8_t at = s_patch < TILES_PRESET_SLOTS ? tiles_menu_order_sound_position(s_patch) : TILES_MENU_ORDER_EMPTY;
    s_page = at != TILES_MENU_ORDER_EMPTY ? (uint8_t)(at / (ROWS * COLS)) : 0u;
    (void)load_page(s_page);
}

/* The next page holding a sound that way (wrapping); stays if none. */
static void step_page(bool forward, uint32_t now_ms) {
    for (uint32_t i = 1; i < PAGES; i++) {
        uint8_t page = (uint8_t)((s_page + (forward ? i : PAGES - i)) % PAGES);
        if (load_page(page)) {
            s_page = page;
            s_page_flash = true;
            s_page_flash_until = now_ms + PAGE_FLASH_MS;
            return;
        }
    }
    (void)load_page(s_page);
}

void tiles_sound_menu_resync(void) {
    for (uint8_t i = 0; i < ROWS * COLS; i++) {
        s_prev_touched[i] = tiles_touch_is_touched((uint8_t)(i + 1u));
        s_picked[i] = s_prev_touched[i]; /* a finger already down picks nothing */
    }
    s_minus_was = tiles_button_is_pressed(1u);
    s_plus_was = tiles_button_is_pressed(2u);
    s_confirming = s_confirmed = false;
    s_mix_held = NO_DRUM;
    memset(s_fx_pad, 0, sizeof(s_fx_pad));
}

bool tiles_sound_menu_take_confirm(void) {
    bool confirmed = s_confirmed;
    s_confirmed = false;
    return confirmed;
}

void tiles_sound_menu_open(bool effects, uint8_t track) {
    preview_off();
    s_open = true;
    s_effects = effects;
    s_track = (uint8_t)(track % TRACKS);
    s_page_flash = false;
    s_drum = NO_DRUM;
    load_track();
    tiles_sound_menu_resync();
}

void tiles_sound_menu_set_drum(uint8_t drum) {
    if (s_open && s_effects && s_track == DRUMS && drum < TILES_DRUM_KIT_DRUMS) {
        s_drum = drum;
    }
}

uint8_t tiles_sound_menu_held_drum(void) {
    return s_open && !s_effects ? s_mix_held : NO_DRUM;
}

void tiles_sound_menu_close(void) {
    if (s_open) {
        load_turned(0u, true); /* the sound showing, though the turn hadn't settled */
    }
    preview_off();
    s_open = false;
}

void tiles_sound_menu_set_track(uint8_t track) {
    if (s_open && track % TRACKS != s_track) {
        load_turned(0u, true);
        preview_off();
        s_track = (uint8_t)(track % TRACKS);
        s_page_flash = false;
        s_confirming = false;
        s_drum = s_mix_held = NO_DRUM;
        load_track();
    }
}

void tiles_sound_menu_rgb(bool effects, float rgb[3]) {
    const float *c = effects ? k_fx_rgb[0] : tiles_tag_rgb(s_tag_at[0][0]);
    rgb[0] = c[0];
    rgb[1] = c[1];
    rgb[2] = c[2];
}

bool tiles_sound_menu_is_open(void) {
    return s_open;
}

bool tiles_sound_menu_is_effects(void) {
    return s_open && s_effects;
}

/* This track's sound is the hand's: a set still loading, or undone, leaves
 * it be. */
static void own_track(void) {
    preview_off();
    s_set_slot[s_track] = -1;
    s_before_of &= (uint8_t)~(1u << s_track);
    s_fx_back &= (uint8_t)~(1u << s_track);
}

static void pick_sound(uint32_t row, uint32_t col, uint32_t now_ms) {
    int16_t p = s_patch_at[row][col];
    if (p < 0) {
        return;
    }
    if ((uint8_t)p == s_patch) {
        s_confirming = true;
        return;
    }
    own_track();
    s_turned = false;
    if ((uint8_t)p != s_patch) {
        if (!tiles_usb_audio_set_patch(s_track, (uint8_t)p, false)) {
            return; /* no room for its wavetable: the track keeps its sound */
        }
        s_patch = (uint8_t)p;
    }
    preview_when_ready(s_track, (uint8_t)p);
    s_preview_until = now_ms + PREVIEW_WAIT_MS;
}

/* The mix's drum on a pad, while the mix plays; NO_DRUM: none. */
static uint8_t mix_drum_at(uint32_t row, uint32_t col) {
    return s_track == DRUMS && !s_effects && row >= MIX_ROW && col < MIX_COLS &&
                   tiles_usb_audio_drum_instrument() == TILES_DRUMS_MIX
               ? (uint8_t)((row - MIX_ROW) * MIX_COLS + col)
               : NO_DRUM;
}

/* The drum track's kits, a pad each from pad 1 on, heard on its first drum;
 * with a drum of the mix held, where that one comes from. */
static void pick_kit(uint32_t kit) {
    if (kit >= TILES_DRUMS_COUNT) {
        return;
    }
    if (s_mix_held != NO_DRUM) {
        if (kit < TILES_DRUMS_MIX) {
            tiles_drum_kit_set_mix(s_mix_held, (uint8_t)kit);
            tiles_usb_audio_drum_hit(s_mix_held, 100u);
        }
        return;
    }
    if (kit == tiles_usb_audio_drum_instrument()) {
        s_confirming = true;
        return;
    }
    tiles_drum_kit_use((uint8_t)kit);
    tiles_usb_audio_drum_hit(0u, 100u);
}

void tiles_sound_menu_turn(int16_t detents, uint32_t now_ms) {
    if (!s_open || s_effects || detents == 0) {
        return;
    }
    if (s_track == DRUMS) {
        int32_t kit = (tiles_usb_audio_drum_instrument() + detents) % (int32_t)TILES_DRUMS_COUNT; /* round, as the sounds */
        kit += kit < 0 ? (int32_t)TILES_DRUMS_COUNT : 0;
        if (kit != tiles_usb_audio_drum_instrument()) {
            pick_kit((uint32_t)kit);
        }
        return;
    }
    const uint8_t *order = tiles_menu_order_sounds();
    uint8_t at = s_patch < TILES_PRESET_SLOTS ? tiles_menu_order_sound_position(s_patch) : TILES_MENU_ORDER_EMPTY;
    uint32_t pos = at != TILES_MENU_ORDER_EMPTY ? at : s_page * ROWS * COLS;
    for (int16_t left = (int16_t)(detents > 0 ? detents : -detents); left > 0; left--) {
        for (uint32_t i = 0; i < TILES_PRESET_SLOTS; i++) { /* over the empty ones, round from the last to the first */
            pos = (pos + (detents > 0 ? 1u : TILES_PRESET_SLOTS - 1u)) % TILES_PRESET_SLOTS;
            char name[TILES_PRESET_NAME_MAX + 1u] = "";
            if (order[pos] != TILES_MENU_ORDER_EMPTY && (tiles_preset_name(order[pos], name), name[0] != '\0')) {
                break;
            }
        }
    }
    if (order[pos] == TILES_MENU_ORDER_EMPTY || order[pos] == s_patch) {
        return;
    }
    own_track();
    s_patch = order[pos];
    s_turned = true;
    s_turned_ms = now_ms;
    s_page = (uint8_t)(pos / (ROWS * COLS));
    s_page_flash = false; /* its number would hide the sound's pad */
    (void)load_page(s_page);
}

/* Shift + a pad of the first four columns: a factory set (page by page,
 * a column a set) on the four tracks, previewed together. */
static void pick_set(uint32_t col, uint32_t now_ms) {
    if (col >= 4u || s_page * 4u + col >= TILES_FACTORY_SETS) {
        return;
    }
    preview_off();
    for (uint8_t t = 0; t < 4u; t++) {
        if (((s_before_of >> t) & 1u) == 0u) { /* else it plays the last set's */
            s_before_slot[t] = tiles_audio_engine_patch(t);
            for (uint8_t p = 0; p < TILES_FX_TRACK_PARAMS; p++) {
                s_before_fx[t][p] = tiles_audio_engine_fx(t, p);
            }
        }
        s_set_slot[t] = g_factory_sets[s_page * 4u + col][t];
    }
    s_before_of = 0x0Fu;
    s_fx_back = 0u;
    s_set_until = now_ms + SET_WAIT_MS;
    s_preview_until = now_ms + SET_WAIT_MS + PREVIEW_WAIT_MS;
}

bool tiles_sound_menu_undo_set(uint32_t now_ms) {
    if (s_before_of == 0u) {
        return false;
    }
    preview_off();
    for (uint8_t t = 0; t < 4u; t++) {
        if (((s_before_of >> t) & 1u) != 0u && s_before_slot[t] < TILES_PRESET_SLOTS) {
            s_set_slot[t] = s_before_slot[t];
            s_fx_back |= (uint8_t)(1u << t);
        }
    }
    s_before_of = 0u;
    s_set_until = now_ms + SET_WAIT_MS;
    s_preview_until = now_ms + SET_WAIT_MS + PREVIEW_WAIT_MS;
    return true;
}

void tiles_sound_menu_forget_set(void) {
    s_before_of = 0u;
}

/* After an undone set: each track's effects as they were, once its sound
 * plays (switching sounds brings the sound's own). */
static void fx_back(uint32_t now_ms) {
    for (uint8_t t = 0; t < 4u && s_fx_back != 0u; t++) {
        if (((s_fx_back >> t) & 1u) == 0u || s_set_slot[t] >= 0 ||
            tiles_audio_engine_patch(t) != s_before_slot[t]) {
            continue;
        }
        bool sent = true;
        for (uint8_t p = 0; p < TILES_FX_TRACK_PARAMS; p++) {
            sent = tiles_usb_audio_set_fx(t, p, s_before_fx[t][p]) && sent;
        }
        if (sent) {
            s_fx_back &= (uint8_t)~(1u << t);
            for (uint32_t c = 0; t == s_track && c < COLS; c++) {
                s_fx[c] = s_before_fx[t][k_fx_param[c]];
            }
        }
    }
    if ((int32_t)(now_ms - (s_set_until + PREVIEW_WAIT_MS)) >= 0) {
        s_fx_back = 0u;
    }
}

/* The sound turned to loads once the turn settles (or now, leaving), and
 * plays its note; one with no room is tried again for a while. */
static void load_turned(uint32_t now_ms, bool leaving) {
    if (!s_turned || (!leaving && now_ms - s_turned_ms < TURN_SETTLE_MS)) {
        return;
    }
    if (tiles_usb_audio_set_patch(s_track, s_patch, false)) {
        s_turned = false;
        preview_when_ready(s_track, s_patch);
        s_preview_until = now_ms + PREVIEW_WAIT_MS;
    } else if (leaving || now_ms - s_turned_ms >= SET_WAIT_MS) {
        s_turned = false;
        s_patch = tiles_audio_engine_patch(s_track);
    }
}

/* Each scan, open or not: a track takes its sound once there's room. */
static void load_set(uint32_t now_ms) {
    bool late = (int32_t)(now_ms - s_set_until) >= 0;
    for (uint8_t t = 0; t < 4u; t++) {
        if (s_set_slot[t] < 0) {
            continue;
        }
        uint8_t slot = (uint8_t)s_set_slot[t];
        if (tiles_usb_audio_set_patch(t, slot, true)) {
            s_set_slot[t] = -1;
            if (s_open) {
                preview_when_ready(t, slot);
                if (t == s_track) {
                    s_patch = slot;
                }
            }
        } else if (late) {
            s_set_slot[t] = -1;
        }
    }
}

/* The drums have no pump: the kick that ducks it is one of them. */
static bool has_effect(uint32_t col) {
    return s_track != DRUMS || k_fx_param[col] != TILES_FX_TRACK_PUMP;
}

/* The off pad let go: off, whatever the last reading on the way up. */
static void settle_off(uint32_t col) {
    if (s_fx[col] == 0.0f || tiles_usb_audio_set_fx(s_track, k_fx_param[col], 0.0f)) {
        s_fx[col] = 0.0f;
        s_fx_off[col] = false;
    }
}

/* A drum's own amount and the kit's it follows without one, 0-1. */
static float drum_amount(uint32_t col, bool *own) {
    uint8_t a = tiles_audio_engine_drum_fx(s_drum, (uint8_t)col);
    *own = a != TILES_DRUM_FX_KIT;
    return *own ? (float)(a - 1u) / (float)(TILES_DRUM_FX_FULL - 1u) : s_fx[col];
}

/* A press on a drum's effect: its row's amount, more as it goes deeper; on
 * the row it is at already, the kit's again. */
static void set_drum_effect(uint32_t row, uint32_t col, float depth, bool fresh) {
    static bool s_gives_back[COLS];
    uint32_t step = ROWS - 1u - row;
    if (fresh) {
        bool own;
        float now = drum_amount(col, &own);
        s_gives_back[col] = own && (uint32_t)(now * (float)(ROWS - 1u) + 0.02f) == step;
        if (s_gives_back[col]) {
            tiles_audio_engine_set_drum_fx(s_drum, (uint8_t)col, TILES_DRUM_FX_KIT);
        }
    }
    if (s_gives_back[col]) {
        return;
    }
    float extra = step == 0u ? 0.0f : (depth - PICK_DEPTH) / (FULL_DEPTH - PICK_DEPTH);
    float v = ((float)step + (extra < 0.0f ? 0.0f : extra > 1.0f ? 1.0f : extra)) / (float)(ROWS - 1u);
    v = v > 1.0f ? 1.0f : v;
    tiles_audio_engine_set_drum_fx(s_drum, (uint8_t)col, (uint8_t)(1.5f + v * (float)(TILES_DRUM_FX_FULL - 1u)));
}

/* Row 1 (top) is full, row 4 off; pressing deeper adds up to a third more. */
static void set_effect(uint32_t row, uint32_t col, float depth, uint32_t now_ms) {
    float level = (float)(ROWS - 1u - row) / (float)(ROWS - 1u);
    float extra = (depth - PICK_DEPTH) / (FULL_DEPTH - PICK_DEPTH);
    extra = extra < 0.0f ? 0.0f : extra > 1.0f ? 1.0f : extra;
    float v = level + extra / (float)(ROWS - 1u);
    v = v > 1.0f ? 1.0f : v;
    s_fx_off[col] = row == ROWS - 1u;
    float d = v - s_fx[col];
    if ((d > 0.005f || d < -0.005f) && now_ms - s_fx_sent_ms[col] >= FX_SEND_MS &&
        tiles_usb_audio_set_fx(s_track, k_fx_param[col], v)) {
        s_fx[col] = v;
        s_fx_sent_ms[col] = now_ms;
    }
}

static void handle_input(uint32_t now_ms) {
    bool minus = tiles_button_is_pressed(1u), plus = tiles_button_is_pressed(2u);
    /* Sounds: "-"/"+" pages. In the effects, and with shift, they are the
     * Deck's (deck.h). */
    if (((minus && !s_minus_was) || (plus && !s_plus_was)) && !tiles_controls_shift() && !s_effects &&
        s_track != DRUMS) {
        preview_off();
        step_page(plus && !s_plus_was, now_ms);
    }
    if (s_page_flash && (int32_t)(now_ms - s_page_flash_until) >= 0) {
        s_page_flash = false;
    }
    s_minus_was = minus;
    s_plus_was = plus;

    bool any_touched = false;
    for (uint32_t row = 0; row < ROWS; row++) {
        for (uint32_t col = 0; col < COLS; col++) {
            uint8_t pad = board_pad_for_row_col((uint8_t)(row + 1u), (uint8_t)(col + 1u));
            uint32_t i = pad - 1u;
            bool touched = tiles_touch_is_touched(pad);
            any_touched = any_touched || touched;
            if (touched && !s_prev_touched[i]) {
                tiles_haptics_trigger_touch_pulse(pad);
            }
            if (!touched) {
                s_picked[i] = false;
                s_fx_pad[col] = s_fx_pad[col] == pad ? 0u : s_fx_pad[col];
            }
            s_prev_touched[i] = touched;
            float depth = touched ? (float)tiles_hall_get_depth(pad) : 0.0f;
            uint8_t mixed = mix_drum_at(row, col);
            if (mixed != NO_DRUM && !touched && s_mix_held == mixed) {
                s_mix_held = NO_DRUM;
            }
            if (!touched || depth < PICK_DEPTH) {
                if (s_effects && row == ROWS - 1u && s_fx_off[col]) {
                    settle_off(col);
                }
                continue;
            }
            if (s_effects && s_drum != NO_DRUM) {
                /* The finger that opened it, still on its drum, sets nothing. */
                if (has_effect(col) && (!s_picked[i] || s_fx_pad[col] == pad)) {
                    set_drum_effect(row, col, depth, !s_picked[i]);
                    s_fx_pad[col] = pad;
                }
                s_picked[i] = true;
            } else if (s_effects) {
                if (has_effect(col)) {
                    set_effect(row, col, depth, now_ms);
                }
            } else if (!s_picked[i]) {
                s_picked[i] = true;
                s_confirming = false; /* the last press counts */
                if (mixed != NO_DRUM) {
                    s_mix_held = mixed;
                    tiles_drum_kit_select(mixed);
                    tiles_usb_audio_drum_hit(mixed, 100u);
                } else if (s_track == DRUMS) {
                    pick_kit(row * COLS + col);
                } else if (tiles_controls_shift()) {
                    tiles_controls_shift_used();
                    pick_set(col, now_ms);
                } else {
                    pick_sound(row, col, now_ms);
                }
            }
        }
    }
    /* Let go first, so the finger plays nothing in the layout under it. */
    if (s_confirming && !any_touched) {
        s_confirming = false;
        s_confirmed = true;
    }
    /* A preview waits for every waiting track's sound, then they sound together. */
    bool set_loading = false;
    for (uint8_t t = 0; t < 4u; t++) {
        set_loading |= s_set_slot[t] >= 0;
    }
    if (s_preview_wait && !set_loading) {
        bool ready = true;
        for (uint8_t t = 0; t < 4u; t++) {
            ready = ready && (((s_preview_wait >> t) & 1u) == 0u || tiles_audio_engine_patch(t) == s_preview_slot[t]);
        }
        if (ready) {
            for (uint8_t t = 0; t < 4u; t++) {
                if ((s_preview_wait >> t) & 1u) {
                    tiles_usb_audio_midi((uint8_t)(0x90u | k_track_channel[t]), s_preview_note[t], 100u);
                }
            }
            s_preview_on = s_preview_wait;
            s_preview_wait = 0u;
            s_preview_until = now_ms + PREVIEW_MS;
        } else if ((int32_t)(now_ms - s_preview_until) >= 0) {
            s_preview_wait = 0u;
        }
    }
    if (s_preview_on && (int32_t)(now_ms - s_preview_until) >= 0) {
        preview_off();
    }
}

static void render(void) {
    float frame[ROWS * COLS][3];
    memset(frame, 0, sizeof(frame));
    for (uint32_t row = 0; row < ROWS; row++) {
        for (uint32_t col = 0; col < COLS; col++) {
            float *px = frame[board_pad_for_row_col((uint8_t)(row + 1u), (uint8_t)(col + 1u)) - 1u];
            const float *rgb;
            float level, drums[3];
            if (s_track == DRUMS && !s_effects) {
                uint32_t kit = row * COLS + col;
                uint8_t mixed = mix_drum_at(row, col), plays = tiles_usb_audio_drum_instrument();
                bool on = kit < TILES_DRUMS_COUNT || mixed != NO_DRUM;
                bool lit = mixed != NO_DRUM ? mixed == s_mix_held
                                            : kit == plays || (s_mix_held != NO_DRUM && kit == tiles_drum_kit_mix(s_mix_held));
                tiles_deck_mode_drums_rgb(mixed != NO_DRUM ? tiles_drum_kit_mix(mixed) : (uint8_t)(on ? kit : 0u), drums);
                rgb = drums;
                level = !on ? 0.0f : lit ? 1.0f : mixed != NO_DRUM ? MIXED : DIM;
            } else if (s_effects) {
                /* The bottom row always shows the column; the rows above
                 * light as the amount reaches them. */
                rgb = k_fx_rgb[col];
                uint32_t step = ROWS - 1u - row; /* 0 = the off row .. 3 = full */
                level = has_effect(col) ? DIM : 0.0f;
                bool own = true;
                float amount = s_drum != NO_DRUM && has_effect(col) ? drum_amount(col, &own) : s_fx[col];
                if (step > 0u && has_effect(col)) {
                    float reach = amount * (float)(ROWS - 1u) - (float)(step - 1u);
                    level = (reach < 0.0f ? 0.0f : reach > 1.0f ? 1.0f : reach) * (own ? 1.0f : FROM_KIT);
                } else if (s_drum != NO_DRUM && has_effect(col) && own && amount == 0.0f) {
                    level = 1.0f; /* its own off */
                }
            } else if (s_page_flash && row == 0u) {
                static const float white[3] = {1.0f, 1.0f, 1.0f};
                rgb = white; /* the page's number, a pad a page */
                level = col <= s_page ? 1.0f : 0.0f;
            } else {
                int16_t p = s_patch_at[row][col];
                rgb = tiles_tag_rgb(s_tag_at[row][col]);
                level = p < 0 ? 0.0f : (uint8_t)p == s_patch ? 1.0f : DIM;
            }
            px[0] = rgb[0] * level;
            px[1] = rgb[1] * level;
            px[2] = rgb[2] * level;
        }
    }
    tiles_lighting_set_standby_frame(frame, 6u);
    float t[3];
    if (s_effects && s_drum != NO_DRUM) {
        tiles_deck_mode_selected_drum_rgb(t); /* as that drum's pad */
    } else {
        tiles_deck_mode_track_rgb(s_track, t);
    }
    for (uint8_t i = 0; i < TILES_NUM_UNDERGLOW_ANCHORS; i++) {
        tiles_lighting_set_standby_underglow_rgb(i, t[0], t[1], t[2]);
    }
    for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
        float level = 0.0f;
        if (s_effects && (col == TILES_MINUS_BUTTON_COL || col == TILES_PLUS_BUTTON_COL)) {
            level = tiles_deck_mode_song_key_led(col == TILES_PLUS_BUTTON_COL);
        } else if (col == TILES_MINUS_BUTTON_COL || col == TILES_PLUS_BUTTON_COL) {
            level = s_track != DRUMS ? KEY_DIM : 0.0f; /* pages */
        } else if (col == TILES_DIAMOND_BUTTON_COL) {
            level = 1.0f; /* the menus' own key */
        }
        tiles_buttons_set_standby_led(board_button_for_col(col), level);
    }
}

void tiles_sound_menu_scan(uint32_t now_ms) {
    load_set(now_ms);
    fx_back(now_ms);
    if (!s_open) {
        return;
    }
    load_turned(now_ms, false);
    handle_input(now_ms);
    render();
}
