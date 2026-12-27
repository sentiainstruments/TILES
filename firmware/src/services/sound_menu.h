#pragma once

/* Standalone mode's sound and effects menus (README, "Sound menus"), opened
 * by op_mode.c's diamond outside the sequencer: a click = the sound menu,
 * held = the effects menu, for the selected track. A pad pressed picks its
 * sound; pressed again, once let go, that's the pick and op_mode.c closes the
 * menu, as with the encoder's click. The encoder
 * scrolls through the sounds, one a click; in the effects menu it is the
 * track, as elsewhere (op_mode.c). The drum track's sounds are its kits,
 * from pad 1 on. While the last, the mix, plays, the eight drums light below
 * them (the first four pads of the lower rows), each in its kit's colour: a
 * press plays one; held, a kit pressed is where that drum comes from.
 * Its effects are the whole kit's, or, opened with a drum held, that drum's:
 * what it takes from the kit dim, its own bright (off too); a press sets
 * one, the same press again gives it back to the kit. The sounds come a page of
 * 24 at a time (the 144 preset slots), each pad in its sound's group colour
 * (presets.h tags): "-"/"+" step through the pages holding any (the top
 * row shows the page's number for a moment); in the effects menu they stop
 * and play the song. Circle + "-"/"+" stay the Deck's undo and record. A
 * track's own page comes up with it; shift + a pad of the first four
 * columns loads a factory set onto the four tracks (g_factory_sets: the
 * page's four, a column each).
 * While one is open it owns the pads and "-"/"+". */

#include <stdbool.h>
#include <stdint.h>

/* Opens the sound menu (effects false) or the effects menu on track 0-4
 * (4: the drums). */
void tiles_sound_menu_open(bool effects, uint8_t track);
/* In the effects menu, on the drum track: this drum's own effects (0-7);
 * another track shown ends it. */
void tiles_sound_menu_set_drum(uint8_t drum);
/* The mix's drum held down in the sound menu; TILES_SOUND_MENU_NO_DRUM: none. */
#define TILES_SOUND_MENU_NO_DRUM 0xFFu
uint8_t tiles_sound_menu_held_drum(void);
/* Puts back the sounds the last set replaced, with their effects, on the
 * tracks still playing it: true, or false if there's none. Sets tried one
 * after another keep what was there before the first; a sound no preset slot
 * holds can't come back. */
bool tiles_sound_menu_undo_set(uint32_t now_ms);
/* Something newer to undo: the last set stays. */
void tiles_sound_menu_forget_set(void);
/* Back from a menu over this one: fingers already down pick nothing. */
void tiles_sound_menu_resync(void);
/* The encoder: that many sounds on or back, in the menu's order, page after
 * page; one plays once the turning settles. The drum track: its kits. */
void tiles_sound_menu_turn(int16_t detents, uint32_t now_ms);
/* The sound that is already the track's was pressed and let go: true once. */
bool tiles_sound_menu_take_confirm(void);
/* While open: shows another track. */
void tiles_sound_menu_set_track(uint8_t track);
void tiles_sound_menu_close(void);
bool tiles_sound_menu_is_open(void);
bool tiles_sound_menu_is_effects(void);
/* The menu's colour: the page's first sound's group, or the effects' first. */
void tiles_sound_menu_rgb(bool effects, float rgb[3]);

/* Every op_mode scan: a set's sounds still loading; while open, input,
 * then the pads, keys and underglow. */
void tiles_sound_menu_scan(uint32_t now_ms);
