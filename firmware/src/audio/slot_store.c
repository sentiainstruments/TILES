#include "slot_store.h"

#include "kv_store.h"

#include <string.h>

_Static_assert(TILES_SAMPLE_HEADER_BYTES == TILES_SAMPLE_PAGE_BYTES, "the header is one page");

static uint32_t slot_base(const tiles_slot_store_t *st, uint8_t slot) {
    return (uint32_t)slot * st->slot_bytes;
}

uint32_t tiles_slot_store_data_offset(const tiles_slot_store_t *st, uint8_t slot) {
    return slot_base(st, slot) + TILES_SAMPLE_HEADER_BYTES;
}

static void changed(tiles_slot_store_t *st, uint8_t slot) {
    if (st->changed != NULL) {
        st->changed(slot);
    }
}

void tiles_slot_store_init(tiles_slot_store_t *st) {
    memset(&st->load, 0, sizeof(st->load));
    memset(st->have, 0, st->count * sizeof(st->have[0]));
    for (uint8_t slot = 0; slot < st->count; slot++) {
        uint8_t hdr[TILES_SAMPLE_HEADER_BYTES];
        st->have[slot] = st->ops != NULL && st->ops->read(slot_base(st, slot), hdr, sizeof(hdr)) &&
                         tiles_sample_header_decode(hdr, &st->info[slot]) && st->valid(&st->info[slot]);
        if (st->ops != NULL) {
            changed(st, slot);
        }
    }
}

tiles_sample_result_t tiles_slot_store_begin(tiles_slot_store_t *st, uint8_t slot, const tiles_sample_info_t *info) {
    if (st->ops == NULL) {
        return TILES_SAMPLE_ERR_NO_STORAGE;
    }
    if (st->load.active) {
        return TILES_SAMPLE_ERR_BUSY;
    }
    if (slot >= st->count) {
        return TILES_SAMPLE_ERR_SLOT;
    }
    if (!st->valid(info) || tiles_sample_audio_bytes(info) > st->slot_bytes - TILES_SAMPLE_HEADER_BYTES) {
        return TILES_SAMPLE_ERR_INFO;
    }
    st->have[slot] = false;
    changed(st, slot); /* whatever reads it lets go before the flash under it goes */
    if (!st->ops->erase_sector(slot_base(st, slot))) {
        return TILES_SAMPLE_ERR_FLASH;
    }
    memset(&st->load, 0, sizeof(st->load));
    st->load.active = true;
    st->load.slot = slot;
    st->load.info = *info;
    st->load.next_page = TILES_SAMPLE_HEADER_BYTES;
    st->load.erased_to = TILES_SAMPLE_SECTOR_BYTES;
    return TILES_SAMPLE_OK;
}

/* Programs the filled page, erasing its sector first if the data just got
 * there. */
static bool flush_page(tiles_slot_store_t *st) {
    uint32_t base = slot_base(st, st->load.slot);
    if (st->load.next_page >= st->load.erased_to) {
        if (!st->ops->erase_sector(base + st->load.erased_to)) {
            return false;
        }
        st->load.erased_to += TILES_SAMPLE_SECTOR_BYTES;
    }
    if (!st->ops->program_page(base + st->load.next_page, st->load.page)) {
        return false;
    }
    st->load.next_page += TILES_SAMPLE_PAGE_BYTES;
    st->load.fill = 0;
    return true;
}

tiles_sample_result_t tiles_slot_store_write(tiles_slot_store_t *st, const uint8_t *data, uint32_t len) {
    if (!st->load.active) {
        return TILES_SAMPLE_ERR_IDLE;
    }
    if (len > tiles_sample_audio_bytes(&st->load.info) - st->load.received) {
        tiles_slot_store_abort(st);
        return TILES_SAMPLE_ERR_SIZE;
    }
    while (len > 0u) {
        uint32_t n = TILES_SAMPLE_PAGE_BYTES - st->load.fill;
        n = n < len ? n : len;
        memcpy(&st->load.page[st->load.fill], data, n);
        st->load.fill += n;
        st->load.received += n;
        data += n;
        len -= n;
        if (st->load.fill == TILES_SAMPLE_PAGE_BYTES && !flush_page(st)) {
            tiles_slot_store_abort(st);
            return TILES_SAMPLE_ERR_FLASH;
        }
    }
    return TILES_SAMPLE_OK;
}

tiles_sample_result_t tiles_slot_store_finish(tiles_slot_store_t *st) {
    if (!st->load.active) {
        return TILES_SAMPLE_ERR_IDLE;
    }
    uint32_t bytes = tiles_sample_audio_bytes(&st->load.info);
    if (st->load.received != bytes) {
        tiles_slot_store_abort(st);
        return TILES_SAMPLE_ERR_SIZE;
    }
    if (st->load.fill > 0u) {
        memset(&st->load.page[st->load.fill], 0xFF, TILES_SAMPLE_PAGE_BYTES - st->load.fill);
        if (!flush_page(st)) {
            tiles_slot_store_abort(st);
            return TILES_SAMPLE_ERR_FLASH;
        }
    }
    /* What flash holds, not what arrived, must match the sender's CRC. */
    uint32_t base = tiles_slot_store_data_offset(st, st->load.slot);
    uint32_t crc = 0u;
    for (uint32_t done = 0; done < bytes;) {
        uint8_t buf[TILES_SAMPLE_PAGE_BYTES];
        uint32_t n = bytes - done < sizeof(buf) ? bytes - done : sizeof(buf);
        if (!st->ops->read(base + done, buf, n)) {
            tiles_slot_store_abort(st);
            return TILES_SAMPLE_ERR_FLASH;
        }
        crc = tiles_kv_crc32(crc, buf, n);
        done += n;
    }
    if (crc != st->load.info.audio_crc) {
        tiles_slot_store_abort(st);
        return TILES_SAMPLE_ERR_CRC;
    }
    uint8_t hdr[TILES_SAMPLE_HEADER_BYTES];
    if (!tiles_sample_header_encode(&st->load.info, hdr) || !st->ops->program_page(slot_base(st, st->load.slot), hdr)) {
        tiles_slot_store_abort(st);
        return TILES_SAMPLE_ERR_FLASH;
    }
    uint8_t slot = st->load.slot;
    st->info[slot] = st->load.info;
    st->have[slot] = true;
    st->load.active = false;
    changed(st, slot);
    return TILES_SAMPLE_OK;
}

void tiles_slot_store_abort(tiles_slot_store_t *st) {
    st->load.active = false;
}

uint32_t tiles_slot_store_remaining(const tiles_slot_store_t *st) {
    return st->load.active ? tiles_sample_audio_bytes(&st->load.info) - st->load.received : 0u;
}

bool tiles_slot_store_info(const tiles_slot_store_t *st, uint8_t slot, tiles_sample_info_t *info) {
    if (slot >= st->count || !st->have[slot]) {
        return false;
    }
    *info = st->info[slot];
    return true;
}

tiles_sample_result_t tiles_slot_store_delete(tiles_slot_store_t *st, uint8_t slot) {
    if (st->ops == NULL) {
        return TILES_SAMPLE_ERR_NO_STORAGE;
    }
    if (slot >= st->count) {
        return TILES_SAMPLE_ERR_SLOT;
    }
    if (st->load.active && st->load.slot == slot) {
        return TILES_SAMPLE_ERR_BUSY;
    }
    if (!st->have[slot]) {
        return TILES_SAMPLE_OK;
    }
    st->have[slot] = false;
    changed(st, slot);
    uint8_t zeros[TILES_SAMPLE_PAGE_BYTES];
    memset(zeros, 0, sizeof(zeros)); /* programming only clears bits: the magic goes */
    return st->ops->program_page(slot_base(st, slot), zeros) ? TILES_SAMPLE_OK : TILES_SAMPLE_ERR_FLASH;
}

const char *tiles_sample_result_name(tiles_sample_result_t r) {
    switch (r) {
    case TILES_SAMPLE_OK:
        return "ok";
    case TILES_SAMPLE_ERR_NO_STORAGE:
        return "no-storage";
    case TILES_SAMPLE_ERR_SLOT:
        return "bad-slot";
    case TILES_SAMPLE_ERR_INFO:
        return "bad-format";
    case TILES_SAMPLE_ERR_BUSY:
        return "busy";
    case TILES_SAMPLE_ERR_IDLE:
        return "no-load";
    case TILES_SAMPLE_ERR_SIZE:
        return "size";
    case TILES_SAMPLE_ERR_FLASH:
        return "flash";
    case TILES_SAMPLE_ERR_CRC:
        return "crc";
    }
    return "unknown";
}
