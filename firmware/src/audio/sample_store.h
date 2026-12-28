#pragma once

/* The 8 sample slots in flash: loading one (a stream of bytes, as the
 * settings link receives them), deleting one, and finding them at boot.
 * Each change is handed to the sampler (sampler.h; a long one leaves it the
 * built-in drum) and to the granular sounds (grain_tape.h). Plain C over the flash
 * ops below, so test/test_sampler.c runs it against a simulated flash
 * that loses power mid-write.
 *
 * The loading rules are slot_store.h's (this is one of its stores). */

#include <stdbool.h>
#include <stdint.h>

#include "slot_store.h"

/* The built-in kit, which a slot plays while no sample is loaded in it
 * (`audio`: factory_kit.bin, at flash_offset). Before init; without it an
 * empty slot is silent. */
void tiles_sample_store_set_factory(const uint8_t *audio, uint32_t flash_offset);

/* Finds the slots and hands each on. ops NULL: no storage. The region: where
 * it starts in flash (for streaming), and as memory (for the grains). */
void tiles_sample_store_init(const tiles_sample_flash_ops_t *ops, uint32_t region_flash_offset, const uint8_t *region);

/* Slot 0-7. info->audio_crc is the CRC-32 of the audio bytes to come. */
tiles_sample_result_t tiles_sample_store_begin(uint8_t slot, const tiles_sample_info_t *info);
tiles_sample_result_t tiles_sample_store_write(const uint8_t *data, uint32_t len);
tiles_sample_result_t tiles_sample_store_finish(void);
/* Drops a load (the slot stays empty). */
void tiles_sample_store_abort(void);
/* Audio bytes the load under way still expects (0: none under way). */
uint32_t tiles_sample_store_remaining(void);

/* The sample loaded in a slot; false if none (the built-in kit's doesn't count). */
bool tiles_sample_store_info(uint8_t slot, tiles_sample_info_t *info);

/* Empties a slot by clearing its header (one page program, no erase). */
tiles_sample_result_t tiles_sample_store_delete(uint8_t slot);

