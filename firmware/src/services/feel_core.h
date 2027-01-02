#pragma once

/* From how loud a note is and how the hand holds it to its pad's motor:
 * a held note's strength, made for a small motor that takes ~30 ms to spin
 * up and longer to stop. Plain C, tested on the computer
 * (test/test_feel_core.c); haptics.c drives the motors with it. */

#include "feel.h"

#include <stdbool.h>
#include <stdint.h>

/* One pad's note. */
typedef struct {
    float peak;  /* its loudest of late: 1 is that */
    float held;  /* its strength, slowly followed: what moves is felt more than what stays */
    float motor; /* the drive, as fast as the motor turns */
} tiles_feel_state_t;

void tiles_feel_start(tiles_feel_state_t *s);

/* dt_ms on (at most 50 taken): `energy` and `routes` as the sound engine gives them
 * (tiles_audio_engine_feel()), `hand` 0..1 (velocity and pressure). The
 * motor's drive, 0..1. */
float tiles_feel_step(tiles_feel_state_t *s, const tiles_feel_t *f, float energy, float routes, float hand, float dt_ms);

/* A drum's pad, from its hit on (a state of zeros): as loud as the drum is
 * now against its own loudest, 0..1, ahead of the motor. `falls`: something else plays that drum, so it only falls from here. */
float tiles_feel_drum(tiles_feel_state_t *s, float energy, bool falls, float dt_ms);

/* The knock a note starts with at this sound's `strike`: how long it lasts
 * (0: none) and its drive, from the whole one's. */
void tiles_feel_knock(float strike, float whole_ms, float whole_drive, float *ms, float *drive);

/* How long at full power a still motor takes to the speed it holds at
 * `level`, 0..1. */
float tiles_feel_spin_ms(float level);

/* The pads a beat is felt on, best first, at most `n` of them into `out`:
 * those under a finger (`touched`, bit 0 pad 1), the ones that `sounds`
 * already first, then silent ones spread over the grid. How many. */
uint8_t tiles_feel_beat_pads(uint32_t touched, uint32_t sounds, uint8_t n, uint8_t *out);
