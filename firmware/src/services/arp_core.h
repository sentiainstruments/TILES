#pragma once

/* The Arp layout's note picker: the pads held play one at a time, from the
 * lowest note up and round again, a step apart. Plain C, tested on the
 * computer (test/test_arp_core.c). */

#include <stdbool.h>
#include <stdint.h>

#define TILES_ARP_PADS 24u
/* 1/8 of the clock's 24 pulses a beat; the side wheel's to change. */
#define TILES_ARP_STEP_PULSES 12u
/* A note's length within its step (first guess). */
#define TILES_ARP_GATE_PULSES 7u

typedef struct {
    uint8_t note[TILES_ARP_PADS];
    uint8_t velocity[TILES_ARP_PADS]; /* 0: not held */
    uint8_t held;                     /* how many are */
    uint8_t sounding;                 /* pad 1-24, or 0 */
    uint8_t last_pad, last_note;      /* the last step's: the next goes up from it */
    uint32_t on_at, last_at;          /* in pulses */
} tiles_arp_t;

/* A step's pads: `off` ends, then `on` starts; 0: none. */
typedef struct {
    uint8_t off, on;
} tiles_arp_step_t;

/* Pad 1-24 held. True: the first one, which plays at once; the rest wait
 * for their step. */
bool tiles_arp_press(tiles_arp_t *a, uint8_t pad, uint8_t note, uint8_t velocity);
/* Pad let go. True: its note was sounding, and ends now. */
bool tiles_arp_release(tiles_arp_t *a, uint8_t pad);
/* To pulse `at`, on or off the grid; `jumped`: another clock, or a start. */
tiles_arp_step_t tiles_arp_advance(tiles_arp_t *a, uint32_t at, bool jumped);
