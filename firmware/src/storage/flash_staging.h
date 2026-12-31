#pragma once

/* One work buffer for what is done within a single call on core 0's loop:
 * a save built and written (op_mode's sectors, content.c's next blob), a
 * step of a wavetable's build (audio_engine.c). None keeps it across calls,
 * so they share it. */

#include <stdint.h>

#define TILES_FLASH_STAGING_BYTES 4096u

uint8_t *tiles_flash_staging(void);
