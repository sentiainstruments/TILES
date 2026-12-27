#pragma once

/* Touch: reads both MPR121s and maps electrodes to logical pads through
 * board_pad_config(). A dry finger may not be sensed, so a pressed key
 * (services/hall.c) counts as touched too. Owns touch state and pushes it
 * to lighting (touched pads brighten). Notes and expression live in services/expression.c,
 * which reads tiles_touch_is_touched(). */

#include <stdbool.h>
#include <stdint.h>

/* Initializes both MPR121s (0x5A, 0x5B on I2C0). Call after
 * board_i2c_init(). False if either failed; the other is still used. */
bool tiles_touch_init(void);

/* Rereads both controllers (two register reads total), updates every pad
 * and pushes each to lighting (touched 1.0, untouched 0.0); a controller
 * that reset is set up again (checked once a second). Call every
 * main-loop pass. */
void tiles_touch_scan(void);

/* Starts the next controller's read early, so its ~120 us overlap other
 * work: twice a pass before tiles_touch_scan(), which reads whatever wasn't
 * started. */
void tiles_touch_read_ahead(void);

/* A finger is on pad 1-24: sensed, or its key is pressed. False if out of
 * range. */
bool tiles_touch_is_touched(uint8_t logical_pad);

/* The same, bridging a sensor dropout (key.touch_dropout_ms): for notes
 * that end with the finger. */
bool tiles_touch_is_held(uint8_t logical_pad);

/* The electrode alone: for what must know if skin was sensed. */
bool tiles_touch_is_sensed(uint8_t logical_pad);

/* The key of pad 1-24 went down or came up (hall.c only), and whether it
 * is down. */
void tiles_touch_set_key(uint8_t logical_pad, bool pressed);
bool tiles_touch_key_pressed(uint8_t logical_pad);

/* When a finger was last sensed on pad 1-24, or its key went down if that
 * is later (ms since boot). */
uint32_t tiles_touch_seen_ms(uint8_t logical_pad);

/* One pad's electrode now, for TOUCH over the settings link: its filtered
 * reading and baseline (10-bit). False if its controller didn't answer. */
bool tiles_touch_read_electrode(uint8_t logical_pad, uint16_t *filtered, uint16_t *baseline);

/* For INFO, since boot: controllers set up again (one that reset, or came
 * back after failing), charges found again (after a finger was on a pad as
 * its charge was set), controllers on the fixed charge, and presses with no
 * finger sensed. */
typedef struct {
    uint32_t recoveries;
    uint32_t recharges;
    uint8_t fixed;
    uint32_t by_key;
} tiles_touch_info_t;
tiles_touch_info_t tiles_touch_get_info(void);
