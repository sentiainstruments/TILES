#include "controls.h"

#include "board_layout.h"
#include "board_pins.h"
#include "buttons.h"

#include "pico/time.h"

#if TILES_BOARD_FIRST_EDITION
#include "quadrature.h"

#include "hardware/adc.h"

/* Quarter steps a detent: the encoder's 30 detents on 15 pulses, the
 * wheel's 12 on 6 (first-edition.md); the direction is a guess until the
 * board is turned by hand. */
#define QUARTERS_A_DETENT 2u
#define ENC_SIGN 1
#define WHEEL_SIGN 1
/* The knob's smoothing (a pass is ~2 ms) and the change that counts. */
#define KNOB_SMOOTHING 0.08f
#define KNOB_DEADBAND 0.004f

static tiles_quadrature_t s_enc_q, s_wheel_q;
static float s_knob_smooth;
static int32_t s_enc_total, s_wheel_total;
static bool s_enc_ok, s_wheel_ok;
#endif

/* A second click on the push within this is the metronome (a guess, to
 * try on the board: standalone-recorder.md, open question 4). */
#define DOUBLE_MS 300u

static int16_t s_turns[TILES_CONTROL_COUNT];
static bool s_held[TILES_CONTROL_COUNT], s_clicked[TILES_CONTROL_COUNT];
static bool s_push_computer, s_push_key; /* the computer's push, the key's (circle / the encoder's) */
static bool s_metronome, s_push_used, s_clicked_once;
static uint32_t s_click_ms;
static float s_volume = 1.0f;

static bool push_held(void) {
    return s_push_computer || s_push_key;
}

/* The push went down or up (from either source). */
static void push_edge(bool was_held, bool down) {
    if (down && !was_held) {
        s_push_used = false;
    }
    if (was_held && !push_held() && !s_push_used) {
        uint32_t now = to_ms_since_boot(get_absolute_time());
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
    s_wheel_ok = tiles_quadrature_init(&s_wheel_q, TILES_GPIO_SCROLL_A, QUARTERS_A_DETENT, WHEEL_SIGN);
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
    int16_t w = tiles_quadrature_take(&s_wheel_q);
    if (w != 0) {
        s_wheel_total += w;
        tiles_controls_turn(TILES_CONTROL_WHEEL, w);
    }
    adc_select_input(TILES_VOLUME_ADC_CHANNEL);
    s_knob_smooth += ((float)adc_read() / 4095.0f - s_knob_smooth) * KNOB_SMOOTHING;
    float d = s_knob_smooth - s_volume;
    if (d > KNOB_DEADBAND || d < -KNOB_DEADBAND || s_knob_smooth < 0.005f || s_knob_smooth > 0.995f) {
        s_volume = s_knob_smooth < 0.005f ? 0.0f : s_knob_smooth > 0.995f ? 1.0f : s_knob_smooth;
    }
#endif
    bool key = tiles_button_is_pressed(TILES_CIRCLE_BUTTON_ID);
    if (key != s_push_key) {
        bool was = push_held();
        s_push_key = key;
        push_edge(was, key);
    }
    s_held[TILES_CONTROL_ENC] = push_held();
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
    if (control >= TILES_CONTROL_COUNT) {
        return;
    }
    if (control == TILES_CONTROL_ENC) {
        bool was = push_held();
        s_push_computer = down;
        push_edge(was, down);
        s_held[control] = push_held();
        return;
    }
    if (s_held[control] && !down) {
        s_clicked[control] = true;
    }
    s_held[control] = down;
}

void tiles_controls_set_volume(float knob) {
    s_volume = knob < 0.0f ? 0.0f : knob > 1.0f ? 1.0f : knob;
}

int16_t tiles_controls_take_turns(uint8_t control) {
    if (control >= TILES_CONTROL_COUNT) {
        return 0;
    }
    int16_t t = s_turns[control];
    s_turns[control] = 0;
    return t;
}

bool tiles_controls_take_click(uint8_t control) {
    if (control >= TILES_CONTROL_COUNT) {
        return false;
    }
    bool c = s_clicked[control];
    s_clicked[control] = false;
    return c;
}

bool tiles_controls_held(uint8_t control) {
    return control < TILES_CONTROL_COUNT && s_held[control];
}

bool tiles_controls_shift(void) {
    return push_held();
}

void tiles_controls_shift_used(void) {
    if (push_held()) {
        s_push_used = true;
    }
}

bool tiles_controls_take_metronome(void) {
    bool m = s_metronome;
    s_metronome = false;
    return m;
}

float tiles_controls_volume(void) {
    return s_volume;
}

void tiles_controls_raw(int32_t *enc, int32_t *wheel, bool *enc_ok, bool *wheel_ok) {
#if TILES_BOARD_FIRST_EDITION
    *enc = s_enc_total;
    *wheel = s_wheel_total;
    *enc_ok = s_enc_ok;
    *wheel_ok = s_wheel_ok;
#else
    *enc = *wheel = 0;
    *enc_ok = *wheel_ok = false;
#endif
}
