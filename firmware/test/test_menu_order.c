/*
 * services/menu_order.c and its record in the content store: the menus'
 * default orders, moving a mode, a sound or a drum (a swap), melodic
 * staying on the menu, every drum on a pad, saving and coming back after
 * a reboot, the default kept as no record. Run with test/run.sh.
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "content.h"
#include "drum_pattern.h"
#include "menu_order.h"
#include "note_map.h"

static uint8_t g_mem[TILES_KV_NUM_SLOTS][TILES_KV_SECTOR_SIZE];
static int g_erases;
static bool sim_read(uint8_t s, uint32_t o, uint8_t *b, uint32_t l) { memcpy(b, &g_mem[s][o], l); return true; }
static bool sim_erase(uint8_t s) { g_erases++; memset(g_mem[s], 0xFF, TILES_KV_SECTOR_SIZE); return true; }
static bool sim_program(uint8_t s, uint32_t o, const uint8_t *b, uint32_t l) {
    for (uint32_t i = 0; i < l; i++) g_mem[s][o + i] &= b[i];
    return true;
}
static const tiles_kv_ops_t OPS = {sim_read, sim_erase, sim_program};
static void reboot(void) { tiles_note_map_init(false); tiles_content_init(&OPS, g_mem[0]); }

#define E TILES_MENU_ORDER_EMPTY

static int pad_of(const uint8_t *order, uint8_t item) {
    for (int i = 0; i < (int)TILES_MENU_ORDER_PADS; i++) {
        if (order[i] == item) return i;
    }
    return -1;
}

int main(void) {
    uint8_t modes[TILES_MENU_ORDER_PADS], sounds[TILES_MENU_ORDER_SOUNDS];

    /* 1. names, and the default menu: from pad 1 on, no gaps, standalone's ten first */
    for (uint8_t i = 0; i < TILES_MENU_ITEM_COUNT; i++) {
        assert(tiles_menu_item_from_name(tiles_menu_item_name(i)) == i);
    }
    assert(tiles_menu_item_from_name("song") == -1 && tiles_menu_item_name(TILES_MENU_ITEM_COUNT) == NULL);
    tiles_menu_order_default_modes(modes);
    assert(tiles_menu_order_modes_valid(modes));
    static const uint8_t k_order[] = {TILES_MENU_ITEM_MELODIC, TILES_MENU_ITEM_DUET, TILES_MENU_ITEM_BASS,
                                      TILES_MENU_ITEM_PRISM, TILES_MENU_ITEM_BOUNCE, TILES_MENU_ITEM_CRADLE,
                                      TILES_MENU_ITEM_SAND, TILES_MENU_ITEM_RIPPLES, TILES_MENU_ITEM_ORBITS,
                                      TILES_MENU_ITEM_ARP, TILES_MENU_ITEM_SEQUENCER, TILES_MENU_ITEM_DRUMS,
                                      TILES_MENU_ITEM_VOLCA, TILES_MENU_ITEM_ABLETON};
    assert(sizeof(k_order) == TILES_MENU_ITEM_COUNT - 1u && pad_of(modes, TILES_MENU_ITEM_SHOW) < 0);
    for (int i = 0; i < (int)TILES_MENU_ORDER_PADS; i++) {
        assert(modes[i] == (i < (int)sizeof(k_order) ? k_order[i] : E));
    }
    tiles_menu_order_default_sounds(sounds);
    assert(tiles_menu_order_sounds_valid(sounds) && sounds[0] == 0 && sounds[143] == 143);

    /* Show desk ships off the menu; placed, it's there */
    assert(tiles_menu_order_place_mode(modes, 14, TILES_MENU_ITEM_SHOW) && modes[14] == TILES_MENU_ITEM_SHOW);
    assert(tiles_menu_order_place_mode(modes, 14, E) && tiles_menu_order_modes_valid(modes));

    /* 2. a mode moved onto another swaps with it; onto an empty pad, its old pad empties */
    assert(tiles_menu_order_place_mode(modes, 23, TILES_MENU_ITEM_RIPPLES));
    assert(modes[23] == TILES_MENU_ITEM_RIPPLES && modes[7] == E);
    assert(tiles_menu_order_place_mode(modes, 0, TILES_MENU_ITEM_SAND));
    assert(modes[0] == TILES_MENU_ITEM_SAND && modes[6] == TILES_MENU_ITEM_MELODIC);
    /* off the menu (an empty pad), and melodic can't leave */
    assert(tiles_menu_order_place_mode(modes, 10, E) && pad_of(modes, TILES_MENU_ITEM_SEQUENCER) < 0);
    assert(!tiles_menu_order_place_mode(modes, 6, E) && modes[6] == TILES_MENU_ITEM_MELODIC);
    /* a mode off the menu put on melodic's pad would push melodic off: refused */
    assert(!tiles_menu_order_place_mode(modes, 6, TILES_MENU_ITEM_SEQUENCER));
    assert(tiles_menu_order_place_mode(modes, 10, TILES_MENU_ITEM_SEQUENCER));
    assert(!tiles_menu_order_place_mode(modes, 24, TILES_MENU_ITEM_DUET));
    assert(!tiles_menu_order_place_mode(modes, 3, TILES_MENU_ITEM_COUNT));
    assert(tiles_menu_order_modes_valid(modes));

    /* 3. invalid orders refused, unchanged */
    uint8_t twice[TILES_MENU_ORDER_PADS];
    memset(twice, E, sizeof(twice));
    twice[0] = TILES_MENU_ITEM_MELODIC;
    twice[1] = TILES_MENU_ITEM_DUET;
    twice[2] = TILES_MENU_ITEM_DUET;
    assert(!tiles_menu_order_modes_valid(twice));
    twice[2] = E;
    twice[0] = E;
    assert(!tiles_menu_order_modes_valid(twice)); /* no melodic */
    uint8_t s2[TILES_MENU_ORDER_SOUNDS];
    tiles_menu_order_default_sounds(s2);
    s2[5] = 4;
    assert(!tiles_menu_order_sounds_valid(s2));
    s2[5] = TILES_MENU_ORDER_SOUNDS;
    assert(!tiles_menu_order_sounds_valid(s2));

    /* 4. sounds: a swap, a sound off the menu, where a slot sits */
    assert(tiles_menu_order_place_sound(sounds, 0, 43));
    assert(sounds[0] == 43 && sounds[43] == 0);
    assert(tiles_menu_order_place_sound(sounds, 10, E) && sounds[10] == E);
    assert(!tiles_menu_order_place_sound(sounds, TILES_MENU_ORDER_SOUNDS, 1) &&
           !tiles_menu_order_place_sound(sounds, 1, TILES_MENU_ORDER_SOUNDS));

    /* 5. saved in the content store, back after a reboot */
    memset(g_mem, 0xFF, sizeof(g_mem));
    reboot();
    uint8_t def[TILES_MENU_ORDER_PADS];
    tiles_menu_order_default_modes(def);
    assert(memcmp(tiles_menu_order_modes(), def, sizeof(def)) == 0);
    assert(tiles_content_put_menu(TILES_CONTENT_MENU_MODES, modes) == TILES_CONTENT_OK);
    assert(tiles_content_put_menu(TILES_CONTENT_MENU_SOUNDS, sounds) == TILES_CONTENT_OK);
    assert(memcmp(tiles_menu_order_modes(), modes, sizeof(modes)) == 0);
    assert(tiles_menu_order_sound_position(43) == 0 && tiles_menu_order_sound_position(10) == E);
    reboot();
    assert(memcmp(tiles_menu_order_modes(), modes, sizeof(modes)) == 0);
    assert(memcmp(tiles_menu_order_sounds(), sounds, sizeof(sounds)) == 0);
    assert(tiles_content_get_info().records == 2);

    /* 6. refused orders change nothing; bad menu numbers */
    assert(tiles_content_put_menu(TILES_CONTENT_MENU_MODES, twice) == TILES_CONTENT_BAD_ORDER);
    assert(tiles_content_put_menu(4, modes) == TILES_CONTENT_BAD_SLOT);
    assert(memcmp(tiles_menu_order_modes(), modes, sizeof(modes)) == 0);

    /* 7. back to the default: the record goes; a second time writes nothing */
    assert(tiles_content_put_menu(TILES_CONTENT_MENU_MODES, def) == TILES_CONTENT_OK);
    assert(tiles_content_get_info().records == 1);
    int erases = g_erases;
    assert(tiles_content_put_menu(TILES_CONTENT_MENU_MODES, def) == TILES_CONTENT_OK && g_erases == erases);
    reboot();
    assert(memcmp(tiles_menu_order_modes(), def, sizeof(def)) == 0);
    assert(memcmp(tiles_menu_order_sounds(), sounds, sizeof(sounds)) == 0);

    /* 8. drums: every drum on a pad, a swap, the drum pads follow */
    uint8_t drums[TILES_MENU_ORDER_DRUMS];
    tiles_menu_order_default_drums(drums);
    assert(tiles_menu_order_drums_valid(drums));
    assert(tiles_drum_pad_for_voice(0) == 5 && tiles_drum_pad_for_voice(1) == 6 && tiles_drum_pad_for_voice(7) == 24);
    assert(tiles_menu_order_place_drum(drums, 0, 3) && drums[0] == 3 && drums[3] == 0);
    assert(!tiles_menu_order_place_drum(drums, 8, 1) && !tiles_menu_order_place_drum(drums, 1, 8));
    drums[1] = E;
    assert(!tiles_menu_order_drums_valid(drums) && !tiles_menu_order_place_drum(drums, 2, 2));
    drums[1] = 1;
    assert(tiles_content_put_menu(TILES_CONTENT_MENU_DRUMS, drums) == TILES_CONTENT_OK);
    assert(tiles_menu_order_drum_at(0) == 3 && tiles_menu_order_drum_pad(0) == 3);
    uint8_t voice = 0xFF;
    assert(tiles_drum_voice_for_pad(5, &voice) && voice == 3); /* drum mode's first drum pad */
    assert(tiles_drum_pad_for_voice(3) == 5 && tiles_drum_pad_for_voice(0) == 12);
    assert(tiles_drum_voice_for_pad(12, &voice) && voice == 0);
    reboot();
    assert(tiles_menu_order_drum_at(0) == 3);

    /* 9. CONTENT CLEAR puts every order back */
    assert(tiles_content_clear() == TILES_CONTENT_OK);
    assert(tiles_menu_order_sound_position(43) == 43 && tiles_menu_order_drum_at(0) == 0);

    /* 10. an order of four pages, from before there were six: kept, and
     * pages 5 and 6 as they ship */
    {
        uint8_t old[4u + 2u + TILES_MENU_ORDER_SOUNDS_V1] = {TILES_CONTENT_TYPE_MENU, TILES_CONTENT_MENU_SOUNDS,
                                                             2u + TILES_MENU_ORDER_SOUNDS_V1, 0u, 1u, TILES_MENU_ORDER_SOUNDS_V1};
        for (uint8_t i = 0; i < TILES_MENU_ORDER_SOUNDS_V1; i++) {
            old[6u + i] = (uint8_t)(TILES_MENU_ORDER_SOUNDS_V1 - 1u - i);
        }
        old[6u + 7u] = E;
        tiles_kv_t kv;
        tiles_kv_init(&kv, &OPS);
        assert(tiles_kv_write(&kv, old, sizeof(old), TILES_CONTENT_BLOB_VERSION) == TILES_KV_OK);
        reboot();
        const uint8_t *now = tiles_menu_order_sounds();
        assert(memcmp(now, &old[6], TILES_MENU_ORDER_SOUNDS_V1) == 0);
        assert(now[96] == 96 && now[143] == 143 && tiles_menu_order_sounds_valid(now));
        /* and saved again as six */
        memcpy(sounds, now, sizeof(sounds));
        assert(tiles_menu_order_place_sound(sounds, 100, 0));
        assert(tiles_content_put_menu(TILES_CONTENT_MENU_SOUNDS, sounds) == TILES_CONTENT_OK);
        reboot();
        assert(memcmp(tiles_menu_order_sounds(), sounds, sizeof(sounds)) == 0 && tiles_content_get_info().records == 1);
    }

    printf("menu order: all tests pass\n");
    return 0;
}
