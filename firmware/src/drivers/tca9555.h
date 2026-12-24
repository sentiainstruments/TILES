#pragma once

/* TCA9555 16-bit I2C GPIO expander, as the First Edition uses it (U16,
 * 0x21): every pin an input, port 0 the keys, the encoder's push, the
 * wheel's click and the jack sense (board_pins.h TILES_KEYS_BIT_*). Not the
 * TCA9554's register map: input port 0 is 0x00, configuration 0x06/0x07. */

#include <stdbool.h>
#include <stdint.h>

#include "hardware/i2c.h"

typedef struct {
    i2c_inst_t *bus;
    uint8_t addr;
} tiles_tca9555_t;

/* Both ports inputs. False on I2C failure. */
bool tiles_tca9555_init(tiles_tca9555_t *dev, i2c_inst_t *bus, uint8_t addr);

/* Port 0's pins (1 = high: a key up, they're active low). False on I2C failure. */
bool tiles_tca9555_read_port0(const tiles_tca9555_t *dev, uint8_t *pins);
/* The same in two halves (i2c_bus.h). */
void tiles_tca9555_port0_start(const tiles_tca9555_t *dev);
bool tiles_tca9555_port0_finish(const tiles_tca9555_t *dev, uint8_t *pins);
