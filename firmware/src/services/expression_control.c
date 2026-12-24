#include "expression_control.h"

#include "board_layout.h"
#include "board_pins.h"
#include "buttons.h"
#include "controls.h"
#include "expression.h"
#include "game_mode.h"
#include "hall.h"
#include "haptics.h"
#include "light_effects.h"
#include "lighting.h"
#include "note_map.h"
#include "op_mode.h"
#include "sound_menu.h"
#include "standby.h"
#include "touch.h"

#include "pico/time.h"

#include <math.h>
#include <stdlib.h>

/* Square LED: HELD = press feedback; TOGGLE_ON = the glow while bend is on,
 * a little dimmer. First guess. */
#define SQUARE_LED_HELD_LEVEL 1.0f
#define SQUARE_LED_TOGGLE_ON_LEVEL 0.8f

/* Circle + square hold toggles MPE, edge-latched (fires once per hold). */
#define EXPRESSION_MPE_TOGGLE_HOLD_MS 2000u

/* Square held ALONE this long opens Settings, as triangle opens its menu
 * (op_mode.c's TRIANGLE_HOLD_MS). */
#define SETTINGS_HOLD_MS 400u

/* Soft pulse on square while MPE is off (the non-default mode). Same
 * breathing shape as standby's deep-sleep pulse, kept as a separate copy.
 * First guess at pacing. */
#define MPE_DISABLED_PULSE_PERIOD_MS 3000.0f
#define MPE_DISABLED_PULSE_MIN 0.03f
#define MPE_DISABLED_PULSE_MAX 0.35f

/* What can be picked, or a row's bar under its level; a row above it. */
#define SUBMENU_UNSELECTED_LEVEL 0.5f
#define ROW_ABOVE_LEVEL 0.12f /* first guess */

/* A press past half travel picks, as in the other menus (op_mode.c). */
#define PICK_DEPTH 450.0f
/* After a page change the top row shows its number, as in the sound menu. */
#define PAGE_FLASH_MS 500u
/* A new LED level is seen on the whole page this long. */
#define LED_SHOW_MS 1000u
#define KEY_DIM 0.4f

/* Menu standard: the selected/active item is always bright pulsing white
 * (same shape as op_mode.c's menus, redefined per file). */
#define SUBMENU_SELECTED_PULSE_PERIOD_MS 900.0f
#define SUBMENU_SELECTED_PULSE_MIN 0.5f
#define SUBMENU_SELECTED_PULSE_MAX 1.0f
#define EXPRESSION_CONTROL_PI 3.14159265358979323846f

static float submenu_selected_pulse_level(uint32_t now_ms) {
    float phase = (float)now_ms / SUBMENU_SELECTED_PULSE_PERIOD_MS;
    float raw = 0.5f + 0.5f * sinf(2.0f * EXPRESSION_CONTROL_PI * phase);
    return SUBMENU_SELECTED_PULSE_MIN + (SUBMENU_SELECTED_PULSE_MAX - SUBMENU_SELECTED_PULSE_MIN) * raw;
}

/* Column 1 of a row with a real off (haptics, LEDs) blinks when selected,
 * so the menu shows the parameter is off, not just low. A plain on/off
 * blink, faster than the MPE-off pulse. */
#define OFF_INDICATOR_BLINK_PERIOD_MS 500u

#define EXPRESSION_SUBMENU_NUM_ROWS 4u
#define EXPRESSION_SUBMENU_MIN_COLUMN 1u
#define EXPRESSION_SUBMENU_MAX_COLUMN 6u
#define EXPRESSION_SUBMENU_DEFAULT_COLUMN 4u

typedef enum {
    SUBMENU_ROW_HAPTICS = 0,
    SUBMENU_ROW_PITCH_BEND = 1,
    SUBMENU_ROW_AFTERTOUCH = 2,
    SUBMENU_ROW_LED_INTENSITY = 3,
} submenu_row_t;

/* LED intensity per column, percent of the power mode's ceiling: off, then
 * steps that look even (brightness is seen on a roughly square law:
 * (n/5)^2), up to full. Column 6 is the default. */
static const uint8_t LED_INTENSITY_BY_COLUMN[EXPRESSION_SUBMENU_MAX_COLUMN] = {0u, 4u, 16u, 36u, 64u, 100u};
#define LED_INTENSITY_DEFAULT_COLUMN EXPRESSION_SUBMENU_MAX_COLUMN

/* Selected column (1-6) per row (top = haptics, bottom = LED intensity).
 * LED intensity is saved, so its row shows the nearest column instead. */
static uint8_t s_row_column[EXPRESSION_SUBMENU_NUM_ROWS];

typedef enum { PAGE_FEEL = 0, PAGE_SCALE, PAGE_NOTES, PAGE_LIGHT, PAGES } settings_page_t;
#define NUM_KEYS 6u /* SW1-SW6 (buttons.h) */

static bool s_open;
/* Closed by a key's release: gone on the next scan, so op_mode.c still sees
 * that release as the menu's. */
static bool s_closing;
static settings_page_t s_page;
static uint32_t s_page_flash_until; /* 0: no */
static uint32_t s_led_shown_until;  /* 0: no */
static uint32_t s_scale_tick_ms;
/* Keys and pads already down when the menu opens do nothing until they're
 * pressed again. */
static bool s_key_was[NUM_KEYS], s_key_ours[NUM_KEYS];
static bool s_triangle_shifted;
static bool s_pad_was[TILES_NUM_PADS], s_pad_armed[TILES_NUM_PADS];

static bool s_square_was_held;
/* This press of square opened the menu or was the MPE combo: its release is
 * no click. */
static bool s_square_press_had_long_action;

static bool s_combo_was_held;
static uint32_t s_combo_hold_start_ms;
static bool s_mpe_toggle_fired;

static bool s_square_alone_was_held;
static uint32_t s_square_alone_hold_start_ms;

/* Column 1..6 -> value, linear between column 1, column 4 (default) and
 * column 6. For bend and pressure, smaller is stronger. */
static float piecewise_column_value(uint8_t column, float value_col1, float value_col4, float value_col6) {
    if (column <= EXPRESSION_SUBMENU_DEFAULT_COLUMN) {
        float t = (float)(column - EXPRESSION_SUBMENU_MIN_COLUMN) /
                  (float)(EXPRESSION_SUBMENU_DEFAULT_COLUMN - EXPRESSION_SUBMENU_MIN_COLUMN);
        return value_col1 + (value_col4 - value_col1) * t;
    }
    float t = (float)(column - EXPRESSION_SUBMENU_DEFAULT_COLUMN) /
              (float)(EXPRESSION_SUBMENU_MAX_COLUMN - EXPRESSION_SUBMENU_DEFAULT_COLUMN);
    return value_col4 + (value_col6 - value_col4) * t;
}

/* Row 1: haptics intensity. Column 1 = true OFF (0.0). Column 4 = 0.72,
 * below the 1.0 duty ceiling so columns 5-6 have headroom. Not yet tuned
 * by feel. */
static void apply_row_haptics(uint8_t column) {
    float value = piecewise_column_value(column, 0.0f, 0.72f, 1.0f);
    tiles_haptics_set_intensity(value);
}

/* Row 2: bend sensitivity (smaller = more); the slide has its own setting. Default 0.065 from captured
 * tilts; not symmetric, since half of it would sit inside the deadzone. */
static void apply_row_pitch_bend(uint8_t column) {
    float value = piecewise_column_value(column, 0.10f, 0.065f, 0.055f);
    tiles_expression_set_pitch_bend_sensitivity(value);
}

/* Row 3: aftertouch full-scale depth (SMALLER is more sensitive). Column 4
 * = 1450, the hardest lean: a firm strike alone reaches 900-1100
 * (test/captures), so a smaller one leaves nothing to lean into. Columns 1
 * (1900) and 6 (1000) are unmeasured extensions. */
static void apply_row_aftertouch(uint8_t column) {
    float value = piecewise_column_value(column, 1900.0f, 1450.0f, 1000.0f);
    tiles_expression_set_aftertouch_sensitivity((uint16_t)value);
}

/* Row 4: LED intensity, saved as look.led_intensity_percent. */
static void apply_row_led_intensity(uint8_t column) {
    tiles_lighting_set_look(TILES_LOOK_LED_INTENSITY_PERCENT, LED_INTENSITY_BY_COLUMN[column - 1u]);
}

/* The column a row shows as selected: for LED intensity, the nearest to the
 * current (possibly restored) value. */
static uint8_t selected_column(submenu_row_t row) {
    if (row != SUBMENU_ROW_LED_INTENSITY) {
        return s_row_column[row];
    }
    int percent = (int)tiles_lighting_get_look(TILES_LOOK_LED_INTENSITY_PERCENT);
    uint8_t best = EXPRESSION_SUBMENU_MIN_COLUMN;
    for (uint8_t col = EXPRESSION_SUBMENU_MIN_COLUMN; col <= EXPRESSION_SUBMENU_MAX_COLUMN; col++) {
        if (abs(percent - (int)LED_INTENSITY_BY_COLUMN[col - 1u]) <
            abs(percent - (int)LED_INTENSITY_BY_COLUMN[best - 1u])) {
            best = col;
        }
    }
    return best;
}

static void apply_row(submenu_row_t row, uint8_t column) {
    s_row_column[row] = column;
    switch (row) {
    case SUBMENU_ROW_HAPTICS:
        apply_row_haptics(column);
        break;
    case SUBMENU_ROW_PITCH_BEND:
        apply_row_pitch_bend(column);
        break;
    case SUBMENU_ROW_AFTERTOUCH:
        apply_row_aftertouch(column);
        break;
    case SUBMENU_ROW_LED_INTENSITY:
        apply_row_led_intensity(column);
        break;
    }
}

/* Haptics and LED intensity have a real "off" (column 1); the others are
 * just least sensitive there. */
static bool row_column_is_off(submenu_row_t row, uint8_t column) {
    return (row == SUBMENU_ROW_HAPTICS || row == SUBMENU_ROW_LED_INTENSITY) && column == EXPRESSION_SUBMENU_MIN_COLUMN;
}

void tiles_expression_control_init(void) {
    for (uint8_t i = 0; i < EXPRESSION_SUBMENU_NUM_ROWS; i++) {
        s_row_column[i] = EXPRESSION_SUBMENU_DEFAULT_COLUMN;
    }
    s_row_column[SUBMENU_ROW_LED_INTENSITY] = LED_INTENSITY_DEFAULT_COLUMN;
    s_open = false;
    s_closing = false;
    s_square_was_held = false;
    s_square_press_had_long_action = false;
    s_combo_was_held = false;
    s_mpe_toggle_fired = false;
    s_square_alone_was_held = false;
    tiles_buttons_set_override_active(TILES_SQUARE_BUTTON_ID, true);
    /* Apply each row's default once, so haptics.c/expression.c/lighting.c
     * agree with the menu from boot (saved settings load after this). */
    apply_row(SUBMENU_ROW_HAPTICS, EXPRESSION_SUBMENU_DEFAULT_COLUMN);
    apply_row(SUBMENU_ROW_PITCH_BEND, EXPRESSION_SUBMENU_DEFAULT_COLUMN);
    apply_row(SUBMENU_ROW_AFTERTOUCH, EXPRESSION_SUBMENU_DEFAULT_COLUMN);
    apply_row(SUBMENU_ROW_LED_INTENSITY, LED_INTENSITY_DEFAULT_COLUMN);
}

/* ---- The menu ----------------------------------------------------------- */

bool tiles_expression_control_owns_pad_grid(void) {
    return s_open;
}

bool tiles_expression_control_shows_scale(void) {
    return s_open && s_page == PAGE_SCALE;
}

bool tiles_expression_control_shows_led_level(void) {
    return s_open && s_led_shown_until != 0u;
}

static uint8_t s_preview_pad; /* the pad resting on Notes or Light (0: none) */
static bool s_preview_on;     /* past the delay, showing */
static void preview_end(void);

static void open_settings(settings_page_t page) {
    s_open = true;
    s_closing = false;
    s_page = page;
    s_page_flash_until = 0u;
    s_led_shown_until = 0u;
    s_preview_pad = 0u;
    s_preview_on = false;
    s_triangle_shifted = false;
    for (uint8_t b = 0; b < NUM_KEYS; b++) {
        s_key_was[b] = tiles_button_is_pressed((uint8_t)(b + 1u));
        s_key_ours[b] = false;
    }
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        s_pad_was[i] = tiles_touch_is_touched((uint8_t)(i + 1u));
        s_pad_armed[i] = false;
    }
    s_square_press_had_long_action = true; /* its release is no click */
    tiles_lighting_set_standby_active(true);
    tiles_buttons_set_standby_active(true);
}

void tiles_expression_control_open_scale(void) {
    open_settings(PAGE_SCALE);
}

/* Hands the pads and keys back: to op_mode, if a menu or mode of its own
 * draws them, else to the normal looks. */
void tiles_expression_control_close(void) {
    if (!s_open) {
        return;
    }
    preview_end();
    s_open = false;
    s_closing = false;
    bool op_mode_draws = tiles_op_mode_owns_pad_grid();
    tiles_lighting_set_standby_active(op_mode_draws);
    tiles_buttons_set_standby_active(op_mode_draws);
    tiles_buttons_set_override_led(TILES_TRIANGLE_BUTTON_ID, 0.0f); /* buttons.c doesn't repaint it */
}

static void show_page(settings_page_t page, uint32_t now_ms) {
    preview_end();
    s_page = page;
    s_led_shown_until = 0u;
    s_page_flash_until = (now_ms + PAGE_FLASH_MS) | 1u;
}

/* Light: pad 1 off, 2-6 white effects, 7-12 colour ones. Notes: pads 1-7 in
 * note_map.h's order. */
static bool slot_valid(uint8_t pad) {
    return s_page == PAGE_LIGHT   ? pad <= (uint8_t)TILES_FX_COUNT
           : s_page == PAGE_NOTES ? pad <= (uint8_t)TILES_NUM_LAYOUTS
           : s_page == PAGE_SCALE ? tiles_note_map_scale_is_defined(tiles_note_map_scale_for_grid_slot(pad))
                                  : true;
}

static bool slot_selected(uint8_t pad) {
    return s_page == PAGE_LIGHT   ? pad == (uint8_t)tiles_fx_get() + 1u
           : s_page == PAGE_NOTES ? pad == (uint8_t)tiles_note_map_get_layout() + 1u
                                  : tiles_note_map_scale_for_grid_slot(pad) == tiles_note_map_get_scale();
}

/* Each page has its own colours, on the pads and the underglow; Feel a
 * colour a row (and no underglow). */
static const float PAGE_RGB[PAGES][3] = {
    [PAGE_FEEL] = {0.0f, 0.0f, 0.0f},
    [PAGE_SCALE] = {1.0f, 0.0f, 1.0f},
    [PAGE_NOTES] = {0.0f, 0.8f, 1.0f},
    [PAGE_LIGHT] = {1.0f, 0.55f, 0.0f},
};
static const float ROW_RGB[EXPRESSION_SUBMENU_NUM_ROWS][3] = {
    [SUBMENU_ROW_HAPTICS] = {1.0f, 0.0f, 1.0f},
    [SUBMENU_ROW_PITCH_BEND] = {0.0f, 0.45f, 1.0f},
    [SUBMENU_ROW_AFTERTOUCH] = {1.0f, 0.3f, 0.0f},
    [SUBMENU_ROW_LED_INTENSITY] = {1.0f, 1.0f, 1.0f},
};

/* An unpicked slot: the page's colour; a light effect its character (white
 * for the white ones, its colour for the others); dark empty. */
static void slot_rgb(uint8_t pad, float rgb[3]) {
    static const float COLOURS[6][3] = {
        {1.0f, 0.0f, 1.0f},   /* Prism ripple */
        {0.58f, 0.67f, 0.98f}, /* Touch colour: Sentia blue */
        {0.35f, 0.0f, 1.0f},  /* Heatmap: violet */
        {1.0f, 0.6f, 0.15f},  /* Fireworks: amber */
        {0.3f, 0.6f, 1.0f},   /* Rise: sky */
        {0.0f, 0.9f, 0.78f},  /* Ink: teal */
    };
    static const float WHITE[3] = {0.7f, 0.7f, 0.7f};
    const float *c = PAGE_RGB[s_page];
    if (s_page == PAGE_LIGHT && pad > (uint8_t)TILES_FX_WARMTH + 1u && slot_valid(pad)) {
        c = COLOURS[pad - (uint8_t)TILES_FX_PRISM_RIPPLE - 1u];
    } else if (s_page == PAGE_LIGHT && pad > 1u) {
        c = WHITE;
    }
    for (uint8_t k = 0; k < 3u; k++) {
        rgb[k] = slot_valid(pad) ? c[k] * SUBMENU_UNSELECTED_LEVEL : 0.0f;
    }
}

/* A resting finger previews the pad after PREVIEW_DELAY_MS: Light plays a
 * short phrase over the whole grid, soft to hard, with rests for the fades;
 * Notes shows the resting colours. A press picks; lifting goes back
 * unchanged. */
#define PREVIEW_DELAY_MS 300u /* first guess */
#define FRAME_WRITES 3u /* pads per scan (lighting.h: standby frame) */
#define DEMO_LOOP_MS 6000u
typedef struct {
    uint8_t row, col;
    uint16_t at_ms, len_ms;
    uint8_t velocity;
} demo_note_t;
static const demo_note_t DEMO[] = {
    {3u, 2u, 0u, 300u, 40u},     {2u, 4u, 550u, 300u, 70u},   {1u, 6u, 1100u, 300u, 100u},
    {4u, 5u, 1650u, 300u, 127u}, {2u, 1u, 2200u, 900u, 60u},  {3u, 3u, 3300u, 450u, 90u},
    {3u, 4u, 3300u, 450u, 90u},  {1u, 2u, 4000u, 300u, 120u},
};
#define DEMO_NOTES (sizeof(DEMO) / sizeof(DEMO[0]))
static uint32_t s_preview_touch_ms; /* when it was touched */
static tiles_fx_t s_demo_saved;      /* the effect in use, back on lift */
static uint32_t s_demo_start_ms;
static uint32_t s_demo_last_ms;      /* loop time already played up to */

static void preview_end(void) {
    if (s_preview_on && s_page == PAGE_LIGHT) {
        tiles_fx_set(s_demo_saved); /* also clears the demo's hits */
    }
    s_preview_pad = 0u;
    s_preview_on = false;
}

static void preview_start(uint32_t now_ms) {
    s_preview_on = true;
    if (s_page == PAGE_LIGHT) {
        s_demo_saved = tiles_fx_get();
        s_demo_start_ms = now_ms;
        s_demo_last_ms = DEMO_LOOP_MS - 1u; /* just before 0: the first hit plays now */
        tiles_fx_set((tiles_fx_t)(s_preview_pad - 1u));
    }
}

/* Plays the phrase's hits and releases due since the last pass; returns
 * the loop time. */
static uint32_t demo_run(uint32_t now_ms) {
    uint32_t t = (now_ms - s_demo_start_ms) % DEMO_LOOP_MS;
    uint32_t from = s_demo_last_ms;
    s_demo_last_ms = t;
    for (uint8_t i = 0; i < DEMO_NOTES; i++) {
        uint32_t on = DEMO[i].at_ms, off = on + DEMO[i].len_ms;
        bool on_due = t >= from ? (on > from && on <= t) : (on > from || on <= t);
        bool off_due = t >= from ? (off > from && off <= t) : (off > from || off <= t);
        uint8_t pad = board_pad_for_row_col(DEMO[i].row, DEMO[i].col);
        if (on_due) {
            tiles_fx_hit(pad, DEMO[i].velocity, now_ms);
        }
        if (off_due) {
            tiles_fx_release(pad, now_ms);
        }
    }
    tiles_fx_step(now_ms);
    return t;
}

/* The previewed layout's resting colours, read with it switched in for
 * this call only (nothing else runs meanwhile). */
static void layout_preview_frame(float frame[][3]) {
    tiles_melodic_layout_t layout = tiles_note_map_get_layout();
    bool enabled = tiles_note_map_get_layout_enabled();
    tiles_note_map_set_layout_enabled(true);
    tiles_note_map_set_layout((tiles_melodic_layout_t)(s_preview_pad - 1u));
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        tiles_lighting_melodic_rest_rgb(pad, frame[pad - 1u]);
    }
    tiles_note_map_set_layout(layout);
    tiles_note_map_set_layout_enabled(enabled);
}

static void pick(uint8_t pad, uint32_t now_ms) {
    submenu_row_t row = (submenu_row_t)((pad - 1u) / TILES_GRID_MAX_COL);
    switch (s_page) {
    case PAGE_FEEL:
        if (row == SUBMENU_ROW_LED_INTENSITY) {
            s_led_shown_until = (now_ms + LED_SHOW_MS) | 1u;
        }
        apply_row(row, (uint8_t)((pad - 1u) % TILES_GRID_MAX_COL + 1u));
        break;
    case PAGE_SCALE:
        tiles_note_map_set_scale(tiles_note_map_scale_for_grid_slot(pad));
        break;
    case PAGE_NOTES:
        tiles_note_map_set_layout((tiles_melodic_layout_t)(pad - 1u));
        break;
    default:
        tiles_fx_set((tiles_fx_t)(pad - 1u));
        break;
    }
    s_preview_pad = 0u;
    s_preview_on = false; /* not preview_end(): the effect tried stays */
    tiles_haptics_trigger_click(pad, 100u); /* on the haptics row: at its new strength */
}

static void handle_pads(uint32_t now_ms) {
    bool previews = s_page == PAGE_NOTES || s_page == PAGE_LIGHT;
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        uint8_t i = (uint8_t)(pad - 1u);
        bool touched = tiles_touch_is_touched(pad);
        bool fresh = touched && !s_pad_was[i];
        s_pad_was[i] = touched;
        if (fresh && slot_valid(pad)) {
            s_pad_armed[i] = true;
            tiles_haptics_trigger_touch_pulse(pad);
            if (previews) {
                preview_end();
                s_preview_pad = pad;
                s_preview_touch_ms = now_ms;
            }
        }
        if (!touched) {
            s_pad_armed[i] = false;
            if (pad == s_preview_pad) {
                preview_end();
            }
        } else if (s_pad_armed[i] && (float)tiles_hall_get_depth(pad) > PICK_DEPTH) {
            s_pad_armed[i] = false;
            pick(pad, now_ms);
        }
    }
    if (s_preview_pad != 0u && !s_preview_on && now_ms - s_preview_touch_ms >= PREVIEW_DELAY_MS) {
        preview_start(now_ms);
    }
}

/* "-"/"+" turn the pages; triangle or square closes; shift + triangle goes
 * to the scales, and closes them. */
static void handle_keys(uint32_t now_ms) {
    bool shift = tiles_controls_shift();
    for (uint8_t b = 0; b < NUM_KEYS; b++) {
        uint8_t id = (uint8_t)(b + 1u);
        bool pressed = tiles_button_is_pressed(id);
        bool down = pressed && !s_key_was[b], up = !pressed && s_key_was[b];
        s_key_was[b] = pressed;
        if (down) {
            s_key_ours[b] = true;
        }
        if (id == TILES_TRIANGLE_BUTTON_ID && pressed) {
            s_triangle_shifted = shift || (s_triangle_shifted && !down);
        }
        if (down && !shift && (id == TILES_MINUS_BUTTON_ID || id == TILES_PLUS_BUTTON_ID)) {
            uint8_t by = id == TILES_PLUS_BUTTON_ID ? 1u : (uint8_t)PAGES - 1u;
            show_page((settings_page_t)((s_page + by) % PAGES), now_ms);
        }
        if (!up || !s_key_ours[b]) {
            continue;
        }
        if (id == TILES_SQUARE_BUTTON_ID && !s_square_press_had_long_action) {
            s_closing = true;
        } else if (id == TILES_TRIANGLE_BUTTON_ID) {
            if (s_triangle_shifted && s_page != PAGE_SCALE) {
                show_page(PAGE_SCALE, now_ms);
            } else {
                s_closing = true;
            }
        }
    }
}

/* MPE on/off (the circle+square combo). */
static void toggle_mpe_mode(void) {
    bool enabled = !tiles_expression_is_mpe_enabled();
    tiles_expression_set_mpe_enabled(enabled);
}

static void preview_frame(float frame[][3], uint32_t now_ms) {
    if (s_page == PAGE_NOTES) {
        float *touched = frame[s_preview_pad - 1u];
        layout_preview_frame(frame);
        touched[0] = touched[1] = touched[2] = submenu_selected_pulse_level(now_ms) * 0.5f;
        return;
    }
    uint32_t t = demo_run(now_ms);
    /* Over the melodic look, dimmed as in play (full for Off). */
    float rest = tiles_fx_get() == TILES_FX_OFF ? 1.0f : TILES_LIGHTING_FX_REST_LEVEL;
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        float *out = frame[pad - 1u], fx[3];
        tiles_lighting_melodic_rest_rgb(pad, out);
        tiles_fx_pad_light(pad, now_ms, fx);
        for (uint8_t c = 0; c < 3u; c++) {
            out[c] = 1.0f - (1.0f - out[c] * rest) * (1.0f - fx[c]);
        }
    }
    /* The phrase's held pads as in play: white, or Touch colour's tint. */
    for (uint8_t i = 0; i < DEMO_NOTES; i++) {
        uint8_t pad = board_pad_for_row_col(DEMO[i].row, DEMO[i].col);
        bool down = t >= DEMO[i].at_ms && t < (uint32_t)DEMO[i].at_ms + DEMO[i].len_ms;
        if (down && !tiles_fx_pressed_colour(pad, frame[pad - 1u])) {
            frame[pad - 1u][0] = frame[pad - 1u][1] = frame[pad - 1u][2] = 1.0f;
        }
    }
}

/* Feel: each row a bar in its colour up to its level, whose pad pulses
 * white; a row that's off only blinks its first pad. */
static void feel_frame(float frame[][3], uint32_t now_ms) {
    bool blink_on = ((now_ms / OFF_INDICATOR_BLINK_PERIOD_MS) % 2u) == 0u;
    float pulse = submenu_selected_pulse_level(now_ms);
    for (uint8_t row = TILES_GRID_MIN_ROW + 1u; row <= TILES_GRID_MAX_ROW; row++) {
        submenu_row_t r = (submenu_row_t)(row - 1u);
        uint8_t at = selected_column(r);
        bool off = row_column_is_off(r, at);
        for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
            float *px = frame[board_pad_for_row_col(row, col) - 1u];
            bool here = col == at && (!off || blink_on);
            float level = col < at ? SUBMENU_UNSELECTED_LEVEL : ROW_ABOVE_LEVEL;
            for (uint8_t k = 0; k < 3u; k++) {
                px[k] = here ? pulse : ROW_RGB[r][k] * level;
            }
        }
    }
}

static void render_settings(uint32_t now_ms) {
    float frame[TILES_NUM_PADS][3];
    float pulse = submenu_selected_pulse_level(now_ms);
    if (s_preview_on) {
        preview_frame(frame, now_ms);
    } else if (s_page == PAGE_FEEL) {
        feel_frame(frame, now_ms);
    } else {
        for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
            float *px = frame[pad - 1u];
            slot_rgb(pad, px);
            if (slot_valid(pad) && slot_selected(pad)) {
                px[0] = px[1] = px[2] = pulse;
                if (s_page == PAGE_SCALE && now_ms - s_scale_tick_ms >= (uint32_t)SUBMENU_SELECTED_PULSE_PERIOD_MS) {
                    s_scale_tick_ms = now_ms;
                    tiles_haptics_trigger_touch_pulse(pad); /* the scale in use, felt as well */
                }
            }
        }
    }
    if (s_page_flash_until != 0u && (int32_t)(now_ms - s_page_flash_until) >= 0) {
        s_page_flash_until = 0u;
    }
    for (uint8_t col = TILES_GRID_MIN_COL; s_page_flash_until != 0u && col <= TILES_GRID_MAX_COL; col++) {
        float *px = frame[board_pad_for_row_col(1u, col) - 1u];
        px[0] = px[1] = px[2] = col <= (uint8_t)s_page + 1u ? 1.0f : 0.0f; /* the page's number */
    }
    tiles_lighting_set_standby_frame(frame, FRAME_WRITES);
    for (uint8_t i = 0; i < TILES_NUM_UNDERGLOW_ANCHORS; i++) {
        tiles_lighting_set_standby_underglow_rgb(i, PAGE_RGB[s_page][0], PAGE_RGB[s_page][1], PAGE_RGB[s_page][2]);
    }
    for (uint8_t b = 1u; b <= NUM_KEYS; b++) {
        tiles_buttons_set_standby_led(b, b == TILES_SQUARE_BUTTON_ID ? 1.0f
                                         : b == TILES_MINUS_BUTTON_ID || b == TILES_PLUS_BUTTON_ID ||
                                                 b == TILES_TRIANGLE_BUTTON_ID
                                             ? KEY_DIM
                                             : 0.0f);
    }
}

static float mpe_disabled_pulse_level(uint32_t now_ms) {
    float phase = (float)now_ms / MPE_DISABLED_PULSE_PERIOD_MS;
    float raw = 0.5f + 0.5f * sinf(2.0f * EXPRESSION_CONTROL_PI * phase);
    return MPE_DISABLED_PULSE_MIN + (MPE_DISABLED_PULSE_MAX - MPE_DISABLED_PULSE_MIN) * raw;
}

static void render_square_led(bool square_held, bool combo_held, uint32_t now_ms) {
    float level;
    if (!tiles_expression_is_mpe_enabled()) {
        /* MPE-off pulse wins over everything else on square's LED. */
        level = mpe_disabled_pulse_level(now_ms);
    } else if (combo_held || square_held) {
        level = SQUARE_LED_HELD_LEVEL;
    } else {
        level = tiles_expression_is_pitch_bend_enabled() ? SQUARE_LED_TOGGLE_ON_LEVEL : 0.0f;
    }
    tiles_buttons_set_override_led(TILES_SQUARE_BUTTON_ID, level);
}

/* Square and circle belong to someone else this scan: only their edges are
 * kept, so nothing held is read as new afterwards. */
static void keep_edges(bool square_held, bool circle_held) {
    s_square_was_held = square_held;
    s_combo_was_held = circle_held && square_held;
    s_square_alone_was_held = square_held && !circle_held;
}

void tiles_expression_control_scan(void) {
    bool circle_held = tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID);
    bool square_held = tiles_button_is_pressed(TILES_SQUARE_BUTTON_ID);
    bool triangle_held = tiles_button_is_pressed(TILES_TRIANGLE_BUTTON_ID);
    bool diamond_held = tiles_button_is_pressed(TILES_DIAMOND_BUTTON_ID);

    if (s_closing) {
        tiles_expression_control_close();
    }

    /* Asleep, square and circle wake the board (standby); in a game they're
     * its controls; in an op_mode menu or sub-view (a step edit, a capture)
     * that isn't the sound menus, they're its keys. */
    if (tiles_standby_is_active() || tiles_standby_is_deep_sleep() || tiles_game_mode_is_active() ||
        (!s_open && tiles_op_mode_has_menu_open() && !tiles_sound_menu_is_open())) {
        keep_edges(square_held, circle_held);
        return;
    }

    /* Triangle + diamond also held = the game mode entry combo in progress.
     * Fingers never land or lift together, so moments where only circle and
     * square are down must not count as this module's gestures. */
    if (!s_open && triangle_held && diamond_held) {
        keep_edges(square_held, circle_held);
        return;
    }

    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    /* Each combo must match its EXACT button set: circle+square with diamond
     * and triangle both UP. Otherwise debug mode's diamond+square+circle hold
     * (8 s) also fired this 2 s combo on the way. */
    bool combo_held = circle_held && square_held && !diamond_held && !triangle_held;
    bool square_alone_held = square_held && !circle_held && !diamond_held && !triangle_held;

    if (square_held && !s_square_was_held) {
        /* Fresh press: no long action yet, so a release is a click unless one
         * fires below. */
        s_square_press_had_long_action = false;
    }

    /* MPE toggle: circle+square held EXPRESSION_MPE_TOGGLE_HOLD_MS. */
    if (combo_held && !s_combo_was_held) {
        s_combo_hold_start_ms = now_ms;
        s_mpe_toggle_fired = false;
    }
    if (combo_held) {
        s_square_press_had_long_action = true;
        if (!s_mpe_toggle_fired && (now_ms - s_combo_hold_start_ms) >= EXPRESSION_MPE_TOGGLE_HOLD_MS) {
            s_mpe_toggle_fired = true;
            toggle_mpe_mode();
        }
    }
    s_combo_was_held = combo_held;

    if (s_open) {
        if (s_led_shown_until != 0u && (int32_t)(now_ms - s_led_shown_until) >= 0) {
            s_led_shown_until = 0u;
        }
        handle_keys(now_ms);
        handle_pads(now_ms);
        render_settings(now_ms);
    } else {
        /* Square held ALONE opens the menu; the streak restarts if another
         * key joins. */
        if (square_alone_held && !s_square_alone_was_held) {
            s_square_alone_hold_start_ms = now_ms;
        }
        if (square_alone_held && !s_square_press_had_long_action &&
            now_ms - s_square_alone_hold_start_ms >= SETTINGS_HOLD_MS) {
            open_settings(PAGE_FEEL);
        }
        if (!square_held && s_square_was_held && !s_square_press_had_long_action &&
            !tiles_op_mode_handle_square_click()) {
            tiles_expression_toggle_pitch_bend(); /* a click the mode left */
        }
    }
    s_square_alone_was_held = square_alone_held;

    render_square_led(square_held, combo_held, now_ms);

    s_square_was_held = square_held;
}
