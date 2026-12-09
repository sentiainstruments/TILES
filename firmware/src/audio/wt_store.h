#pragma once

/* Imported wavetables: 8 slots in flash (a slot_store.h store), each 8
 * frames of one cycle, 1024 samples a frame, 16-bit little-endian mono,
 * frame after frame (16 KB). They play as wavetable banks
 * TILES_WT_USER_FIRST + slot (wavetable.h), built like the factory ones.
 * The sender converts (a WAV of cycles: tools/tiles_control.py). Plain C
 * over the flash ops; tested in test/test_wt_store.c. */

#include <stdbool.h>
#include <stdint.h>

#include "slot_store.h"
#include "wavetable.h"

#define TILES_WT_STORE_SLOTS TILES_WT_USER_BANKS
#define TILES_WT_STORE_FRAME_SAMPLES TILES_WT_FFT_MAX
#define TILES_WT_STORE_SAMPLES (TILES_WT_FRAMES * TILES_WT_STORE_FRAME_SAMPLES)
#define TILES_WT_STORE_BYTES (TILES_WT_STORE_SAMPLES * 2u)
#define TILES_WT_STORE_SLOT_BYTES (5u * TILES_SAMPLE_SECTOR_BYTES) /* the header page and 16 KB */

/* Finds the slots and gives the wavetable builder its user banks.
 * ops NULL: no storage (they read empty). */
void tiles_wt_store_init(const tiles_sample_flash_ops_t *ops);

/* Slot 0-7; crc: the CRC-32 of the TILES_WT_STORE_BYTES to come. */
tiles_sample_result_t tiles_wt_store_begin(uint8_t slot, uint32_t crc, const char *name);
tiles_sample_result_t tiles_wt_store_write(const uint8_t *data, uint32_t len);
tiles_sample_result_t tiles_wt_store_finish(void);
void tiles_wt_store_abort(void);
uint32_t tiles_wt_store_remaining(void);

bool tiles_wt_store_info(uint8_t slot, tiles_sample_info_t *info);
/* A filled slot's bytes from `offset` (of TILES_WT_STORE_BYTES), as imported. */
bool tiles_wt_store_read(uint8_t slot, uint32_t offset, uint8_t *buf, uint32_t len);
tiles_sample_result_t tiles_wt_store_delete(uint8_t slot);
