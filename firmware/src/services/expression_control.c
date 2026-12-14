#include "expression_control.h"

#include "board_layout.h"
#include "board_pins.h"
#include "buttons.h"
#include "expression.h"
#include "game_mode.h"
#include "hall.h"
#include "haptics.h"
#include "light_effects.h"
#include "lighting.h"
#include "note_map.h"
#include "op_mode.h"
#include "standby.h"
#include "touch.h"

#include "pico/time.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* Square LED: HELD = press feedback; TOGGLE_ON = the glow while bend is on,
 * a little dimmer. First guess. */
#define SQUARE_LED_HELD_LEVEL 1.0f
#define SQUARE_LED_TOGGLE_ON_LEVEL 0.8f

/* Circle + square hold toggles MPE, edge-latched (fires once per hold). */
#define EXPRESSION_MPE_TOGGLE_HOLD_MS 2000u

/* Square held ALONE this long opens or closes the menu. Own timer and latch
 * (s_submenu_toggle_fired), separate from the MPE combo. */
#define EXPRESSION_SUBMENU_TOGGLE_HOLD_MS 1000u

/* Soft pulse on square while MPE is off (the non-default mode). Same
 * breathing shape as standby's deep-sleep pulse, kept as a separate copy.
 * First guess at pacing. */
#define MPE_DISABLED_PULSE_PERIOD_MS 3000.0f
#define MPE_DISABLED_PULSE_MIN 0.03f
#define MPE_DISABLED_PULSE_MAX 0.35f

/* Sentia brand magenta (as in the boot animation's final pulse). */
#define SENTIA_MAGENTA_R 1.0f
#define SENTIA_MAGENTA_G 0.0f
#define SENTIA_MAGENTA_B 1.0f

/* Unselected pads at half magenta, matching the scale picker. Unmeasured. */
#define SUBMENU_UNSELECTED_LEVEL 0.5f

/* Menu standard: the selected/active item is always bright pulsing white
 * (same shape as op_mode.c's scale picker, redefined per file). */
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

/* s_submenu_sticky: the menu is open (a 1 s hold until another, or a click);
 * s_submenu_visible: it shows this tick, what owns_pad_grid() reports. */
static bool s_submenu_sticky;
static bool s_submenu_visible;
static bool s_prev_pad_touched[TILES_NUM_PADS];

static bool s_circle_was_held;
static bool s_square_was_held;
/* Set once a long-hold action (MPE combo or sticky lock) fired during the
 * CURRENT square press, so its release isn't also read as a click. Reset
 * on a fresh press. */
static bool s_square_press_had_long_action;
/* Same for circle: its release after the MPE combo isn't a click that
 * closes a sticky menu. */
static bool s_circle_press_had_long_action;
static bool s_prev_minus_pressed;
static bool s_prev_plus_pressed;

/* SW1-SW4 edge tracking for dismissing a sticky menu (index 0-3 = button
 * 1-4). */
static bool s_prev_dismiss_btn[4];

static bool s_combo_was_held;
static uint32_t s_combo_hold_start_ms;
static bool s_mpe_toggle_fired;

static bool s_square_alone_was_held;
static uint32_t s_square_alone_hold_start_ms;
static bool s_submenu_toggle_fired;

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

/* Row 2: bend sensitivity (smaller = more). Default 0.065 from captured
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

/* The one path for every edit (pad tap or square's "-"/"+"). */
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
    printf("[expression_control] row %d column %u selected\n", (int)row, column);
}

/* Haptics and LED intensity have a real "off" (column 1); the others are
 * just least sensitive there. */
static bool row_column_is_off(submenu_row_t row, uint8_t column) {
    return (row == SUBMENU_ROW_HAPTICS || row == SUBMENU_ROW_LED_INTENSITY) && column == EXPRESSION_SUBMENU_MIN_COLUMN;
}

static void step_haptics_column(int8_t direction) {
    int new_column = (int)s_row_column[SUBMENU_ROW_HAPTICS] + (direction > 0 ? 1 : -1);
    if (new_column < (int)EXPRESSION_SUBMENU_MIN_COLUMN) {
        new_column = EXPRESSION_SUBMENU_MIN_COLUMN;
    }
    if (new_column > (int)EXPRESSION_SUBMENU_MAX_COLUMN) {
        new_column = EXPRESSION_SUBMENU_MAX_COLUMN;
    }
    apply_row(SUBMENU_ROW_HAPTICS, (uint8_t)new_column);
}

void tiles_expression_control_init(void) {
    for (uint8_t i = 0; i < EXPRESSION_SUBMENU_NUM_ROWS; i++) {
        s_row_column[i] = EXPRESSION_SUBMENU_DEFAULT_COLUMN;
    }
    s_row_column[SUBMENU_ROW_LED_INTENSITY] = LED_INTENSITY_DEFAULT_COLUMN;
    s_submenu_sticky = false;
    s_submenu_visible = false;
    s_circle_was_held = false;
    s_square_was_held = false;
    s_square_press_had_long_action = false;
    s_circle_press_had_long_action = false;
    s_prev_minus_pressed = false;
    s_prev_plus_pressed = false;
    for (uint8_t i = 0; i < 4u; i++) {
        s_prev_dismiss_btn[i] = false;
    }
    s_combo_was_held = false;
    s_mpe_toggle_fired = false;
    s_square_alone_was_held = false;
    s_submenu_toggle_fired = false;
    tiles_buttons_set_override_active(TILES_SQUARE_BUTTON_ID, true);
    /* Apply each row's default once, so haptics.c/expression.c/lighting.c
     * agree with the menu from boot (saved settings load after this). */
    apply_row(SUBMENU_ROW_HAPTICS, EXPRESSION_SUBMENU_DEFAULT_COLUMN);
    apply_row(SUBMENU_ROW_PITCH_BEND, EXPRESSION_SUBMENU_DEFAULT_COLUMN);
    apply_row(SUBMENU_ROW_AFTERTOUCH, EXPRESSION_SUBMENU_DEFAULT_COLUMN);
    apply_row(SUBMENU_ROW_LED_INTENSITY, LED_INTENSITY_DEFAULT_COLUMN);
}

/* ---- Deeper menus, from the Feel menu (expression_control.h) ----------- */
typedef enum {
    DEEP_NONE = 0,
    DEEP_EFFECTS, /* circle + square: the light effect while playing */
    DEEP_LAYOUTS, /* circle + triangle: melodic layouts */
} deep_menu_t;
#define DEEP_NUM_BUTTONS 6u /* SW1-SW6 (buttons.h) */
static deep_menu_t s_deep;
static bool s_deep_prev_touched[TILES_NUM_PADS];
static bool s_deep_prev_button[DEEP_NUM_BUTTONS];
/* A circle press that may open one: begun with the Feel menu up (or square
 * held), short, with square or triangle joining it. */
#define DEEP_COMBO_MAX_MS 800u
static bool s_deep_armed;
static uint32_t s_deep_circle_down_ms;
static bool s_deep_saw_square;
static bool s_deep_saw_triangle;

bool tiles_expression_control_owns_pad_grid(void) {
    return s_submenu_visible || s_deep != DEEP_NONE;
}

/* Shows/hides the menu: claims or releases the pad grid and, on entry,
 * seeds the touch tracker so a finger already resting on a pad isn't read
 * as a tap. */
static void set_submenu_visible(bool visible) {
    s_submenu_visible = visible;
    /* Closing hands the pads back: to op_mode, if its mode draws the whole
     * grid through standby, else to the normal looks. */
    tiles_lighting_set_standby_active(visible || tiles_op_mode_owns_pad_grid());
    if (visible) {
        for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
            s_prev_pad_touched[i] = tiles_touch_is_touched((uint8_t)(i + 1u));
        }
    }
    printf("[expression_control] sub-menu %s\n", visible ? "visible" : "hidden");
}

/* Opens a deeper menu in the Feel menu's place (it keeps the grid). Held
 * buttons and fingers aren't read as new. */
static bool s_preview_on;
static uint8_t s_preview_pad;

static void open_deep(deep_menu_t menu) {
    s_deep = menu;
    s_preview_pad = 0u;
    s_preview_on = false;
    s_submenu_sticky = false;
    s_submenu_visible = false;
    tiles_lighting_set_standby_active(true);
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        s_deep_prev_touched[i] = tiles_touch_is_touched((uint8_t)(i + 1u));
    }
    for (uint8_t b = 0; b < DEEP_NUM_BUTTONS; b++) {
        s_deep_prev_button[b] = tiles_button_is_pressed((uint8_t)(b + 1u));
    }
    s_square_press_had_long_action = true; /* its release is no click */
    s_circle_press_had_long_action = true;
    printf("[expression_control] deep menu %d\n", (int)menu);
}

static void close_deep(void) {
    s_deep = DEEP_NONE;
    tiles_lighting_set_standby_active(tiles_op_mode_owns_pad_grid());
    s_square_press_had_long_action = true;
    s_circle_press_had_long_action = true;
}

/* Light effects: pad 1 off, 2-6 white effects, 7-12 colour ones. Layouts:
 * pads 1-7 in note_map.h's order. A pad picks; any key closes. */
static bool deep_slot_valid(uint8_t pad) {
    return s_deep == DEEP_EFFECTS ? pad <= (uint8_t)TILES_FX_COUNT : pad <= (uint8_t)TILES_NUM_LAYOUTS;
}

static uint8_t deep_selected_pad(void) {
    return s_deep == DEEP_EFFECTS ? (uint8_t)(tiles_fx_get() + 1u) : (uint8_t)(tiles_note_map_get_layout() + 1u);
}

/* Each menu has its own colour so they can't be mixed up: the Feel menu
 * magenta, Light effects amber (its underglow and the Off pad), Layouts
 * cyan (its pads and underglow). */
static const float DEEP_EFFECTS_RGB[3] = {1.0f, 0.55f, 0.0f};
static const float DEEP_LAYOUTS_RGB[3] = {0.0f, 0.8f, 1.0f};

/* What an unpicked slot shows: the effect's character (white for the white
 * ones, its colour for the others, Off in amber), a layout in cyan, dark
 * empty. */
static void deep_slot_rgb(uint8_t pad, float rgb[3]) {
    static const float COLOURS[6][3] = {
        {1.0f, 0.0f, 1.0f},   /* Prism ripple */
        {0.58f, 0.67f, 0.98f}, /* Touch colour: Sentia blue */
        {0.35f, 0.0f, 1.0f},  /* Heatmap: violet */
        {1.0f, 0.6f, 0.15f},  /* Fireworks: amber */
        {0.3f, 0.6f, 1.0f},   /* Rise: sky */
        {0.0f, 0.9f, 0.78f},  /* Ink: teal */
    };
    rgb[0] = rgb[1] = rgb[2] = 0.0f;
    if (!deep_slot_valid(pad)) {
        return;
    }
    if (s_deep == DEEP_LAYOUTS) {
        rgb[0] = DEEP_LAYOUTS_RGB[0] * SUBMENU_UNSELECTED_LEVEL;
        rgb[1] = DEEP_LAYOUTS_RGB[1] * SUBMENU_UNSELECTED_LEVEL;
        rgb[2] = DEEP_LAYOUTS_RGB[2] * SUBMENU_UNSELECTED_LEVEL;
        return;
    }
    if (pad == 1u) {
        rgb[0] = DEEP_EFFECTS_RGB[0] * SUBMENU_UNSELECTED_LEVEL; /* off */
        rgb[1] = DEEP_EFFECTS_RGB[1] * SUBMENU_UNSELECTED_LEVEL;
        rgb[2] = DEEP_EFFECTS_RGB[2] * SUBMENU_UNSELECTED_LEVEL;
    } else if (pad <= (uint8_t)TILES_FX_WARMTH + 1u) {
        rgb[0] = rgb[1] = rgb[2] = 0.35f;
    } else {
        const float *c = COLOURS[pad - (uint8_t)TILES_FX_PRISM_RIPPLE - 1u];
        rgb[0] = c[0] * 0.5f;
        rgb[1] = c[1] * 0.5f;
        rgb[2] = c[2] * 0.5f;
    }
}

/* A resting finger previews the pad after DEEP_PREVIEW_DELAY_MS: Light
 * effects plays a short phrase over the whole grid, soft to hard, with
 * rests for the fades; Layouts shows the resting colours. A press picks;
 * lifting goes back unchanged. */
#define DEEP_PRESS_DEPTH TILES_EXPRESSION_MIN_STRIKE_DEPTH_DELTA
#define DEEP_PREVIEW_DELAY_MS 300u /* first guess */
#define DEEP_FRAME_WRITES 3u /* pads per scan (lighting.h: standby frame) */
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
/* s_preview_pad: the pad being touched (0 = none); s_preview_on: past the
 * delay, showing (declared above, for open_deep()). */
static uint32_t s_preview_touch_ms; /* when it was touched */
static tiles_fx_t s_demo_saved;      /* the effect in use, back on lift */
static uint32_t s_demo_start_ms;
static uint32_t s_demo_last_ms;      /* loop time already played up to */

static void preview_end(void) {
    if (s_preview_on && s_deep == DEEP_EFFECTS) {
        tiles_fx_set(s_demo_saved); /* also clears the demo's hits */
    }
    s_preview_pad = 0u;
    s_preview_on = false;
}

static void preview_start(uint32_t now_ms) {
    s_preview_on = true;
    if (s_deep == DEEP_EFFECTS) {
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

static void deep_pick(uint8_t pad) {
    if (s_deep == DEEP_EFFECTS) {
        tiles_fx_set((tiles_fx_t)(pad - 1u));
    } else {
        tiles_note_map_set_layout((tiles_melodic_layout_t)(pad - 1u));
    }
    tiles_haptics_trigger_click(pad, 100u);
    s_preview_pad = 0u;
    s_preview_on = false;
    close_deep();
}

static void handle_deep_menu(uint32_t now_ms) {
    for (uint8_t b = 0; b < DEEP_NUM_BUTTONS; b++) {
        bool pressed = tiles_button_is_pressed((uint8_t)(b + 1u));
        bool fresh = pressed && !s_deep_prev_button[b];
        s_deep_prev_button[b] = pressed;
        if (fresh) {
            preview_end();
            close_deep();
            return;
        }
    }
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        bool touched = tiles_touch_is_touched(pad);
        bool fresh = touched && !s_deep_prev_touched[pad - 1u];
        s_deep_prev_touched[pad - 1u] = touched;
        if (fresh && deep_slot_valid(pad) && pad != s_preview_pad) {
            preview_end();
            s_preview_pad = pad;
            s_preview_touch_ms = now_ms;
            tiles_haptics_trigger_touch_pulse(pad);
        }
    }
    float frame[TILES_NUM_PADS][3];
    if (s_preview_pad != 0u) {
        if (tiles_hall_get_depth(s_preview_pad) >= DEEP_PRESS_DEPTH) {
            deep_pick(s_preview_pad); /* pressed: this one */
            return;
        }
        if (!tiles_touch_is_touched(s_preview_pad)) {
            preview_end();
        } else if (!s_preview_on && now_ms - s_preview_touch_ms >= DEEP_PREVIEW_DELAY_MS) {
            preview_start(now_ms);
        }
    }
    if (s_preview_on) {
        if (s_deep == DEEP_EFFECTS) {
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
        } else {
            float *touched = frame[s_preview_pad - 1u];
            layout_preview_frame(frame);
            touched[0] = touched[1] = touched[2] = submenu_selected_pulse_level(now_ms) * 0.5f;
        }
        tiles_lighting_set_standby_frame(frame, DEEP_FRAME_WRITES);
        return;
    }
    float pulse = submenu_selected_pulse_level(now_ms);
    uint8_t selected = deep_selected_pad();
    for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
        deep_slot_rgb(pad, frame[pad - 1u]);
        if (pad == selected) {
            frame[pad - 1u][0] = frame[pad - 1u][1] = frame[pad - 1u][2] = pulse;
        }
    }
    tiles_lighting_set_standby_frame(frame, DEEP_FRAME_WRITES);
    const float *glow = s_deep == DEEP_EFFECTS ? DEEP_EFFECTS_RGB : DEEP_LAYOUTS_RGB;
    for (uint8_t i = 0; i < TILES_NUM_UNDERGLOW_ANCHORS; i++) {
        tiles_lighting_set_standby_underglow_rgb(i, glow[0], glow[1], glow[2]);
    }
}

/* MPE on/off (the circle+square combo). */
static void toggle_mpe_mode(void) {
    bool enabled = !tiles_expression_is_mpe_enabled();
    tiles_expression_set_mpe_enabled(enabled);
}

/* Reads touch directly (expression.c's strikes are suppressed meanwhile):
 * a new touch on a pad selects that column for its row. */
static void handle_submenu_taps(void) {
    for (uint8_t row = TILES_GRID_MIN_ROW + 1u; row <= TILES_GRID_MAX_ROW; row++) {
        for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
            uint8_t pad = board_pad_for_row_col(row, col);
            bool touched = tiles_touch_is_touched(pad);
            if (touched && !s_prev_pad_touched[pad - 1u]) {
                apply_row((submenu_row_t)(row - 1u), col);
            }
            s_prev_pad_touched[pad - 1u] = touched;
        }
    }
}

/* Tracks SW1-4 edges every tick, separate from acting on them, so a
 * button already down when the sticky menu appears isn't read as a new
 * press. True if any had a rising edge. */
static bool poll_dismiss_button_edge(void) {
    bool edge = false;
    for (uint8_t i = 0; i < 4u; i++) {
        bool pressed = tiles_button_is_pressed((uint8_t)(i + 1u));
        if (pressed && !s_prev_dismiss_btn[i]) {
            edge = true;
        }
        s_prev_dismiss_btn[i] = pressed;
    }
    return edge;
}

static void render_submenu(uint32_t now_ms) {
    bool blink_on = ((now_ms / OFF_INDICATOR_BLINK_PERIOD_MS) % 2u) == 0u;
    float pulse = submenu_selected_pulse_level(now_ms);

    for (uint8_t row = TILES_GRID_MIN_ROW + 1u; row <= TILES_GRID_MAX_ROW; row++) {
        submenu_row_t row_enum = (submenu_row_t)(row - 1u);
        uint8_t selected_col = selected_column(row_enum);
        bool off = row_column_is_off(row_enum, selected_col);
        for (uint8_t col = TILES_GRID_MIN_COL; col <= TILES_GRID_MAX_COL; col++) {
            uint8_t pad = board_pad_for_row_col(row, col);
            bool selected = (col == selected_col);
            if (selected && (!off || blink_on)) {
                /* Selected: bright pulsing white (menu standard). */
                tiles_lighting_set_standby_pad_rgb(pad, pulse, pulse, pulse);
            } else {
                /* Unselected pads and the off-blink's dim phase share the same dim
                 * magenta. */
                tiles_lighting_set_standby_pad_rgb(pad, SENTIA_MAGENTA_R * SUBMENU_UNSELECTED_LEVEL,
                                                    SENTIA_MAGENTA_G * SUBMENU_UNSELECTED_LEVEL,
                                                    SENTIA_MAGENTA_B * SUBMENU_UNSELECTED_LEVEL);
            }
        }
    }
    for (uint8_t i = 0; i < TILES_NUM_UNDERGLOW_ANCHORS; i++) {
        tiles_lighting_set_standby_underglow_rgb(i, 0.0f, 0.0f, 0.0f);
    }
}

/* Square held alone: "-"/"+" step the haptics row's column through
 * apply_row(). */
static void handle_square_shift_input(void) {
    bool minus = tiles_button_is_pressed(1u); /* SW1 "-" */
    bool plus = tiles_button_is_pressed(2u);  /* SW2 "+" */

    if (minus && !s_prev_minus_pressed) {
        step_haptics_column(-1);
    }
    if (plus && !s_prev_plus_pressed) {
        step_haptics_column(1);
    }

    s_prev_minus_pressed = minus;
    s_prev_plus_pressed = plus;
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

void tiles_expression_control_scan(void) {
    bool circle_held = tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID);
    bool square_held = tiles_button_is_pressed(TILES_SQUARE_BUTTON_ID);

    /* Asleep: leave square and circle to standby, or the menu would claim the
     * grid and square couldn't wake the board. */
    if (tiles_standby_is_active() || tiles_standby_is_deep_sleep()) {
        s_square_was_held = square_held;
        s_circle_was_held = circle_held;
        s_combo_was_held = circle_held && square_held;
        s_square_alone_was_held = square_held && !circle_held;
        return;
    }

    if (tiles_game_mode_is_active()) {
        /* A game uses square/circle as controls: keep edge tracking current and
         * leave the LED alone. The menu can't be visible here (game mode won't
         * enter while it is). */
        s_square_was_held = square_held;
        s_circle_was_held = circle_held;
        s_combo_was_held = circle_held && square_held;
        s_square_alone_was_held = square_held && !circle_held;
        return;
    }

    if (s_deep != DEEP_NONE) {
        /* A deeper menu has the grid until a pick or a button. */
        handle_deep_menu(to_ms_since_boot(get_absolute_time()));
        s_square_was_held = square_held;
        s_circle_was_held = circle_held;
        s_combo_was_held = circle_held && square_held;
        s_square_alone_was_held = square_held && !circle_held;
        s_deep_armed = false;
        return;
    }

    if (tiles_op_mode_has_menu_open()) {
        /* An op_mode menu or sub-view (step edit, pattern bank, a capture, a
         * pitch pick) has the grid: same as above. In the modes that draw the
         * whole grid otherwise, square still opens this menu. */
        s_square_was_held = square_held;
        s_circle_was_held = circle_held;
        s_combo_was_held = circle_held && square_held;
        s_square_alone_was_held = square_held && !circle_held;
        return;
    }

    /* Triangle + diamond also held = the game mode entry combo in progress.
     * Fingers never land or lift together, so moments where only circle and
     * square are down must not count as this module's gestures. */
    if (tiles_button_is_pressed(3u) && tiles_button_is_pressed(4u)) {
        s_square_was_held = square_held;
        s_circle_was_held = circle_held;
        s_combo_was_held = circle_held && square_held;
        s_square_alone_was_held = square_held && !circle_held;
        return;
    }

    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    /* Each combo must match its EXACT button set: circle+square with diamond
     * and triangle both UP. Otherwise debug mode's diamond+square+circle hold
     * (8 s) also fired this 2 s combo on the way. */
    bool combo_held = circle_held && square_held && !tiles_button_is_pressed(TILES_DIAMOND_BUTTON_ID) &&
                       !tiles_button_is_pressed(TILES_TRIANGLE_BUTTON_ID);
    bool square_alone_held = square_held && !circle_held;

    if (square_held && !s_square_was_held) {
        /* Fresh press: no long action yet, so a release is a click unless one
         * fires below. */
        s_square_press_had_long_action = false;
    }
    if (circle_held && !s_circle_was_held) {
        s_circle_press_had_long_action = false;
    }

    /* MPE toggle: circle+square held EXPRESSION_MPE_TOGGLE_HOLD_MS. */
    if (combo_held && !s_combo_was_held) {
        s_combo_hold_start_ms = now_ms;
        s_mpe_toggle_fired = false;
    }
    if (combo_held) {
        s_square_press_had_long_action = true;
        s_circle_press_had_long_action = true;
        if (!s_mpe_toggle_fired && (now_ms - s_combo_hold_start_ms) >= EXPRESSION_MPE_TOGGLE_HOLD_MS) {
            s_mpe_toggle_fired = true;
            toggle_mpe_mode();
        }
    }
    s_combo_was_held = combo_held;

    /* Deeper menus: a short circle press begun in the Feel menu (or with
     * square held to open it), joined by square (Light effects) or triangle
     * (Layouts). The MPE combo needs 2 s, so it never gets here. */
    bool triangle_held = tiles_button_is_pressed(TILES_TRIANGLE_BUTTON_ID);
    if (circle_held && !s_circle_was_held) {
        s_deep_armed = s_submenu_visible || square_held;
        s_deep_circle_down_ms = now_ms;
        s_deep_saw_square = square_held;
        s_deep_saw_triangle = triangle_held;
    } else if (circle_held && s_deep_armed) {
        s_deep_saw_square = s_deep_saw_square || square_held;
        s_deep_saw_triangle = s_deep_saw_triangle || triangle_held;
    } else if (!circle_held && s_circle_was_held && s_deep_armed) {
        s_deep_armed = false;
        if (now_ms - s_deep_circle_down_ms < DEEP_COMBO_MAX_MS && (s_deep_saw_triangle || s_deep_saw_square)) {
            open_deep(s_deep_saw_triangle ? DEEP_LAYOUTS : DEEP_EFFECTS);
            s_square_was_held = square_held;
            s_circle_was_held = circle_held;
            s_square_alone_was_held = square_held && !circle_held;
            return;
        }
    }

    /* Opening or closing the menu, and haptics shift: square held ALONE. The streak
     * restarts if circle joins. */
    if (square_alone_held && !s_square_alone_was_held) {
        s_square_alone_hold_start_ms = now_ms;
        s_submenu_toggle_fired = false;
    }
    if (square_alone_held) {
        if (!s_submenu_toggle_fired && (now_ms - s_square_alone_hold_start_ms) >= EXPRESSION_SUBMENU_TOGGLE_HOLD_MS) {
            s_submenu_toggle_fired = true;
            s_square_press_had_long_action = true;
            s_submenu_sticky = !s_submenu_sticky;
            printf("[expression_control] sub-menu open=%d\n", (int)s_submenu_sticky);
        }
        handle_square_shift_input();
    }
    s_square_alone_was_held = square_alone_held;

    if (!square_held && s_square_was_held && !s_square_press_had_long_action) {
        /* A real click: closes a sticky menu, else it's the mode's (op_mode.h)
         * or toggles pitch bend. */
        if (s_submenu_sticky) {
            s_submenu_sticky = false;
        } else if (!tiles_op_mode_handle_square_click()) {
            tiles_expression_toggle_pitch_bend();
        }
    }

    if (!circle_held && s_circle_was_held && !s_circle_press_had_long_action && s_submenu_sticky) {
        /* A circle click always closes a sticky menu (nothing competes). */
        s_submenu_sticky = false;
    }

    /* SW1-4 close a sticky menu, but only while square isn't held (then
     * "-"/"+" adjust haptics instead). Cleared before the visibility update so
     * it applies this tick. */
    bool dismiss_edge = poll_dismiss_button_edge();
    if (s_submenu_sticky && !square_alone_held && dismiss_edge && !circle_held) { /* circle + triangle: Layouts */
        s_submenu_sticky = false;
    }

    bool submenu_should_be_visible = s_submenu_sticky;
    if (submenu_should_be_visible != s_submenu_visible) {
        set_submenu_visible(submenu_should_be_visible);
    }
    if (s_submenu_visible) {
        handle_submenu_taps();
        render_submenu(now_ms);
    }

    render_square_led(square_held, combo_held, now_ms);

    s_square_was_held = square_held;
    s_circle_was_held = circle_held;
}
