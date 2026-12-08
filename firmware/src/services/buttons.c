#include "buttons.h"

#include "board_pins.h"
#include "controls.h"
#include "pca9685.h"
#include "power.h"
#if TILES_BOARD_FIRST_EDITION
#include "tca9555.h"
#endif

#include "hardware/gpio.h"
#include "pico/time.h"

#include <math.h>

#define NUM_BUTTONS 6u
#define DEBOUNCE_MS 10u /* handoff scheduler_defaults: button_debounce_ms */

typedef struct {
    uint8_t input;         /* Rev A0: its GPIO; First Edition: its TCA9555 port-0 bit */
    uint8_t pca9685_addr;  /* 0: no LED */
    uint8_t pca9685_channel;
} button_route_t;

/* Left to right: "-", "+", triangle, diamond, square, circle. */
#if TILES_BOARD_FIRST_EDITION
/* first-edition.md, "Physical controls": the sixth is the encoder's push,
 * its light the shift pixel (shift_light.c). */
static const button_route_t s_button_routes[NUM_BUTTONS] = {
    {TILES_KEYS_BIT_MINUS, TILES_I2C1_ADDR_HAPTIC_PCA9685_1, 1u},
    {TILES_KEYS_BIT_PLUS, TILES_I2C1_ADDR_HAPTIC_PCA9685_1, 0u},
    {TILES_KEYS_BIT_TRIANGLE, TILES_I2C1_ADDR_HAPTIC_PCA9685_2, 2u},
    {TILES_KEYS_BIT_DIAMOND, TILES_I2C1_ADDR_HAPTIC_PCA9685_2, 3u},
    {TILES_KEYS_BIT_SENTIA, TILES_I2C1_ADDR_HAPTIC_PCA9685_2, 4u},
    {TILES_KEYS_BIT_SHIFT, 0u, 0u},
};
static tiles_tca9555_t s_keys;
static uint8_t s_keys_pins = 0xFFu; /* port 0 as last read: all up */
static uint32_t s_keys_read_fails;
static bool s_wheel_raw, s_wheel_down, s_jack_raw, s_jack;
static uint32_t s_wheel_change_ms, s_jack_change_ms;
#define JACK_DEBOUNCE_MS 50u
#else
/* The handoff's buttons table. */
static const button_route_t s_button_routes[NUM_BUTTONS] = {
    {TILES_GPIO_SW1_LEFT_CAPSULE, TILES_I2C1_ADDR_HAPTIC_PCA9685_1, 0u},
    {TILES_GPIO_SW2_RIGHT_CAPSULE, TILES_I2C1_ADDR_HAPTIC_PCA9685_1, 1u},
    {TILES_GPIO_SW3_TRIANGLE, TILES_I2C1_ADDR_HAPTIC_PCA9685_2, 2u},
    {TILES_GPIO_SW4_DIAMOND, TILES_I2C1_ADDR_HAPTIC_PCA9685_2, 3u},
    {TILES_GPIO_SW5_SQUARE, TILES_I2C1_ADDR_HAPTIC_PCA9685_2, 4u},
    {TILES_GPIO_SW6_CIRCLE, TILES_I2C1_ADDR_HAPTIC_PCA9685_2, 5u},
};
#endif

/* A key, raw (active low): its GPIO, or its bit of the port last read. */
static bool raw_down(uint8_t index) {
#if TILES_BOARD_FIRST_EDITION
    return (s_keys_pins & (1u << s_button_routes[index].input)) == 0u;
#else
    return !gpio_get(s_button_routes[index].input);
#endif
}

static tiles_pca9685_t s_pca1; /* TILES_I2C1_ADDR_HAPTIC_PCA9685_1 */
static tiles_pca9685_t s_pca2; /* TILES_I2C1_ADDR_HAPTIC_PCA9685_2 */
static bool s_raw_pressed[NUM_BUTTONS];
static bool s_debounced[NUM_BUTTONS];
static uint32_t s_last_change_ms[NUM_BUTTONS];
static bool s_standby_active;
static bool s_override_active[NUM_BUTTONS];

/* Shared with services/haptics.c (see buttons.h). */
tiles_pca9685_t *tiles_buttons_pca9685_for_addr(uint8_t addr) {
    if (addr == TILES_I2C1_ADDR_HAPTIC_PCA9685_1) {
        return &s_pca1;
    }
    if (addr == TILES_I2C1_ADDR_HAPTIC_PCA9685_2) {
        return &s_pca2;
    }
    return NULL;
}

/* What each LED's channel was last set to, so an unchanged level costs no
 * I2C: modes redraw every LED every pass, and each write is 4 register
 * transactions on the bus the Hall sensors and haptics share. Codes: PWM
 * off_count 1-4094, or LED_CODE_DARK / LED_CODE_LIT; LED_CODE_UNKNOWN after
 * the PCA9685s are (re)initialised. */
#define LED_CODE_UNKNOWN (-1)
#define LED_CODE_DARK 5000
#define LED_CODE_LIT 5001
static int16_t s_led_code[NUM_BUTTONS];

/* The level each LED was last asked for (0..1, before the intensity), by
 * whichever owner drew it, and the LED intensity (Feel menu row 4) applied
 * on top: changing the intensity redraws every LED from these, without
 * waiting for owners that only draw on change. */
static float s_led_requested[NUM_BUTTONS];
static float s_led_intensity = 1.0f;

static void forget_led_codes(void) {
    for (uint8_t i = 0; i < NUM_BUTTONS; i++) {
        s_led_code[i] = LED_CODE_UNKNOWN;
    }
}

static void write_led_full(uint8_t index, bool lit) {
    tiles_pca9685_t *pca = tiles_buttons_pca9685_for_addr(s_button_routes[index].pca9685_addr); /* NULL: no LED */
    int16_t code = lit ? LED_CODE_LIT : LED_CODE_DARK;
    if (pca == NULL || s_led_code[index] == code) {
        return;
    }
    /* Active low: lit = pin low = "full off"; dark = pin high = "full on". */
    if (tiles_pca9685_set_channel_full(pca, s_button_routes[index].pca9685_channel, !lit)) {
        s_led_code[index] = code;
    } else {
        s_led_code[index] = LED_CODE_UNKNOWN;
    }
}

/* The button LEDs have no power ceiling of their own, and at full PWM they
 * outshine the pads, which top out at the power mode's ceiling (50% on
 * USB, 90% on 12 V; lighting.c). They follow the same ceiling, times
 * BUTTON_LED_MATCH (a first guess: a small cap concentrates the light a
 * pad spreads). */
#define BUTTON_LED_MATCH 0.8f

static float button_led_scale(void) {
    return BUTTON_LED_MATCH * (float)tiles_power_get_state().led_brightness_ceiling_percent / 100.0f;
}

/* Smooth brightness via 12-bit PWM. With on_count=0, off_count is how long
 * the pin stays HIGH, and these LEDs are active low (high = dark), so
 * off_count = (1 - level) * 4095. Exact 0.0/1.0 use the full on/off bits,
 * avoiding the datasheet's on_count==off_count ambiguity. */
static void write_led_level(uint8_t index, float level_0_to_1) {
    tiles_pca9685_t *pca = tiles_buttons_pca9685_for_addr(s_button_routes[index].pca9685_addr);
    if (pca == NULL) {
        return;
    }
    if (level_0_to_1 < 0.0f) {
        level_0_to_1 = 0.0f;
    }
    if (level_0_to_1 > 1.0f) {
        level_0_to_1 = 1.0f;
    }
    level_0_to_1 *= button_led_scale();

    /* 256 steps, even to the eye (in square-root space): fine at the dim
     * end, where each step shows, coarse where it doesn't, and a slow pulse
     * still changes the code (and writes) less often than every pass. */
    float q = (float)(int)(sqrtf(level_0_to_1) * 255.0f + 0.5f) / 255.0f;
    level_0_to_1 = q * q;

    if (level_0_to_1 <= 0.0f) {
        write_led_full(index, false); /* dark */
        return;
    }
    if (level_0_to_1 >= 1.0f) {
        write_led_full(index, true); /* fully lit */
        return;
    }

    uint16_t off_count = (uint16_t)((1.0f - level_0_to_1) * 4095.0f);
    if (off_count < 1u) {
        off_count = 1u;
    }
    if (off_count > 4094u) {
        off_count = 4094u;
    }
    if (s_led_code[index] == (int16_t)off_count) {
        return;
    }
    uint8_t channel = s_button_routes[index].pca9685_channel;
    s_led_code[index] = tiles_pca9685_set_pwm(pca, channel, 0u, off_count) ? (int16_t)off_count : LED_CODE_UNKNOWN;
}

/* Every LED change goes through these two: they remember the request and
 * write it scaled by the LED intensity. */
static void set_button_led_level(uint8_t index, float level_0_to_1) {
    level_0_to_1 = level_0_to_1 < 0.0f ? 0.0f : (level_0_to_1 > 1.0f ? 1.0f : level_0_to_1);
    s_led_requested[index] = level_0_to_1;
    write_led_level(index, level_0_to_1 * s_led_intensity);
}

static void set_button_led(uint8_t index, bool lit) {
    set_button_led_level(index, lit ? 1.0f : 0.0f);
}

void tiles_buttons_set_led_intensity(float intensity_0_to_1) {
    intensity_0_to_1 = intensity_0_to_1 < 0.0f ? 0.0f : (intensity_0_to_1 > 1.0f ? 1.0f : intensity_0_to_1);
    if (intensity_0_to_1 == s_led_intensity) {
        return;
    }
    s_led_intensity = intensity_0_to_1;
    for (uint8_t i = 0; i < NUM_BUTTONS; i++) {
        write_led_level(i, s_led_requested[i] * s_led_intensity);
    }
}

static void refresh_all_button_leds(void) {
    for (uint8_t i = 0; i < NUM_BUTTONS; i++) {
        if (s_override_active[i]) {
            /* Owned by an override controller; it repaints its own LED. */
            continue;
        }
        set_button_led(i, s_debounced[i]);
    }
}

void tiles_buttons_resync_pca9685(void) {
    /* Return values ignored, as at boot: there is no fallback, and a failure
     * was already reported at init. */
    (void)tiles_pca9685_init(&s_pca1, i2c1, TILES_I2C1_ADDR_HAPTIC_PCA9685_1);
    (void)tiles_pca9685_init(&s_pca2, i2c1, TILES_I2C1_ADDR_HAPTIC_PCA9685_2);
    forget_led_codes(); /* init changed every channel behind the cache */
    /* Init set every channel "full off" (lit here): put every LED back as it
     * was last asked for, then the default-mode ones from their buttons. */
    for (uint8_t i = 0; i < NUM_BUTTONS; i++) {
        write_led_level(i, s_led_requested[i] * s_led_intensity);
    }
    refresh_all_button_leds();
}

#define PCA_CHECK_INTERVAL_MS 250u
static uint32_t s_pca_next_check_ms;
static tiles_buttons_pca_health_t s_pca_health;

bool tiles_buttons_check_pca9685(uint32_t now_ms) {
    if ((int32_t)(now_ms - s_pca_next_check_ms) < 0) {
        return false;
    }
    s_pca_next_check_ms = now_ms + PCA_CHECK_INTERVAL_MS;
    tiles_pca9685_t *chips[2] = {&s_pca1, &s_pca2};
    bool asleep = false;
    for (uint8_t i = 0; i < 2u; i++) {
        uint8_t mode1;
        if (!tiles_pca9685_read_mode1(chips[i], &mode1)) {
            s_pca_health.read_fails++;
            continue;
        }
        s_pca_health.mode1[i] = mode1;
        asleep = asleep || (mode1 & TILES_PCA9685_MODE1_SLEEP) != 0u;
    }
    if (!asleep) {
        return false;
    }
    s_pca_health.resets++;
    tiles_buttons_resync_pca9685();
    return true;
}

tiles_buttons_pca_health_t tiles_buttons_pca_health(void) {
    return s_pca_health;
}

bool tiles_buttons_init(void) {
    bool ok = tiles_pca9685_init(&s_pca1, i2c1, TILES_I2C1_ADDR_HAPTIC_PCA9685_1);
    ok = tiles_pca9685_init(&s_pca2, i2c1, TILES_I2C1_ADDR_HAPTIC_PCA9685_2) && ok;
#if TILES_BOARD_FIRST_EDITION
    ok = tiles_tca9555_init(&s_keys, i2c1, TILES_I2C1_ADDR_KEYS_TCA9555) && ok;
    s_keys_pins = 0xFFu;
    (void)tiles_tca9555_read_port0(&s_keys, &s_keys_pins);
#endif
    forget_led_codes();

    /* Init set every channel "full off", which lights these active-low LEDs:
     * turn them dark. */
    for (uint8_t i = 0; i < NUM_BUTTONS; i++) {
        set_button_led(i, false);
        s_raw_pressed[i] = false;
        s_debounced[i] = false;
        s_last_change_ms[i] = 0;
        s_override_active[i] = false;
    }
    s_standby_active = false;

    return ok;
}

void tiles_buttons_scan(void) {
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
#if TILES_BOARD_FIRST_EDITION
    /* One read a pass (~70 us at 400 kHz); a failed one keeps the last. */
    uint8_t pins;
    if (tiles_tca9555_read_port0(&s_keys, &pins)) {
        s_keys_pins = pins;
    } else {
        s_keys_read_fails++;
    }
    bool wheel = (s_keys_pins & (1u << TILES_KEYS_BIT_WHEEL)) == 0u;
    if (wheel != s_wheel_raw) {
        s_wheel_raw = wheel;
        s_wheel_change_ms = now_ms;
    } else if (wheel != s_wheel_down && now_ms - s_wheel_change_ms >= DEBOUNCE_MS) {
        s_wheel_down = wheel;
        tiles_controls_press(TILES_CONTROL_WHEEL, wheel);
    }
    bool jack = (s_keys_pins & (1u << TILES_KEYS_BIT_JACK)) != 0u;
    if (jack != s_jack_raw) {
        s_jack_raw = jack;
        s_jack_change_ms = now_ms;
    } else if (jack != s_jack && now_ms - s_jack_change_ms >= JACK_DEBOUNCE_MS) {
        s_jack = jack;
    }
#endif

    for (uint8_t i = 0; i < NUM_BUTTONS; i++) {
        bool raw_pressed = raw_down(i); /* active low */

        if (raw_pressed != s_raw_pressed[i]) {
            s_raw_pressed[i] = raw_pressed;
            s_last_change_ms[i] = now_ms;
        } else if (raw_pressed != s_debounced[i] && (now_ms - s_last_change_ms[i]) >= DEBOUNCE_MS) {
            s_debounced[i] = raw_pressed;
            /* Press tracking always runs (standby needs wake presses, overridden
             * buttons still report presses); only the LED write is suppressed. */
            if (!s_standby_active && !s_override_active[i]) {
                set_button_led(i, s_debounced[i]);
            }
        }
    }
}

bool tiles_button_raw_pressed(uint8_t button_id) {
    if (button_id < 1u || button_id > NUM_BUTTONS) {
        return false;
    }
#if TILES_BOARD_FIRST_EDITION
    uint8_t pins;
    if (tiles_tca9555_read_port0(&s_keys, &pins)) {
        s_keys_pins = pins;
    }
#endif
    return raw_down((uint8_t)(button_id - 1u));
}

bool tiles_buttons_jack_sense(void) {
#if TILES_BOARD_FIRST_EDITION
    return s_jack;
#else
    return false;
#endif
}

uint32_t tiles_buttons_keys_read_fails(void) {
#if TILES_BOARD_FIRST_EDITION
    return s_keys_read_fails;
#else
    return 0u;
#endif
}

float tiles_button_led_level(uint8_t button_id) {
    if (button_id < 1u || button_id > NUM_BUTTONS) {
        return 0.0f;
    }
    return s_led_requested[button_id - 1u] * s_led_intensity;
}

bool tiles_button_is_pressed(uint8_t button_id) {
    if (button_id < 1u || button_id > NUM_BUTTONS) {
        return false;
    }
    return s_debounced[button_id - 1u];
}

void tiles_buttons_set_standby_active(bool active) {
    s_standby_active = active;
    if (!active) {
        refresh_all_button_leds();
    }
}

void tiles_buttons_set_standby_led(uint8_t button_id, float level_0_to_1) {
    if (!s_standby_active || button_id < 1u || button_id > NUM_BUTTONS) {
        return;
    }
    set_button_led_level((uint8_t)(button_id - 1u), level_0_to_1);
}

void tiles_buttons_set_override_active(uint8_t button_id, bool active) {
    if (button_id < 1u || button_id > NUM_BUTTONS) {
        return;
    }
    uint8_t index = (uint8_t)(button_id - 1u);
    s_override_active[index] = active;
    if (!active) {
        /* Repaint now: scan only writes on edges. */
        set_button_led(index, s_debounced[index]);
    }
}

void tiles_buttons_set_override_led(uint8_t button_id, float level_0_to_1) {
    if (button_id < 1u || button_id > NUM_BUTTONS || !s_override_active[button_id - 1u]) {
        return;
    }
    /* Ignored during standby, which redraws every button each frame; see
     * tiles_buttons_set_override_led() in buttons.h. */
    if (s_standby_active) {
        return;
    }
    set_button_led_level((uint8_t)(button_id - 1u), level_0_to_1);
}
