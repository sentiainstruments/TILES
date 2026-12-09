#pragma once

/* Where each mode sits on the mode menu's pads and each sound on the sound
 * menu's pages: an order the companion app changes (MENU over USB, saved in
 * the content store), so neither is tied to a pad. A mode or a sound keeps
 * its own id (its name, its preset slot); only its place moves. Plain C,
 * tested on the computer (test/test_menu_order.c). */

#include <stdbool.h>
#include <stdint.h>

#define TILES_MENU_ORDER_PADS 24u
#define TILES_MENU_ORDER_SOUNDS 96u /* four pages of 24, one per preset slot */
#define TILES_MENU_ORDER_EMPTY 0xFFu

/* The modes the menu can hold, by their settings names (modes.<name>). */
typedef enum {
    TILES_MENU_ITEM_MELODIC = 0, /* always on the menu: the way back */
    TILES_MENU_ITEM_DUET,
    TILES_MENU_ITEM_BASS,
    TILES_MENU_ITEM_SEQUENCER,
    TILES_MENU_ITEM_DRUMS,
    TILES_MENU_ITEM_PRISM,
    TILES_MENU_ITEM_ABLETON,
    TILES_MENU_ITEM_VOLCA,
    TILES_MENU_ITEM_BOUNCE,
    TILES_MENU_ITEM_CRADLE,
    TILES_MENU_ITEM_SAND,
    TILES_MENU_ITEM_RIPPLES,
    TILES_MENU_ITEM_ORBITS,
    TILES_MENU_ITEM_COUNT
} tiles_menu_item_t;

/* "melodic" ... "orbits"; NULL past the end. */
const char *tiles_menu_item_name(uint8_t item);
/* The item named, or -1. */
int tiles_menu_item_from_name(const char *name);

/* Pad 0-23 (pad 1 is the top left) -> item, or TILES_MENU_ORDER_EMPTY. */
const uint8_t *tiles_menu_order_modes(void);
/* Position 0-95 (page by page, row by row) -> preset slot 0-95, or EMPTY. */
const uint8_t *tiles_menu_order_sounds(void);

/* The orders TILES ships with: each mode where it always was; slot n at
 * position n. */
void tiles_menu_order_default_modes(uint8_t out[TILES_MENU_ORDER_PADS]);
void tiles_menu_order_default_sounds(uint8_t out[TILES_MENU_ORDER_SOUNDS]);

/* Valid: every entry an item (a slot) or EMPTY, none twice; melodic on
 * the menu. */
bool tiles_menu_order_modes_valid(const uint8_t order[TILES_MENU_ORDER_PADS]);
bool tiles_menu_order_sounds_valid(const uint8_t order[TILES_MENU_ORDER_SOUNDS]);

/* Applies an order (false, unchanged, if it isn't valid). */
bool tiles_menu_order_set_modes(const uint8_t order[TILES_MENU_ORDER_PADS]);
bool tiles_menu_order_set_sounds(const uint8_t order[TILES_MENU_ORDER_SOUNDS]);

/* Places an item (a slot) at a pad (a position) in `order`, or EMPTY to
 * clear it: what was there takes the moved one's old place (a swap), or
 * leaves the menu if the moved one wasn't on it. False, unchanged, if
 * the result isn't valid (melodic would leave the menu). */
bool tiles_menu_order_place_mode(uint8_t order[TILES_MENU_ORDER_PADS], uint8_t pad, uint8_t item);
bool tiles_menu_order_place_sound(uint8_t order[TILES_MENU_ORDER_SOUNDS], uint8_t position, uint8_t slot);

/* Where a preset slot sits on the sound menu, or EMPTY. */
uint8_t tiles_menu_order_sound_position(uint8_t slot);
