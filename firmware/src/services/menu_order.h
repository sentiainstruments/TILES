#pragma once

/* Where each mode sits on the mode menu's pads, each sound on the sound
 * menu's pages and each drum on the drum pads: orders the companion app
 * changes (MENU over USB, saved in the content store), so none is tied to
 * a pad. A mode, a sound or a drum keeps its own id (its name, its preset
 * slot, its drum 0-7: sampler slot, drum machine model, Drum Rack note);
 * only its place moves. Plain C, tested on the computer
 * (test/test_menu_order.c). */

#include <stdbool.h>
#include <stdint.h>

#define TILES_MENU_ORDER_PADS 24u
#define TILES_MENU_ORDER_SOUNDS 144u /* six pages of 24, one per preset slot */
#define TILES_MENU_ORDER_SOUNDS_V1 96u /* an order saved before there were six */
#define TILES_MENU_ORDER_DRUMS 8u   /* the drum pads, in reading order wherever they are */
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
    TILES_MENU_ITEM_SHOW, /* Show desk (show_link.c): controller mode, not on the default menu */
    TILES_MENU_ITEM_ARP,
    TILES_MENU_ITEM_COUNT
} tiles_menu_item_t;

/* "melodic" ... "arp"; NULL past the end. */
const char *tiles_menu_item_name(uint8_t item);
/* The item named, or -1. */
int tiles_menu_item_from_name(const char *name);

/* Pad 0-23 (pad 1 is the top left) -> item, or TILES_MENU_ORDER_EMPTY. */
const uint8_t *tiles_menu_order_modes(void);
/* Position 0-143 (page by page, row by row) -> preset slot 0-143, or EMPTY. */
const uint8_t *tiles_menu_order_sounds(void);
/* Drum pad 0-7 (reading order: the Deck's 4 x 2, drum mode's 2 x 4) ->
 * drum 0-7: every drum on a pad, always. */
const uint8_t *tiles_menu_order_drums(void);

/* The orders TILES ships with: the modes from pad 1 on, standalone's ten
 * first (all but Show desk); slot n at position n; drum n on drum pad n. */
void tiles_menu_order_default_modes(uint8_t out[TILES_MENU_ORDER_PADS]);
void tiles_menu_order_default_sounds(uint8_t out[TILES_MENU_ORDER_SOUNDS]);
void tiles_menu_order_default_drums(uint8_t out[TILES_MENU_ORDER_DRUMS]);

/* Valid: every entry an item (a slot) or EMPTY, none twice; melodic on
 * the menu. */
bool tiles_menu_order_modes_valid(const uint8_t order[TILES_MENU_ORDER_PADS]);
bool tiles_menu_order_sounds_valid(const uint8_t order[TILES_MENU_ORDER_SOUNDS]);
bool tiles_menu_order_drums_valid(const uint8_t order[TILES_MENU_ORDER_DRUMS]); /* each drum exactly once */

/* Applies an order (false, unchanged, if it isn't valid). */
bool tiles_menu_order_set_modes(const uint8_t order[TILES_MENU_ORDER_PADS]);
bool tiles_menu_order_set_sounds(const uint8_t order[TILES_MENU_ORDER_SOUNDS]);
bool tiles_menu_order_set_drums(const uint8_t order[TILES_MENU_ORDER_DRUMS]);

/* Places an item (a slot) at a pad (a position) in `order`, or EMPTY to
 * clear it: what was there takes the moved one's old place (a swap), or
 * leaves the menu if the moved one wasn't on it. False, unchanged, if
 * the result isn't valid (melodic would leave the menu). */
bool tiles_menu_order_place_mode(uint8_t order[TILES_MENU_ORDER_PADS], uint8_t pad, uint8_t item);
bool tiles_menu_order_place_sound(uint8_t order[TILES_MENU_ORDER_SOUNDS], uint8_t position, uint8_t slot);
bool tiles_menu_order_place_drum(uint8_t order[TILES_MENU_ORDER_DRUMS], uint8_t pad, uint8_t drum); /* a swap */

/* Where a preset slot sits on the sound menu, or EMPTY. */
uint8_t tiles_menu_order_sound_position(uint8_t slot);
/* The drum on drum pad 0-7, and the drum pad a drum 0-7 is on. */
uint8_t tiles_menu_order_drum_at(uint8_t pad);
uint8_t tiles_menu_order_drum_pad(uint8_t drum);
