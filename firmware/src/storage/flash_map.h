#pragma once

/* Every flash region, in one place, at the end of flash (the image is
 * ~1.9 MB, 723 KB of it the piano and 510 KB the built-in drum kit;
 * storage_flash.c refuses to write if it grows into them).
 * picotool only writes the image, so saved data survives updates.
 *   top -1 sector   sequencer pattern bank      op_mode.c
 *       -4          the last preset group, in the first two; two free
 *       -2          settings                    settings_persist.c
 *       -2          content (custom scales)     content.c
 *       -2          drum pattern                drum_seq.c
 *       -2          mode, scale, key, sounds, tempo  play_state.c
 *       -2          sequencer autosave          op_mode.c
 *       -2          the last caught crash       diagnostics/fault.c
 *       -2          the DX7 bank (32 voices)    audio/fm_bank.c
 *       -24         presets 1-96, 12 x (8 + copy)  audio/presets.c
 *       -10         the Deck, a track a group    services/deck.c
 *       -10         presets 97-136 (137-144 above)
 *   (the saved data keeps a 256 KB band at the top for what comes next)
 *   below the band  8 drum sample slots, 1.5 MB  audio/sample_store.c
 *   below them      8 imported wavetables, 160 KB  audio/wt_store.c
 *   0               application image (and its wavetables), < 2.09 MB */

#include "hardware/flash.h"

#define TILES_FLASH_PATTERN_OFFSET (PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE)

/* Song's until it was removed. */
#define TILES_FLASH_SONG_SECTORS 4u
#define TILES_FLASH_SONG_OFFSET (TILES_FLASH_PATTERN_OFFSET - FLASH_SECTOR_SIZE * TILES_FLASH_SONG_SECTORS)

#define TILES_FLASH_SETTINGS_SLOTS 2u
#define TILES_FLASH_SETTINGS_OFFSET (TILES_FLASH_SONG_OFFSET - FLASH_SECTOR_SIZE * TILES_FLASH_SETTINGS_SLOTS)

#define TILES_FLASH_CONTENT_SLOTS 2u
#define TILES_FLASH_CONTENT_OFFSET (TILES_FLASH_SETTINGS_OFFSET - FLASH_SECTOR_SIZE * TILES_FLASH_CONTENT_SLOTS)

#define TILES_FLASH_DRUM_SLOTS 2u
#define TILES_FLASH_DRUM_OFFSET (TILES_FLASH_CONTENT_OFFSET - FLASH_SECTOR_SIZE * TILES_FLASH_DRUM_SLOTS)

#define TILES_FLASH_STATE_SLOTS 2u
#define TILES_FLASH_STATE_OFFSET (TILES_FLASH_DRUM_OFFSET - FLASH_SECTOR_SIZE * TILES_FLASH_STATE_SLOTS)

#define TILES_FLASH_SEQ_SLOTS 2u
#define TILES_FLASH_SEQ_OFFSET (TILES_FLASH_STATE_OFFSET - FLASH_SECTOR_SIZE * TILES_FLASH_SEQ_SLOTS)

#define TILES_FLASH_FAULT_SLOTS 2u
#define TILES_FLASH_FAULT_OFFSET (TILES_FLASH_SEQ_OFFSET - FLASH_SECTOR_SIZE * TILES_FLASH_FAULT_SLOTS)

#define TILES_FLASH_FM_BANK_SLOTS 2u
#define TILES_FLASH_FM_BANK_OFFSET (TILES_FLASH_FAULT_OFFSET - FLASH_SECTOR_SIZE * TILES_FLASH_FM_BANK_SLOTS)

/* The presets: 18 groups of 8, each group a kv_store's two sectors: the
 * first 12, then 5 below the Deck, then one in Song's old place, so nothing
 * saved ever moved. */
#define TILES_FLASH_PRESET_GROUPS 18u
#define TILES_FLASH_PRESET_FIRST_GROUPS 12u
#define TILES_FLASH_PRESET_MORE_GROUPS 5u
#define TILES_FLASH_PRESET_OFFSET (TILES_FLASH_FM_BANK_OFFSET - FLASH_SECTOR_SIZE * 2u * TILES_FLASH_PRESET_FIRST_GROUPS)

/* The Deck: a track's 8 tapes a kv_store group (two sectors), 5 tracks. */
#define TILES_FLASH_DECK_GROUPS 5u
#define TILES_FLASH_DECK_OFFSET (TILES_FLASH_PRESET_OFFSET - FLASH_SECTOR_SIZE * 2u * TILES_FLASH_DECK_GROUPS)

#define TILES_FLASH_PRESET_MORE_OFFSET (TILES_FLASH_DECK_OFFSET - FLASH_SECTOR_SIZE * 2u * TILES_FLASH_PRESET_MORE_GROUPS)
#define TILES_FLASH_PRESET_GROUP(g)                                                                                 \
    ((g) < TILES_FLASH_PRESET_FIRST_GROUPS ? TILES_FLASH_PRESET_OFFSET + (g) * 2u * FLASH_SECTOR_SIZE                \
     : (g) < TILES_FLASH_PRESET_GROUPS - 1u                                                                          \
         ? TILES_FLASH_PRESET_MORE_OFFSET + ((g) - TILES_FLASH_PRESET_FIRST_GROUPS) * 2u * FLASH_SECTOR_SIZE         \
         : TILES_FLASH_SONG_OFFSET)

/* The drum sampler's slots: 192 KB each (three 64 KB blocks), below the
 * saved data's 256 KB band. */
#define TILES_FLASH_SAVED_BAND (256u * 1024u)
#define TILES_FLASH_SAMPLE_SLOTS 8u
#define TILES_FLASH_SAMPLE_SLOT_BYTES (192u * 1024u)
#define TILES_FLASH_SAMPLE_OFFSET                                                                                  \
    (PICO_FLASH_SIZE_BYTES - TILES_FLASH_SAVED_BAND - TILES_FLASH_SAMPLE_SLOTS * TILES_FLASH_SAMPLE_SLOT_BYTES)

/* The imported wavetables: 20 KB each (a header page and 16 KB), below the
 * drum slots. */
#define TILES_FLASH_WT_SLOTS 8u
#define TILES_FLASH_WT_SLOT_BYTES (20u * 1024u)
#define TILES_FLASH_WT_OFFSET (TILES_FLASH_SAMPLE_OFFSET - TILES_FLASH_WT_SLOTS * TILES_FLASH_WT_SLOT_BYTES)

_Static_assert(TILES_FLASH_WT_OFFSET % FLASH_SECTOR_SIZE == 0u, "wavetable slots start on a sector");
_Static_assert(TILES_FLASH_PRESET_FIRST_GROUPS + TILES_FLASH_PRESET_MORE_GROUPS + 1u == TILES_FLASH_PRESET_GROUPS,
               "every preset group has a place");
_Static_assert(TILES_FLASH_PRESET_MORE_OFFSET >= PICO_FLASH_SIZE_BYTES - TILES_FLASH_SAVED_BAND,
               "the saved data outgrew its band: move the sample slots down");
_Static_assert(TILES_FLASH_SAMPLE_OFFSET % (64u * 1024u) == 0u, "sample slots start on a 64 KB block");
