#pragma once
#include <stdbool.h>
#include <stdint.h>
bool tud_midi_n_packet_read(uint8_t itf, uint8_t packet[4]);
bool tud_midi_n_packet_write(uint8_t itf, const uint8_t packet[4]);
bool tud_midi_mounted(void);
