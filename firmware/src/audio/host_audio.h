#pragma once

/* The computer's sound on its way to TILES's jack (README.md, "TILES as a
 * sound card"): when to take it from USB's buffer, and its sum with
 * TILES's own. Core 1; no hardware, tested natively. */

#include <stdbool.h>
#include <stdint.h>

#define TILES_HOST_AUDIO_FRAME_BYTES 6u /* stereo, 24 bits in 3 bytes */
/* USB's buffer, kept half full (3 ms) by the rate TILES asks for. */
#define TILES_HOST_AUDIO_BUFFER_FRAMES 288u
#define TILES_HOST_AUDIO_BLOCK_FRAMES 16u
#define TILES_HOST_AUDIO_BLOCK_BYTES (TILES_HOST_AUDIO_BLOCK_FRAMES * TILES_HOST_AUDIO_FRAME_BYTES)

typedef struct {
    bool going;    /* taking; from half a buffer on */
    float gain;    /* the sum's, under 1 only while the two pass full scale */
    uint32_t gaps; /* times the buffer ran dry under a sound that went on after */
    bool sounding; /* the last block wasn't silence */
    bool dry;
} tiles_host_audio_t;

void tiles_host_audio_start(tiles_host_audio_t *h);

/* Whether to take a block, `ready` frames being in the buffer: after a
 * start or a gap not before half of it is full. */
bool tiles_host_audio_take(tiles_host_audio_t *h, uint32_t ready);

/* Adds a block of the computer's to TILES's (left-justified int32), bit for
 * bit while the two fit; past full scale they're turned down, not clipped.
 * Silence costs next to nothing: a computer that only records sends it. */
void tiles_host_audio_add(tiles_host_audio_t *h, int32_t *block, const uint32_t *pcm);

/* A save waits for the computer's sound, 30 s at most, or an evening
 * of its music would leave TILES unsaved. Times are time_us_32()'s: their
 * differences survive its wrap, a count of ms made from it wouldn't. */
#define TILES_HOST_AUDIO_HEARD_US 200000u
#define TILES_HOST_AUDIO_WAIT_US 30000000u

typedef struct {
    bool waiting;
    uint32_t since_us;
} tiles_host_wait_t;

/* Whether its sound, last heard at `sound_us`, holds up a save now. */
static inline bool tiles_host_audio_wait(tiles_host_wait_t *w, bool on, uint32_t sound_us, uint32_t now_us) {
    if (!on || now_us - sound_us > TILES_HOST_AUDIO_HEARD_US) {
        w->waiting = false;
        return false;
    }
    if (!w->waiting) {
        *w = (tiles_host_wait_t){true, now_us};
    }
    return now_us - w->since_us < TILES_HOST_AUDIO_WAIT_US;
}
