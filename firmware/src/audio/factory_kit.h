#pragma once

/* Written by tools/drum_kit/make_kit.py: where each drum of the built-in kit
 * is in factory_kit.bin (16-bit, 48 kHz; factory_kit.S puts it in flash). */

#include <stdint.h>

typedef struct {
    uint8_t channels;
    uint32_t frames, at; /* bytes into it */
} tiles_factory_drum_t;

static const tiles_factory_drum_t k_factory_kit[8] = {
    {1u, 16320u, 0u}, /* kick */
    {2u, 19200u, 32640u}, /* snare */
    {2u, 4560u, 109440u}, /* hat */
    {1u, 8160u, 127680u}, /* ghost */
    {2u, 19200u, 144000u}, /* open */
    {1u, 5760u, 220800u}, /* rim */
    {2u, 50400u, 232320u}, /* ride */
    {1u, 44160u, 433920u}, /* sub */
};
