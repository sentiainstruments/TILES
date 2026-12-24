#include "shift_light.h"

#include "board_layout.h"
#include "board_pins.h"
#include "buttons.h"
#include "controls.h"
#include "deck.h"
#include "device_mode.h"
#include "lighting.h"
#include "midi_clock.h"
#include "op_mode.h"
#include "standby.h"

#include <math.h>

#define DIM 0.25f           /* its level at full: a glow, not a lamp */
#define BEAT_PULSES 3u      /* of the 24 a beat: the flash */
#define FLASH_MS 70u        /* the same without a running clock (a count-in) */
#define BETWEEN 0.12f       /* between flashes, of the flash */
#define SLEEP_PERIOD_MS 3000u
#define SLEEP_STEP_MS 33u   /* the pulse moves at ~30 Hz: each change is a chain write */

typedef struct {
    float r, g, b;
} rgb_t;

static const rgb_t k_white = {1.0f, 1.0f, 1.0f};
static const rgb_t k_orange = {1.0f, 0.45f, 0.0f};
static const rgb_t k_red = {1.0f, 0.0f, 0.0f};
static const rgb_t k_green = {0.0f, 1.0f, 0.0f};
static const rgb_t k_magenta = {1.0f, 0.0f, 1.0f}; /* Sentia magenta, #ff00ff */

static uint32_t s_rgb;
#if !TILES_BOARD_FIRST_EDITION
static bool s_owning_circle;
#endif

static bool on_beat(uint32_t now_ms) {
    if (tiles_midi_clock_is_running()) {
        uint32_t song = tiles_midi_clock_song_pulse();
        return (tiles_device_mode_is_standalone() ? tiles_deck_mode_since_beat(song) : song % 24u) < BEAT_PULSES;
    }
    uint32_t beat = (uint32_t)tiles_midi_clock_get_ms_per_beat();
    return beat > 0u && now_ms % beat < FLASH_MS;
}

void tiles_shift_light_update(uint32_t now_ms) {
    bool standalone = tiles_device_mode_is_standalone();
    bool waiting = false;
    bool recording = standalone && tiles_deck_mode_recording(&waiting);
    bool beat = on_beat(now_ms);
    rgb_t c = {0.0f, 0.0f, 0.0f};
    float level = 0.0f;
    if (tiles_controls_shift()) {
        c = k_white;
        level = 1.0f;
    } else if (recording) {
        c = waiting ? k_orange : k_red;
        level = beat ? 1.0f : BETWEEN;
    } else if (tiles_midi_clock_is_running() || (standalone && tiles_deck_mode_playing()) ||
               tiles_op_mode_tempo_showing(now_ms)) {
        c = k_green;
        level = beat ? 1.0f : BETWEEN;
    } else if (tiles_standby_is_active() || tiles_standby_is_deep_sleep()) {
        c = k_magenta;
        uint32_t t = now_ms / SLEEP_STEP_MS * SLEEP_STEP_MS;
        level = 0.5f - 0.5f * cosf(6.2831853f * (float)(t % SLEEP_PERIOD_MS) / (float)SLEEP_PERIOD_MS);
    }
    uint8_t r = (uint8_t)(c.r * level * 255.0f + 0.5f);
    uint8_t g = (uint8_t)(c.g * level * 255.0f + 0.5f);
    uint8_t b = (uint8_t)(c.b * level * 255.0f + 0.5f);
    s_rgb = (uint32_t)r << 16 | (uint32_t)g << 8 | b;
#if TILES_BOARD_FIRST_EDITION
    tiles_lighting_set_shift_light((uint8_t)(r * DIM), (uint8_t)(g * DIM), (uint8_t)(b * DIM));
#else
    /* Rev A0: circle's LED, by the brightest channel. */
    if (!s_owning_circle) {
        tiles_buttons_set_override_active(TILES_CIRCLE_BUTTON_ID, true);
        s_owning_circle = true;
    }
    float v = (float)(r > g ? (r > b ? r : b) : (g > b ? g : b)) / 255.0f;
    tiles_buttons_set_override_led(TILES_CIRCLE_BUTTON_ID, v * 0.6f);
#endif
}

uint32_t tiles_shift_light_rgb(void) {
    return s_rgb;
}
