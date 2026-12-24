#include "tca9555.h"

#include "i2c_bus.h"

#define REG_INPUT_0 0x00u
#define REG_CONFIG_0 0x06u

bool tiles_tca9555_init(tiles_tca9555_t *dev, i2c_inst_t *bus, uint8_t addr) {
    dev->bus = bus;
    dev->addr = addr;
    uint8_t config[3] = {REG_CONFIG_0, 0xFFu, 0xFFu}; /* 0x06, then 0x07: all inputs */
    return tiles_i2c_write(bus, addr, config, sizeof(config), false);
}

bool tiles_tca9555_read_port0(const tiles_tca9555_t *dev, uint8_t *pins) {
    tiles_tca9555_port0_start(dev);
    return tiles_tca9555_port0_finish(dev, pins);
}

void tiles_tca9555_port0_start(const tiles_tca9555_t *dev) {
    tiles_i2c_read_reg_start(dev->bus, dev->addr, REG_INPUT_0, 1);
}

bool tiles_tca9555_port0_finish(const tiles_tca9555_t *dev, uint8_t *pins) {
    return tiles_i2c_read_reg_finish(dev->bus, pins, 1);
}
