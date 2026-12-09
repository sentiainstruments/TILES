#include "wt_store.h"

#include <string.h>

_Static_assert(TILES_WT_STORE_BYTES + TILES_SAMPLE_HEADER_BYTES <= TILES_WT_STORE_SLOT_BYTES, "a wavetable fits");
_Static_assert(TILES_WT_STORE_SAMPLES <= TILES_SAMPLE_MAX_FRAMES_MONO, "the slot header can hold its length");

static bool s_have[TILES_WT_STORE_SLOTS];
static tiles_sample_info_t s_info[TILES_WT_STORE_SLOTS];
static uint32_t s_gen[TILES_WT_STORE_SLOTS];

static bool valid(const tiles_sample_info_t *info) {
    return info->channels == 1u && info->frames == TILES_WT_STORE_SAMPLES && tiles_sample_info_valid(info);
}

static void changed(uint8_t slot) {
    s_gen[slot]++;
}

static tiles_slot_store_t s_store = {
    NULL, TILES_WT_STORE_SLOTS, TILES_WT_STORE_SLOT_BYTES, valid, changed, s_have, s_info, {0},
};

/* The builder's side: a frame as floats, full scale 1. */
static bool user_frame(uint32_t user, uint32_t frame, float *out) {
    if (user >= TILES_WT_STORE_SLOTS || !s_have[user] || frame >= TILES_WT_FRAMES) {
        return false;
    }
    uint32_t at = tiles_slot_store_data_offset(&s_store, (uint8_t)user) + frame * TILES_WT_STORE_FRAME_SAMPLES * 2u;
    uint8_t raw[TILES_SAMPLE_PAGE_BYTES]; /* a page at a time: this runs deep in the builder, on a small stack */
    for (uint32_t done = 0; done < TILES_WT_STORE_FRAME_SAMPLES; done += sizeof(raw) / 2u) {
        if (!s_store.ops->read(at + done * 2u, raw, sizeof(raw))) {
            return false;
        }
        for (uint32_t i = 0; i < sizeof(raw) / 2u; i++) {
            out[done + i] = (float)(int16_t)(raw[2u * i] | (raw[2u * i + 1u] << 8)) * (1.0f / 32768.0f);
        }
    }
    return true;
}

static const char *user_name(uint32_t user) {
    return user < TILES_WT_STORE_SLOTS && s_have[user] ? s_info[user].name : NULL;
}

static uint32_t user_gen(uint32_t user) {
    return user < TILES_WT_STORE_SLOTS ? s_gen[user] : 0u;
}

static const tiles_wt_user_source_t k_source = {user_frame, user_name, user_gen};

void tiles_wt_store_init(const tiles_sample_flash_ops_t *ops) {
    s_store.ops = ops;
    tiles_slot_store_init(&s_store);
    tiles_wt_set_user_source(&k_source);
}

tiles_sample_result_t tiles_wt_store_begin(uint8_t slot, uint32_t crc, const char *name) {
    tiles_sample_info_t info;
    memset(&info, 0, sizeof(info));
    info.channels = 1u;
    info.frames = TILES_WT_STORE_SAMPLES;
    info.audio_crc = crc;
    strncpy(info.name, name != NULL ? name : "", TILES_SAMPLE_NAME_MAX);
    return tiles_slot_store_begin(&s_store, slot, &info);
}

tiles_sample_result_t tiles_wt_store_write(const uint8_t *data, uint32_t len) {
    return tiles_slot_store_write(&s_store, data, len);
}

tiles_sample_result_t tiles_wt_store_finish(void) {
    return tiles_slot_store_finish(&s_store);
}

void tiles_wt_store_abort(void) {
    tiles_slot_store_abort(&s_store);
}

uint32_t tiles_wt_store_remaining(void) {
    return tiles_slot_store_remaining(&s_store);
}

bool tiles_wt_store_info(uint8_t slot, tiles_sample_info_t *info) {
    return tiles_slot_store_info(&s_store, slot, info);
}

bool tiles_wt_store_read(uint8_t slot, uint32_t offset, uint8_t *buf, uint32_t len) {
    if (slot >= TILES_WT_STORE_SLOTS || !s_have[slot] || s_store.ops == NULL || offset > TILES_WT_STORE_BYTES ||
        len > TILES_WT_STORE_BYTES - offset) {
        return false;
    }
    return s_store.ops->read(tiles_slot_store_data_offset(&s_store, slot) + offset, buf, len);
}

tiles_sample_result_t tiles_wt_store_delete(uint8_t slot) {
    return tiles_slot_store_delete(&s_store, slot);
}
