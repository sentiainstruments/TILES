#include "sample_store.h"

#include "factory_kit.h"
#include "grain_tape.h"
#include "sampler.h"

#include <string.h>

_Static_assert(TILES_SAMPLE_SLOT_BYTES % TILES_SAMPLE_SECTOR_BYTES == 0u, "slots are whole sectors");

_Static_assert(TILES_TAPE_SLOTS == TILES_SAMPLE_SLOT_COUNT, "a recording a slot");
_Static_assert(sizeof(k_factory_kit) / sizeof(k_factory_kit[0]) == TILES_SAMPLE_SLOT_COUNT, "a drum a slot");

static const uint8_t *s_factory;
static uint32_t s_factory_offset;
static uint32_t s_region_flash_offset;
static const uint8_t *s_region;
static bool s_have[TILES_SAMPLE_SLOT_COUNT];
static tiles_sample_info_t s_info[TILES_SAMPLE_SLOT_COUNT];
static void publish(uint8_t slot);
static tiles_slot_store_t s_store = {
    NULL, TILES_SAMPLE_SLOT_COUNT, TILES_SAMPLE_SLOT_BYTES, tiles_sample_info_valid, publish, s_have, s_info, {0},
};

void tiles_sample_store_set_factory(const uint8_t *audio, uint32_t flash_offset) {
    s_factory = audio;
    s_factory_offset = flash_offset;
}

/* Hands the slot to the grains, and to the sampler with its first bytes read
 * from flash: the loaded sample, or the built-in kit's drum. */
static void publish(uint8_t slot) {
    uint32_t data = tiles_slot_store_data_offset(&s_store, slot);
    if (s_have[slot]) {
        tiles_tape_set(slot, s_region + data, s_info[slot].frames, s_info[slot].channels);
    } else {
        tiles_tape_clear(slot);
    }
    if (!s_have[slot] || s_info[slot].channels == TILES_SAMPLE_LONG) {
        const tiles_factory_drum_t *d = &k_factory_kit[slot];
        if (s_factory == NULL) {
            tiles_sampler_slot_clear(slot);
        } else {
            tiles_sampler_slot_set(slot, d->channels, d->frames, s_factory_offset + d->at, s_factory + d->at, true);
        }
        return;
    }
    uint8_t head[TILES_SAMPLER_HEAD_BYTES];
    memset(head, 0, sizeof(head));
    uint32_t bytes = tiles_sample_audio_bytes(&s_info[slot]);
    uint32_t n = bytes < sizeof(head) ? bytes : sizeof(head);
    if (!s_store.ops->read(data, head, n)) {
        tiles_sampler_slot_clear(slot);
        return;
    }
    tiles_sampler_slot_set(slot, s_info[slot].channels, s_info[slot].frames, s_region_flash_offset + data, head,
                           false);
}

void tiles_sample_store_init(const tiles_sample_flash_ops_t *ops, uint32_t region_flash_offset, const uint8_t *region) {
    s_store.ops = ops;
    s_region_flash_offset = region_flash_offset;
    s_region = region;
    tiles_slot_store_init(&s_store);
}

tiles_sample_result_t tiles_sample_store_begin(uint8_t slot, const tiles_sample_info_t *info) {
    return tiles_slot_store_begin(&s_store, slot, info);
}

tiles_sample_result_t tiles_sample_store_write(const uint8_t *data, uint32_t len) {
    return tiles_slot_store_write(&s_store, data, len);
}

tiles_sample_result_t tiles_sample_store_finish(void) {
    return tiles_slot_store_finish(&s_store);
}

void tiles_sample_store_abort(void) {
    tiles_slot_store_abort(&s_store);
}

uint32_t tiles_sample_store_remaining(void) {
    return tiles_slot_store_remaining(&s_store);
}

bool tiles_sample_store_info(uint8_t slot, tiles_sample_info_t *info) {
    return tiles_slot_store_info(&s_store, slot, info);
}

tiles_sample_result_t tiles_sample_store_delete(uint8_t slot) {
    return tiles_slot_store_delete(&s_store, slot);
}
