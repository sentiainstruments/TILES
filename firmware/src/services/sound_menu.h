#pragma once

/* Standalone mode's sound and effects menus (README, "Sound menus"), opened
 * by op_mode.c's diamond outside the sequencer: diamond = the sound menu,
 * circle + diamond = the effects menu, for one of TILES's four synth
 * tracks at a time, starting at the mode's own. The sounds come a page of
 * 24 at a time (the 96 preset slots), each pad in its sound's group colour
 * (presets.h tags): "-"/"+" step through the pages holding any (the top
 * row shows the page's number for a moment), circle + "-"/"+" through the
 * tracks (in the effects menu "-"/"+" alone do); a track's own page comes
 * up with it; shift + a pad of the first four columns loads a factory set
 * onto the four tracks (g_factory_sets: the page's four, a column each).
 * While one is open it owns the pads and "-"/"+". */

#include <stdbool.h>
#include <stdint.h>

/* Opens the sound menu (effects false) or the effects menu on track 0-3. */
void tiles_sound_menu_open(bool effects, uint8_t track);
void tiles_sound_menu_close(void);
bool tiles_sound_menu_is_open(void);
bool tiles_sound_menu_is_effects(void);
/* While open: shows track 0-3 (the wheel's Select). */
void tiles_sound_menu_set_track(uint8_t track);
/* The menu's colour: the page's first sound's group, or the effects' first. */
void tiles_sound_menu_rgb(bool effects, float rgb[3]);

/* Every op_mode scan: a set's sounds still loading; while open, input,
 * then the pads, keys and underglow. */
void tiles_sound_menu_scan(uint32_t now_ms);
