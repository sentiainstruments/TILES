#include "menu_order.h"

#include <string.h>

#define E TILES_MENU_ORDER_EMPTY

static const char *const k_names[TILES_MENU_ITEM_COUNT] = {
    "melodic", "duet", "bass", "sequencer", "drums", "prism", "ableton",
    "volca", "bounce", "cradle", "sand", "ripples", "orbits", "show",
    "arp",
};

/* From pad 1 on, row by row: the ones both device modes have first, so each
 * is on the same pad in both; then controller mode's own. Show desk ships
 * off the menu: MENU MODES 15 show puts it there. */
static const uint8_t k_default_modes[TILES_MENU_ORDER_PADS] = {
    TILES_MENU_ITEM_MELODIC, TILES_MENU_ITEM_DUET,    TILES_MENU_ITEM_BASS,   TILES_MENU_ITEM_PRISM,
    TILES_MENU_ITEM_BOUNCE,  TILES_MENU_ITEM_CRADLE,  TILES_MENU_ITEM_SAND,   TILES_MENU_ITEM_RIPPLES,
    TILES_MENU_ITEM_ORBITS,  TILES_MENU_ITEM_ARP,     TILES_MENU_ITEM_SEQUENCER, TILES_MENU_ITEM_DRUMS,
    TILES_MENU_ITEM_VOLCA,   TILES_MENU_ITEM_ABLETON, E,                      E,
    E,                       E,                       E,                      E,
    E,                       E,                       E,                      E,
};

static uint8_t s_modes[TILES_MENU_ORDER_PADS];
static uint8_t s_sounds[TILES_MENU_ORDER_SOUNDS];
static uint8_t s_drums[TILES_MENU_ORDER_DRUMS];
static bool s_ready;

static void ensure_ready(void) {
    if (!s_ready) {
        tiles_menu_order_default_modes(s_modes);
        tiles_menu_order_default_sounds(s_sounds);
        tiles_menu_order_default_drums(s_drums);
        s_ready = true;
    }
}

const char *tiles_menu_item_name(uint8_t item) {
    return item < TILES_MENU_ITEM_COUNT ? k_names[item] : NULL;
}

int tiles_menu_item_from_name(const char *name) {
    for (int i = 0; name != NULL && i < (int)TILES_MENU_ITEM_COUNT; i++) {
        if (strcmp(name, k_names[i]) == 0) {
            return i;
        }
    }
    return -1;
}

const uint8_t *tiles_menu_order_modes(void) {
    ensure_ready();
    return s_modes;
}

const uint8_t *tiles_menu_order_sounds(void) {
    ensure_ready();
    return s_sounds;
}

const uint8_t *tiles_menu_order_drums(void) {
    ensure_ready();
    return s_drums;
}

void tiles_menu_order_default_modes(uint8_t out[TILES_MENU_ORDER_PADS]) {
    memcpy(out, k_default_modes, TILES_MENU_ORDER_PADS);
}

void tiles_menu_order_default_sounds(uint8_t out[TILES_MENU_ORDER_SOUNDS]) {
    for (uint32_t i = 0; i < TILES_MENU_ORDER_SOUNDS; i++) {
        out[i] = (uint8_t)i;
    }
}

void tiles_menu_order_default_drums(uint8_t out[TILES_MENU_ORDER_DRUMS]) {
    for (uint32_t i = 0; i < TILES_MENU_ORDER_DRUMS; i++) {
        out[i] = (uint8_t)i;
    }
}

/* Each id below `count` at most once, anything else EMPTY. */
static bool unique(const uint8_t *order, uint32_t n, uint32_t count) {
    uint8_t seen[TILES_MENU_ORDER_SOUNDS];
    memset(seen, 0, sizeof(seen));
    for (uint32_t i = 0; i < n; i++) {
        if (order[i] == E) {
            continue;
        }
        if (order[i] >= count || seen[order[i]]) {
            return false;
        }
        seen[order[i]] = 1u;
    }
    return true;
}

bool tiles_menu_order_modes_valid(const uint8_t order[TILES_MENU_ORDER_PADS]) {
    if (!unique(order, TILES_MENU_ORDER_PADS, TILES_MENU_ITEM_COUNT)) {
        return false;
    }
    for (uint32_t i = 0; i < TILES_MENU_ORDER_PADS; i++) {
        if (order[i] == TILES_MENU_ITEM_MELODIC) {
            return true;
        }
    }
    return false;
}

bool tiles_menu_order_sounds_valid(const uint8_t order[TILES_MENU_ORDER_SOUNDS]) {
    return unique(order, TILES_MENU_ORDER_SOUNDS, TILES_MENU_ORDER_SOUNDS);
}

bool tiles_menu_order_drums_valid(const uint8_t order[TILES_MENU_ORDER_DRUMS]) {
    for (uint32_t i = 0; i < TILES_MENU_ORDER_DRUMS; i++) {
        if (order[i] == E) {
            return false;
        }
    }
    return unique(order, TILES_MENU_ORDER_DRUMS, TILES_MENU_ORDER_DRUMS);
}

bool tiles_menu_order_set_modes(const uint8_t order[TILES_MENU_ORDER_PADS]) {
    ensure_ready();
    if (!tiles_menu_order_modes_valid(order)) {
        return false;
    }
    memcpy(s_modes, order, TILES_MENU_ORDER_PADS);
    return true;
}

bool tiles_menu_order_set_sounds(const uint8_t order[TILES_MENU_ORDER_SOUNDS]) {
    ensure_ready();
    if (!tiles_menu_order_sounds_valid(order)) {
        return false;
    }
    memcpy(s_sounds, order, TILES_MENU_ORDER_SOUNDS);
    return true;
}

bool tiles_menu_order_set_drums(const uint8_t order[TILES_MENU_ORDER_DRUMS]) {
    ensure_ready();
    if (!tiles_menu_order_drums_valid(order)) {
        return false;
    }
    memcpy(s_drums, order, TILES_MENU_ORDER_DRUMS);
    return true;
}

/* Puts id at place; its old place (if any) takes what was there. */
static void place(uint8_t *order, uint32_t n, uint8_t at, uint8_t id) {
    uint8_t was = order[at];
    if (id != E) {
        for (uint32_t i = 0; i < n; i++) {
            if (order[i] == id && i != at) {
                order[i] = was;
                break;
            }
        }
    }
    order[at] = id;
}

bool tiles_menu_order_place_mode(uint8_t order[TILES_MENU_ORDER_PADS], uint8_t pad, uint8_t item) {
    if (pad >= TILES_MENU_ORDER_PADS || (item != E && item >= TILES_MENU_ITEM_COUNT)) {
        return false;
    }
    uint8_t next[TILES_MENU_ORDER_PADS];
    memcpy(next, order, sizeof(next));
    place(next, TILES_MENU_ORDER_PADS, pad, item);
    if (!tiles_menu_order_modes_valid(next)) {
        return false;
    }
    memcpy(order, next, sizeof(next));
    return true;
}

bool tiles_menu_order_place_sound(uint8_t order[TILES_MENU_ORDER_SOUNDS], uint8_t position, uint8_t slot) {
    if (position >= TILES_MENU_ORDER_SOUNDS || (slot != E && slot >= TILES_MENU_ORDER_SOUNDS)) {
        return false;
    }
    place(order, TILES_MENU_ORDER_SOUNDS, position, slot);
    return true;
}

bool tiles_menu_order_place_drum(uint8_t order[TILES_MENU_ORDER_DRUMS], uint8_t pad, uint8_t drum) {
    if (pad >= TILES_MENU_ORDER_DRUMS || drum >= TILES_MENU_ORDER_DRUMS || !tiles_menu_order_drums_valid(order)) {
        return false;
    }
    place(order, TILES_MENU_ORDER_DRUMS, pad, drum);
    return true;
}

uint8_t tiles_menu_order_drum_at(uint8_t pad) {
    ensure_ready();
    return s_drums[pad % TILES_MENU_ORDER_DRUMS];
}

uint8_t tiles_menu_order_drum_pad(uint8_t drum) {
    ensure_ready();
    for (uint32_t i = 0; i < TILES_MENU_ORDER_DRUMS; i++) {
        if (s_drums[i] == drum) {
            return (uint8_t)i;
        }
    }
    return 0u; /* unreachable: every drum is on a pad */
}

uint8_t tiles_menu_order_sound_position(uint8_t slot) {
    ensure_ready();
    for (uint32_t i = 0; i < TILES_MENU_ORDER_SOUNDS; i++) {
        if (s_sounds[i] == slot) {
            return (uint8_t)i;
        }
    }
    return E;
}
