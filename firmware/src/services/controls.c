#include "controls.h"

#include "board_layout.h"
#include "board_pins.h"
#include "buttons.h"
#include "standby.h"

#include "pico/time.h"

#if TILES_BOARD_FIRST_EDITION
#include "quadrature.h"

#include "hardware/adc.h"

/* Quarter steps a detent: the encoder's 30 detents on 15 pulses
 * (first-edition.md). Clockwise is positive. */
#define QUARTERS_A_DETENT 2u
#define ENC_SIGN 1
/* The knob's smoothing (a pass is ~2 ms) and the change that counts. */
#define KNOB_SMOOTHING 0.08f
#define KNOB_DEADBAND 0.004f

static tiles_quadrature_t s_enc_q;
static float s_knob_smooth;
/* Where the knob stood when the computer set the volume: that holds until
 * the knob is turned. Under 0: the knob's. */
static float s_knob_left = -1.0f;
#define KNOB_TAKES 0.03f
static int32_t s_enc_total;
static bool s_enc_ok;
#endif

/* A second click on the push within this is the metronome (a guess, to
 * try on the board: standalone-recorder.md, open question 4). */
#define DOUBLE_MS 300u
/* Held longer, the push was shift that nothing came of (first guess). */
#define CLICK_MS 350u

static int16_t s_turns[TILES_CONTROL_COUNT];
static bool s_push_computer, s_push_key; /* the computer's push, the key's (circle / the encoder's) */
static bool s_metronome, s_push_used, s_clicked_once;
static uint32_t s_click_ms;
static bool s_click, s_click_void; /* a click to take; this push can't be one */
static uint32_t s_push_ms;
static float s_volume = 1.0f;

static bool push_held(void) {
    return s_push_computer || s_push_key;
}

/* The push went down or up (from either source). */
static void push_edge(bool was_held, bool down) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (down && !was_held) {
        s_push_used = false;
        s_push_ms = now;
        s_click_void = tiles_standby_is_active() || tiles_standby_is_deep_sleep(); /* it only wakes */
    }
    if (was_held && !push_held() && !s_push_used) {
        s_click = !s_click_void && now - s_push_ms < CLICK_MS;
        if (s_clicked_once && now - s_click_ms < DOUBLE_MS) {
            s_metronome = true;
            s_clicked_once = false;
        } else {
            s_clicked_once = true;
            s_click_ms = now;
        }
    }
}

void tiles_controls_init(void) {
#if TILES_BOARD_FIRST_EDITION
    s_enc_ok = tiles_quadrature_init(&s_enc_q, TILES_GPIO_SHIFT_A, QUARTERS_A_DETENT, ENC_SIGN);
    adc_gpio_init(TILES_GPIO_VOLUME_ADC);
    adc_select_input(TILES_VOLUME_ADC_CHANNEL);
    s_knob_smooth = (float)adc_read() / 4095.0f;
    s_volume = s_knob_smooth;
#endif
}

void tiles_controls_poll(void) {
#if TILES_BOARD_FIRST_EDITION
    int16_t e = tiles_quadrature_take(&s_enc_q);
    if (e != 0) {
        s_enc_total += e;
        tiles_controls_turn(TILES_CONTROL_ENC, e);
    }
    adc_select_input(TILES_VOLUME_ADC_CHANNEL);
    s_knob_smooth += ((float)adc_read() / 4095.0f - s_knob_smooth) * KNOB_SMOOTHING;
    float moved = s_knob_smooth - s_knob_left;
    bool holds = s_knob_left >= 0.0f && moved < KNOB_TAKES && moved > -KNOB_TAKES;
    s_knob_left = holds ? s_knob_left : -1.0f;
    float d = s_knob_smooth - s_volume;
    if (!holds && (d > KNOB_DEADBAND || d < -KNOB_DEADBAND || s_knob_smooth < 0.005f || s_knob_smooth > 0.995f)) {
        s_volume = s_knob_smooth < 0.005f ? 0.0f : s_knob_smooth > 0.995f ? 1.0f : s_knob_smooth;
    }
#endif
    bool key = tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID);
    if (key != s_push_key) {
        bool was = push_held();
        s_push_key = key;
        push_edge(was, key);
    }
    for (uint8_t b = 1u; b <= TILES_NUM_FUNCTION_BUTTONS && push_held(); b++) {
        if (b != TILES_CIRCLE_BUTTON_ID && tiles_button_is_pressed(b)) {
            s_push_used = true; /* a key joined the push: shift */
        }
    }
}

void tiles_controls_turn(uint8_t control, int16_t detents) {
    if (control >= TILES_CONTROL_COUNT) {
        return;
    }
    int32_t t = s_turns[control] + detents;
    s_turns[control] = (int16_t)(t > 1000 ? 1000 : t < -1000 ? -1000 : t);
    if (push_held()) {
        s_push_used = true; /* a turn while the push is held: a combo, not a click */
    }
}

void tiles_controls_press(uint8_t control, bool down) {
    if (control != TILES_CONTROL_ENC) {
        return;
    }
    bool was = push_held();
    s_push_computer = down;
    push_edge(was, down);
}

void tiles_controls_set_volume(float knob) {
    s_volume = knob < 0.0f ? 0.0f : knob > 1.0f ? 1.0f : knob;
#if TILES_BOARD_FIRST_EDITION
    s_knob_left = s_knob_smooth;
#endif
}

int16_t tiles_controls_take_turns(uint8_t control) {
    if (control >= TILES_CONTROL_COUNT) {
        return 0;
    }
    int16_t t = s_turns[control];
    s_turns[control] = 0;
    return t;
}

bool tiles_controls_shift(void) {
    return push_held();
}

void tiles_controls_shift_used(void) {
    if (push_held()) {
        s_push_used = true;
    }
}

bool tiles_controls_take_click(void) {
    bool c = s_click;
    s_click = false;
    return c;
}

void tiles_controls_click_used(void) {
    s_clicked_once = s_metronome = false;
}

void tiles_controls_void_click(void) {
    s_click = false;
    s_click_void = s_click_void || push_held();
}

bool tiles_controls_take_metronome(void) {
    bool m = s_metronome;
    s_metronome = false;
    return m;
}

float tiles_controls_volume(void) {
    return s_volume;
}

void tiles_controls_raw(int32_t *enc, bool *enc_ok) {
#if TILES_BOARD_FIRST_EDITION
    *enc = s_enc_total;
    *enc_ok = s_enc_ok;
#else
    *enc = 0;
    *enc_ok = false;
#endif
}
