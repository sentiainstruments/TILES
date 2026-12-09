#pragma once

/* A quadrature encoder's steps, counted by PIO (quadrature.pio): no CPU
 * until it's read, no lost edges between reads (the FIFO holds 8 changes;
 * more between two reads only loses the extra). */

#include <stdbool.h>
#include <stdint.h>

#include "hardware/pio.h"

typedef struct {
    PIO pio;
    uint sm;
    uint8_t last;  /* the last state decoded */
    int16_t quarters; /* quarter steps not yet a detent */
    uint8_t per_detent; /* quarter steps a detent */
    int8_t sign;        /* +1, or -1 to turn the direction round */
} tiles_quadrature_t;

/* Phases on pin_a and pin_a + 1. False if no PIO room. */
bool tiles_quadrature_init(tiles_quadrature_t *q, uint pin_a, uint8_t quarters_per_detent, int8_t sign);

/* Detents since the last call (positive: clockwise, per `sign`). */
int16_t tiles_quadrature_take(tiles_quadrature_t *q);
