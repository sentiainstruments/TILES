#pragma once

/* Slots in a flash region, each a header page (sample_slot.h's) then its
 * data, loaded as a stream: the drum samples (sample_store.h) and the
 * imported wavetables (wt_store.h), a store each. Loading: begin erases
 * the slot's first sector (it reads empty from then on), the data is
 * programmed a page at a time, each further sector erased as the data
 * reaches it, then finish reads it all back, checks the CRC and programs
 * the header last. A load cut off anywhere leaves an empty slot, never a
 * broken one. Plain C; tested in test/test_sampler.c and test_wt_store.c
 * against a simulated flash that loses power mid-write. */

#include <stdbool.h>
#include <stdint.h>

#include "sample_slot.h"

#define TILES_SAMPLE_SECTOR_BYTES 4096u
#define TILES_SAMPLE_PAGE_BYTES 256u

/* Offsets count from the start of the store's region. */
typedef struct {
    bool (*read)(uint32_t offset, uint8_t *buf, uint32_t len);
    bool (*erase_sector)(uint32_t offset);
    bool (*program_page)(uint32_t offset, const uint8_t *buf); /* TILES_SAMPLE_PAGE_BYTES */
} tiles_sample_flash_ops_t;

typedef enum {
    TILES_SAMPLE_OK = 0,
    TILES_SAMPLE_ERR_NO_STORAGE,
    TILES_SAMPLE_ERR_SLOT,
    TILES_SAMPLE_ERR_INFO,  /* channels, length or name not storable */
    TILES_SAMPLE_ERR_BUSY,  /* a load is under way */
    TILES_SAMPLE_ERR_IDLE,  /* write/finish without begin */
    TILES_SAMPLE_ERR_SIZE,  /* more or fewer bytes than announced */
    TILES_SAMPLE_ERR_FLASH, /* an erase or program failed */
    TILES_SAMPLE_ERR_CRC,   /* what flash holds isn't what was sent */
} tiles_sample_result_t;

/* One store; its owner fills the first five fields (the arrays `count`
 * long) and leaves the rest zero. */
typedef struct {
    const tiles_sample_flash_ops_t *ops; /* NULL: no storage */
    uint8_t count;
    uint32_t slot_bytes;                            /* whole sectors */
    bool (*valid)(const tiles_sample_info_t *info); /* what it takes */
    void (*changed)(uint8_t slot);                  /* filled or emptied (before its flash is erased) */
    bool *have;
    tiles_sample_info_t *info;
    struct {
        bool active;
        uint8_t slot;
        tiles_sample_info_t info;
        uint32_t received;  /* data bytes */
        uint32_t next_page; /* offset in the slot of the page being filled */
        uint32_t erased_to; /* offset in the slot below which it is erased */
        uint32_t fill;
        uint8_t page[TILES_SAMPLE_PAGE_BYTES];
    } load;
} tiles_slot_store_t;

/* Finds the filled slots, telling `changed` about each. */
void tiles_slot_store_init(tiles_slot_store_t *st);

/* info->audio_crc is the CRC-32 of the data bytes to come. */
tiles_sample_result_t tiles_slot_store_begin(tiles_slot_store_t *st, uint8_t slot, const tiles_sample_info_t *info);
tiles_sample_result_t tiles_slot_store_write(tiles_slot_store_t *st, const uint8_t *data, uint32_t len);
tiles_sample_result_t tiles_slot_store_finish(tiles_slot_store_t *st);
void tiles_slot_store_abort(tiles_slot_store_t *st);
/* Data bytes the load under way still expects (0: none under way). */
uint32_t tiles_slot_store_remaining(const tiles_slot_store_t *st);

bool tiles_slot_store_info(const tiles_slot_store_t *st, uint8_t slot, tiles_sample_info_t *info);
/* Empties a slot by clearing its header (one page program, no erase). */
tiles_sample_result_t tiles_slot_store_delete(tiles_slot_store_t *st, uint8_t slot);

/* Where a slot's data starts in the region (after its header). */
uint32_t tiles_slot_store_data_offset(const tiles_slot_store_t *st, uint8_t slot);

const char *tiles_sample_result_name(tiles_sample_result_t r);
