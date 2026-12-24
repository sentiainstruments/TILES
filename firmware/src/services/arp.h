#pragma once

/* The Arp layout: Melodic's pads, its held notes one at a time from the
 * lowest up, on the clock's eighths (arp_core.h). expression.c plays the
 * pads as in Melodic, each on its own channel with its pressure and bend,
 * and leaves the Note-Ons and Note-Offs to this. With the clock stopped it
 * runs at the tempo from the first press. */

#include "midi_clock.h"

#include <stdbool.h>
#include <stdint.h>

/* Its menu pad, underglow, root notes and held pads. */
#define TILES_ARP_COLOR_R 0.0f
#define TILES_ARP_COLOR_G 1.0f
#define TILES_ARP_COLOR_B 0.2f

/* The layout comes on, or goes: what it holds ends. */
void tiles_arp_set_on(bool on);
bool tiles_arp_is_on(void);
/* A pad's note begins. True: send its Note-On now; false: its step will. */
bool tiles_arp_note_on(uint8_t pad, uint8_t channel, uint8_t note, uint8_t velocity);
/* A pad's note ends. True: send its Note-Off now; false: it isn't sounding. */
bool tiles_arp_note_off(uint8_t pad);
/* With the other clocked parts, every scan and tick (op_mode.c). */
void tiles_arp_play(tiles_midi_clock_state_t clock);
/* The pad sounding now, 1-24, or 0: the lights'. */
uint8_t tiles_arp_sounding_pad(void);
