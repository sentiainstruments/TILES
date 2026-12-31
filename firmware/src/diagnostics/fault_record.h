#pragma once

/* What a crash leaves behind (fault.h), and its words for INFO. No
 * hardware here: test/test_fault_record.c. */

#include "kv_store.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t core, pc, lr, psr, cfsr, hfsr, mmfar, bfar, sp;
    uint32_t callers[4]; /* code addresses found up the stack, newest first */
    uint32_t code, code_flash; /* for a pc in RAM code: the word there, and the one loaded from flash.
                                * Different: overwritten. The same, and an undefined instruction
                                * (cfsr 00010000): the chip misread it (clock, voltage) */
    char message[80];    /* a panic's own words ("" for a fault) */
} tiles_fault_t;

#define TILES_DOING_STANDALONE 1u
#define TILES_DOING_COMPUTER_SOUND 2u /* playing through TILES */
#define TILES_DOING_FLASH_WRITE 4u
#define TILES_DOING_PART_BOOT 0xFFu

/* What TILES was doing: main.c's note, up to half a second old, and what
 * the crash adds itself (its time, the flash, the loop's part, the dips). */
typedef struct {
    uint32_t known;       /* 0: a record from before this was kept */
    uint32_t up_us[2];    /* since this boot, low and high word */
    uint32_t wrote_ms;    /* the last flash write on the same clock; 0: none */
    uint16_t idle_s;      /* nothing touched for */
    int16_t temp_c10;
    uint16_t vreg_mv;
    uint8_t sounds[4];    /* each track's, from 1 */
    uint8_t load_pct, voices, drums;
    uint8_t mode;         /* tiles_op_mode_t */
    uint8_t power;        /* tiles_power_mode_t */
    uint8_t part;         /* core 0's: tiles_loop_part_t, or TILES_DOING_PART_BOOT */
    uint8_t dips;         /* chip.h, a bit a detector */
    uint8_t flags;        /* TILES_DOING_* */
} tiles_fault_doing_t;

/* The last caught crash as kept in flash, so it outlives unplugging (until
 * FAULT CLEAR). */
typedef struct {
    tiles_fault_t fault;
    uint32_t count;       /* caught crashes saved since the last clear */
    uint32_t image_bytes; /* the build it happened in, by its size */
    char firmware[16];    /* "alpha.7" */
    tiles_fault_doing_t doing; /* last: version 2 ends before it */
} tiles_fault_saved_t;

#define TILES_FAULT_SAVED_VERSION 3u

/* The saved crash, version 2's too; false and count 0 if there is none. */
bool tiles_fault_saved_read(tiles_kv_t *kv, tiles_fault_saved_t *out);

/* INFO's lines on what it was doing: false past the last (or unknown). */
bool tiles_fault_doing_text(const tiles_fault_doing_t *d, uint8_t line, char *text, size_t cap);

/* "none", or the detectors that saw the core's timing slip: "0,2". */
void tiles_fault_dips_text(uint8_t dips, char *text, size_t cap);
