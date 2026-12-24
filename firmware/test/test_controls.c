/* The encoder's push (services/controls.c): a click is short, with nothing
 * done while held; anything else was shift. Run with test/run.sh. */
#include "board_layout.h"
#include "board_pins.h"
#include "buttons.h"
#include "controls.h"
#include "standby.h"

#include <assert.h>
#include <stdio.h>

uint32_t g_now_ms = 1000u;
static bool g_key[TILES_NUM_FUNCTION_BUTTONS + 1u], g_asleep;
bool tiles_button_is_pressed(uint8_t button_id) { return g_key[button_id]; }
bool tiles_standby_is_active(void) { return g_asleep; }
bool tiles_standby_is_deep_sleep(void) { return false; }

static void wait(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i += 2u) {
        g_now_ms += 2u;
        tiles_controls_poll();
    }
}

static void push(uint32_t ms) {
    g_key[TILES_CIRCLE_BUTTON_ID] = true;
    wait(ms);
    g_key[TILES_CIRCLE_BUTTON_ID] = false;
    wait(20u);
}

int main(void) {
    tiles_controls_init();
    push(100u);
    assert(tiles_controls_take_click() && !tiles_controls_take_click() && !tiles_controls_take_metronome());
    wait(500u);

    /* Held a while, turned, with a key, with a shifted pad: shift. */
    push(600u);
    assert(!tiles_controls_take_click());
    g_key[TILES_CIRCLE_BUTTON_ID] = true;
    wait(20u);
    assert(tiles_controls_shift());
    tiles_controls_turn(TILES_CONTROL_ENC, 1);
    push(100u);
    assert(!tiles_controls_take_click() && tiles_controls_take_turns(TILES_CONTROL_ENC) == 1);
    g_key[TILES_CIRCLE_BUTTON_ID] = g_key[TILES_DIAMOND_BUTTON_ID] = true;
    wait(20u);
    g_key[TILES_DIAMOND_BUTTON_ID] = false;
    push(100u);
    assert(!tiles_controls_take_click());
    g_key[TILES_CIRCLE_BUTTON_ID] = true;
    wait(20u);
    tiles_controls_shift_used();
    push(100u);
    assert(!tiles_controls_take_click());

    /* Two clicks: the metronome, unless the first confirmed something. */
    wait(500u);
    push(60u);
    push(60u);
    assert(tiles_controls_take_metronome());
    wait(500u);
    push(60u);
    assert(tiles_controls_take_click());
    tiles_controls_click_used();
    push(60u);
    assert(!tiles_controls_take_metronome());
    wait(500u);

    /* Waking the board, or let go where nothing is picked, confirms nothing. */
    (void)tiles_controls_take_click();
    g_asleep = true;
    g_key[TILES_CIRCLE_BUTTON_ID] = true;
    wait(20u);
    g_asleep = false;
    push(60u);
    assert(!tiles_controls_take_click());
    g_key[TILES_CIRCLE_BUTTON_ID] = true;
    wait(20u);
    tiles_controls_void_click();
    push(60u);
    assert(!tiles_controls_take_click());
    push(60u);
    assert(tiles_controls_take_click());
    printf("test_controls: ok\n");
    return 0;
}
