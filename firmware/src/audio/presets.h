#pragma once

/* The 144 preset slots (docs/architecture/sound-roadmap.md, "Presets"): a
 * slot written from the computer holds its record in flash; one never
 * written plays its factory sound (factory_presets.c, in flash too); the
 * rest are empty. A track plays a RAM copy of its sound (tiles_sound_t,
 * audio_engine.c), so core 1 never reads flash. Records live 8 to a
 * kv_store group (two sectors, power-cut safe), 18 groups. Plain C over
 * the flash ops, tested on the computer (test/test_presets.c). The
 * record's byte layout is in README.md ("Preset record"). */

#include "bowed_voice.h"
#include "bubble_voice.h"
#include "fm_voice.h"
#include "grain_voice.h"
#include "kv_store.h"
#include "synth_voice.h"

#include <stdbool.h>
#include <stdint.h>

#define TILES_PRESET_SLOTS 144u
#define TILES_PRESET_GROUP_SLOTS 8u
#define TILES_PRESET_GROUPS (TILES_PRESET_SLOTS / TILES_PRESET_GROUP_SLOTS)
#define TILES_PRESET_RECORD_BYTES 508u
#define TILES_PRESET_NAME_MAX 10u
/* The factory sounds' slots (factory_presets.c): 96, a group after another,
 * then what came later; the rest are free for the player's own.
 * A record from the computer takes a slot's place; clearing it brings the
 * factory sound back. */
#define TILES_PRESET_FACTORY_SLOTS 100u

_Static_assert(TILES_PRESET_GROUP_SLOTS * TILES_PRESET_RECORD_BYTES <= TILES_KV_MAX_PAYLOAD,
               "a group's records fit one kv_store payload");

/* An engine's own settings: a granular, FM or bowed sound's. */
typedef union {
    tiles_grain_params_t grain;
    tiles_fm_patch_t fm;
    tiles_bowed_params_t bowed;
    tiles_bubble_params_t bubble;
} tiles_engine_params_t;

/* A sound with everything it points at, so it can be copied whole: patch's
 * name, fm, grain, bowed and under point at the members here
 * (tiles_sound_fix()). A layer (`under`, any engine) has its own settings. */
typedef struct {
    synth_patch_t patch;
    union { /* the patch's engine's */
        tiles_grain_params_t grain;
        tiles_fm_patch_t fm;
        tiles_bowed_params_t bowed;
        tiles_bubble_params_t bubble;
        tiles_engine_params_t params;
    };
    synth_patch_t under; /* a layered sound's second one (patch.under) */
    tiles_engine_params_t under_params;
    char name[TILES_PRESET_NAME_MAX + 1u];
} tiles_sound_t;

/* After a copy: the patch's pointers at this sound's own members. */
void tiles_sound_fix(tiles_sound_t *s);

/* A copy of `p` and what it points at. */
void tiles_sound_from_patch(tiles_sound_t *s, const synth_patch_t *p);

/* A sound's group in the list (patch.tag): the factory sounds come one
 * group after another, each group its colour on the pads; 16 and up are
 * the companion app's own. */
enum {
    TILES_TAG_NONE = 0,
    TILES_TAG_BASS,
    TILES_TAG_KEYS,
    TILES_TAG_PLUCK,
    TILES_TAG_LEAD,
    TILES_TAG_STRINGS,
    TILES_TAG_PAD,
    TILES_TAG_TEXTURE,
    TILES_TAG_BUBBLES,
    TILES_TAG_FACTORY_COUNT,
};
#define TILES_TAG_USER_FIRST 16u
const char *tiles_tag_name(uint8_t tag);
/* Its colour on the pads, 0..1 each (a tag of the app's: white). */
const float *tiles_tag_rgb(uint8_t tag);
/* The note its sounds preview and are tested on. */
uint8_t tiles_tag_preview_note(uint8_t tag);

/* The factory sounds by slot (an empty slot: name NULL), the four tracks'
 * sounds at power-up, and the sets (a track a row) shift + a pad loads in
 * the sound menu. */
extern const synth_patch_t g_factory_presets[TILES_PRESET_FACTORY_SLOTS];
extern const uint8_t g_factory_track_default[4];
#define TILES_FACTORY_SETS 16u
extern const uint8_t g_factory_sets[TILES_FACTORY_SETS][4];

/* What plays under a sound (patch.layer): 1-96 those preset slots, then
 * TILES's own layers, heard only there, then slots 97-144. Records hold
 * these numbers, so they never move. */
#define TILES_PRESET_LAYER_FIRST 97u
#define TILES_PRESET_FACTORY_LAYERS 28u
#define TILES_PRESET_LAYER_MORE 161u /* slot 97 */
#define TILES_PRESET_LAYER_END (TILES_PRESET_LAYER_MORE + TILES_PRESET_SLOTS - 96u)
_Static_assert(TILES_PRESET_LAYER_FIRST + TILES_PRESET_FACTORY_LAYERS <= TILES_PRESET_LAYER_MORE, "the layers' numbers");
extern const synth_patch_t g_factory_layers[TILES_PRESET_FACTORY_LAYERS];

/* Core 0 at boot: the groups' flash ops (ops NULL, or any group's NULL:
 * the factory sounds only). */
void tiles_presets_init(const tiles_kv_ops_t *const ops[TILES_PRESET_GROUPS]);

/* Slot 0-143 into `out`: its stored record, else its factory sound; false
 * if it is empty. */
bool tiles_preset_get(uint8_t slot, tiles_sound_t *out);
/* Its record (as a stored one, or its factory sound encoded); false if
 * empty. */
bool tiles_preset_record(uint8_t slot, uint8_t out[TILES_PRESET_RECORD_BYTES]);
/* Its name ("" if empty) and its group (patch.tag). */
uint8_t tiles_preset_name(uint8_t slot, char name[TILES_PRESET_NAME_MAX + 1u]);
/* A slot holding a record from the computer (not its factory sound). */
bool tiles_preset_stored(uint8_t slot);

/* The record: little-endian, fixed offsets, versioned; zeros past what a
 * version defines. decode() checks the marker, the version, the engine
 * and every value (finite, enums in range). */
void tiles_preset_encode(const tiles_sound_t *s, uint8_t out[TILES_PRESET_RECORD_BYTES]);
bool tiles_preset_decode(const uint8_t in[TILES_PRESET_RECORD_BYTES], tiles_sound_t *out);

typedef enum {
    TILES_PRESET_OK = 0,
    TILES_PRESET_ERR_NO_STORAGE,
    TILES_PRESET_ERR_SLOT,
    TILES_PRESET_ERR_RECORD, /* doesn't decode */
    TILES_PRESET_ERR_FLASH,
} tiles_preset_result_t;

/* Core 0, while the sound is quiet (an erase is tens of ms): writes a
 * record into a slot, or clears it back to its factory sound. `staging`
 * is a 4 KB buffer (flash_staging.h) the group is rebuilt in. */
tiles_preset_result_t tiles_preset_put(uint8_t slot, const uint8_t record[TILES_PRESET_RECORD_BYTES],
                                       uint8_t *staging);
tiles_preset_result_t tiles_preset_clear(uint8_t slot, uint8_t *staging);

const char *tiles_preset_result_name(tiles_preset_result_t r);
