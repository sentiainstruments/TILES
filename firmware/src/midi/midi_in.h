#pragma once

/* MIDI input: the one reader of USB MIDI and DIN (two readers would race);
 * everything else registers callbacks. Dispatches Real-Time, SysEx and
 * Note-On/Off, with running status; other messages are consumed only. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "midi_ports.h"

void tiles_midi_in_init(void);

/* Reads and parses everything available from USB and DIN,
 * firing callbacks as messages complete. Call every main-loop pass, after
 * tud_task() and BEFORE tiles_midi_clock_scan() (which reacts to these
 * callbacks). */
void tiles_midi_in_scan(void);

/* Fired per Real-Time byte (0xF8 Clock, 0xFA Start, 0xFB Continue, 0xFC
 * Stop), synchronously inside tiles_midi_in_scan(). `now_ms` is read once
 * per scan. */
typedef void (*tiles_midi_in_realtime_callback_t)(uint8_t realtime_byte, uint32_t now_ms);

/* Fired per complete SysEx frame (the bytes between 0xF0 and 0xF7).
 * `data` is valid only during the callback. Oversized frames are dropped,
 * never truncated (MIDI_IN_SYSEX_MAX). `port` is where it arrived. */
typedef void (*tiles_midi_in_sysex_callback_t)(tiles_midi_port_t port, const uint8_t *data, size_t len);

/* Fired per Note-On/Off, running-status aware. `channel` is the raw nibble
 * 0-15. Note-On with velocity 0 and real Note-Off (0x8n) both arrive as
 * note_on=false (velocity 0). From every port: the melodic echo's notes
 * usually arrive on the DAW port (from the TILES DISPLAY device via the
 * control surface script); a MIDI track routed to TILES arrives on MAIN. */
typedef void (*tiles_midi_in_note_callback_t)(uint8_t channel, uint8_t note, uint8_t velocity, bool note_on,
                                               uint32_t now_ms);

/* Fired per Song Position Pointer (0xF2), from the Real-Time source in
 * charge (the clock's), as MIDI beats: sixteenth notes since the song's
 * start. A DAW sends it before a Continue when playing from mid-song. One
 * listener (services/midi_clock.c). */
typedef void (*tiles_midi_in_song_position_callback_t)(uint16_t sixteenths, uint32_t now_ms);
void tiles_midi_in_set_song_position_callback(tiles_midi_in_song_position_callback_t callback);

/* Up to TILES_MIDI_IN_MAX_CALLBACKS listeners per kind, no allocation.
 * False if the table is full. */
#define TILES_MIDI_IN_MAX_CALLBACKS 4u
bool tiles_midi_in_register_realtime_callback(tiles_midi_in_realtime_callback_t callback);
bool tiles_midi_in_register_sysex_callback(tiles_midi_in_sysex_callback_t callback);
bool tiles_midi_in_register_note_callback(tiles_midi_in_note_callback_t callback);

/* The Jacks port's packets since boot (midi_ports.h). */
typedef struct {
    uint32_t to_computer, from_computer, dropped;
} tiles_midi_in_jacks_t;
tiles_midi_in_jacks_t tiles_midi_in_jacks(void);

/* Count of MEANINGFUL events received: Note-On/Off and Real-Time
 * Clock/Start/Continue/Stop, i.e. a DAW playing or an echo running. Not
 * SysEx (Scene Launch feedback arrives whenever Live is open), stray data
 * or Active Sensing. services/standby.c compares it with its last value
 * to keep the screensaver off during playback. Wraps harmlessly. */
uint32_t tiles_midi_in_activity_count(void);
