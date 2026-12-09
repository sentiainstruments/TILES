#pragma once

/* One RAM area for the effects' delay lines (audio/fx.c), the biggest user
 * of memory on the board. The pad capture (diagnostics/capture.c) borrows
 * it while the delay and reverb go quiet, and gives it back on CAPTURE
 * RELEASE; the granular tape borrows the delay's line (audio_engine.c). */

#include <stdbool.h>
#include <stdint.h>

/* The plate (40,960) and the ping-pong delay (48,016), both at 24 kHz,
 * and the ensemble (4,096). */
#define TILES_FX_MEMORY_BYTES 93072u

/* The area. */
void *tiles_fx_memory(void);

/* Controller mode never starts the sound (a mode switch restarts TILES),
 * so the sequencer's and drum mode's patterns live at the front of the
 * area instead (firmware/README.md, "RAM"). Once at boot, before them. */
void tiles_fx_memory_controller_mode(void);

/* `bytes` after the parts already taken (NULL if the area can't hold
 * them). Controller mode: cleared, the caller's for good, and a borrow
 * gets only what's after them. Standalone: the same place, the effects'
 * to use; the caller's feature isn't offered there and leaves it alone. */
void *tiles_fx_memory_take(uint32_t bytes);

/* What a borrow gets. */
uint32_t tiles_fx_memory_borrow_bytes(void);

/* Core 1, once its effects run: from then on a borrow waits for it. */
void tiles_fx_memory_activate(void);

/* Core 0: the area for a while, the effects going quiet first (core 1 lets
 * go between two render blocks); NULL if it didn't within 20 ms. */
void *tiles_fx_memory_borrow(void);

/* Core 0: back to the effects, which clear it before using it again. */
void tiles_fx_memory_return(void);

bool tiles_fx_memory_lent(void);

/* Core 1, every pass: lets go of the area, or takes it back cleared. */
void tiles_fx_memory_service(void);

/* Core 1, just before the area is lent: whatever still writes into it
 * stops (the granular tape's copy, audio_engine.c). */
void tiles_fx_memory_set_lend_hook(void (*hook)(void));
