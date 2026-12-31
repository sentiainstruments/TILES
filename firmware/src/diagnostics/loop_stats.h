#pragma once

/* Main-loop pass timing, for finding lag: the average and longest pass of
 * the last completed 1 s window, and the longest since boot. main.c marks
 * each pass; the settings shell's INFO reports it (loop.*). A flash write
 * or a slow I2C burst shows up as a long pass. */

#include <stdint.h>

/* The pass in parts, in main.c's order; each ends where the next starts
 * (timing_tick()'s USB and playback count in the part that calls it). */
typedef enum {
    TILES_LOOP_USB = 0,    /* USB, DIN, MIDI in, the clock, the sound's service */
    TILES_LOOP_KEYS,       /* power, the keys and controls, menus on them */
    TILES_LOOP_TOUCH,
    TILES_LOOP_SHELL,      /* pedal, CV, the settings shell, the Settings menu, games */
    TILES_LOOP_MODES,      /* op_mode, standby, the show */
    TILES_LOOP_LIGHTS,
    TILES_LOOP_HALL,
    TILES_LOOP_EXPRESSION, /* calibration and expression */
    TILES_LOOP_HAPTICS,    /* haptics, the trace, the watchdog */
    TILES_LOOP_PARTS
} tiles_loop_part_t;
#define TILES_LOOP_PART_NAMES "usb,keys,touch,shell,modes,lights,hall,expression,haptics"

typedef struct {
    uint32_t avg_us;      /* last 1 s window */
    uint32_t max_us;      /* last 1 s window */
    uint32_t passes;      /* in that window */
    uint32_t max_ever_us; /* since boot (the first second excluded) */
    uint32_t boot_ms;     /* power-on to the first pass (the boot animation included) */
    uint16_t part_avg_us[TILES_LOOP_PARTS]; /* last 1 s window */
    uint16_t part_max_us[TILES_LOOP_PARTS];
} tiles_loop_stats_t;

/* Call once at the top of every pass with time_us_32(). */
void tiles_loop_stats_mark(uint32_t now_us);
/* At the end of each part, with time_us_32(). */
void tiles_loop_stats_part(tiles_loop_part_t part, uint32_t now_us);

tiles_loop_stats_t tiles_loop_stats_get(void);

/* The part running now (tiles_loop_part_t), 0xFF before the first pass:
 * the crash record reads it (fault.c). */
extern volatile uint8_t g_tiles_loop_part;
