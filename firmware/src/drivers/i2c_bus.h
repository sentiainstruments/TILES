#pragma once

#include "hardware/i2c.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bounded I2C transactions for every driver, closing two pico-sdk 2.3.0
 * gaps: the read's unbounded wait for TX FIFO room (done here against our
 * deadline), and no recovery after a timeout (any failure recovers the bus,
 * so the next transaction starts clean). */

/* Same arguments as i2c_write_timeout_us(). True iff every byte was
 * acknowledged; recovers the bus before returning false. */
bool tiles_i2c_write(i2c_inst_t *bus, uint8_t addr, const uint8_t *src, size_t len, bool nostop);

/* Same arguments as i2c_read_timeout_us(). True iff every byte was read;
 * recovers the bus before returning false. */
bool tiles_i2c_read(i2c_inst_t *bus, uint8_t addr, uint8_t *dst, size_t len, bool nostop);

/* A register read in two halves, so the wait (~120 us) overlaps other work:
 * start queues it all in the controller, finish waits for what is left.
 * One a bus at a time; any transaction above on that bus waits for it first
 * and keeps its bytes for finish. */
#define TILES_I2C_SPLIT_MAX 6u
void tiles_i2c_read_reg_start(i2c_inst_t *bus, uint8_t addr, uint8_t reg, size_t len);

/* True iff every byte of the started read came; recovers the bus before
 * returning false. `len` as started. */
bool tiles_i2c_read_reg_finish(i2c_inst_t *bus, uint8_t *dst, size_t len);
