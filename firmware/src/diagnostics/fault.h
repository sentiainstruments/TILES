#pragma once

/* A hard fault or a panic() on either core is recorded in RAM a reset keeps, and the
 * chip restarts (the watchdog only sees core 0, so a fault on core 1 used
 * to leave USB dead with core 0 running). The next boot reports it in
 * INFO (fault.*). */

#include "fault_record.h"
#include "kv_store.h"

#include <stdbool.h>
#include <stdint.h>

/* First thing in main: keeps the last boot's record, if any. */
void tiles_fault_boot(void);

/* The fault that ended the last boot; NULL if it ended cleanly. */
const tiles_fault_t *tiles_fault_last(void);

/* What TILES is doing, for the record: main.c keeps it up to date. */
tiles_fault_doing_t *tiles_fault_doing(void);

/* What reset the chip before this boot, read at tiles_fault_boot():
 * "watchdog-timer" (a hang, or a restart that lets the watchdog run out:
 * REBOOT APP, picotool), "watchdog-force" (a caught crash), else POWMAN CHIP_RESET's names ("por", "bor" = brown-out,
 * "run" = the RUN pin, "glitch", ...), "none" if no bit. */
const char *tiles_fault_reset_cause(void);
uint32_t tiles_fault_reset_bits(void);

/* The last boot ended in a caught crash. Its restart goes through
 * watchdog_reboot(), which watchdog_enable_caused_reboot() doesn't count. */
bool tiles_fault_restarted(void);

/* Before the main loop (a flash write when the last boot crashed): reads
 * the saved record and saves this boot's. ops NULL: RAM record only. */
void tiles_fault_store_init(const tiles_kv_ops_t *ops, const char *firmware);
/* The last caught crash in flash; NULL if none. */
const tiles_fault_saved_t *tiles_fault_saved(void);
/* Forgets it: a flash write (~50 ms, the sound paused). */
bool tiles_fault_clear(void);

/* Core 1's pulse, bumped by its loop every pass. */
extern volatile uint32_t g_tiles_core1_beat;

/* Core 1, once at its start: lets core 0 interrupt it when it stops. */
void tiles_fault_core1_arm(void);

/* Core 0's loop: core 1 still for a second is recorded as a fault (where
 * it was stuck, if it takes the interrupt) and the chip restarts. */
void tiles_fault_watch_core1(void);
