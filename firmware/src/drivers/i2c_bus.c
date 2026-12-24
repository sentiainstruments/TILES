#include "i2c_bus.h"

#include "../board/board_init.h"

#include "pico/time.h"

#include <string.h>

/* 5 ms: ample for the longest transaction here (a few bytes at 400 kHz),
 * and turns a wedged bus into a bounded failure. */
#define TILES_I2C_TIMEOUT_US 5000u

typedef struct {
    bool running, ok;
    uint8_t len;
    uint32_t start_us;
    uint8_t data[TILES_I2C_SPLIT_MAX];
} split_read_t;
static split_read_t s_split[2];

/* Waits for a started read's STOP and takes its bytes. */
static void split_settle(i2c_inst_t *bus) {
    split_read_t *r = &s_split[i2c_get_index(bus)];
    if (!r->running) {
        return;
    }
    i2c_hw_t *hw = i2c_get_hw(bus);
    bool whole;
    while (!(whole = (hw->raw_intr_stat & I2C_IC_RAW_INTR_STAT_STOP_DET_BITS) != 0u && hw->rxflr == r->len) &&
           hw->tx_abrt_source == 0u && time_us_32() - r->start_us < TILES_I2C_TIMEOUT_US) {
        tight_loop_contents();
    }
    r->running = false;
    r->ok = whole;
    if (!r->ok) {
        board_i2c_recover_bus(bus); /* resets the controller, its flags and FIFOs */
        return;
    }
    (void)hw->clr_stop_det;
    for (uint8_t i = 0; i < r->len; i++) {
        r->data[i] = (uint8_t)hw->data_cmd;
    }
}

void tiles_i2c_read_reg_start(i2c_inst_t *bus, uint8_t addr, uint8_t reg, size_t len) {
    split_settle(bus);
    split_read_t *r = &s_split[i2c_get_index(bus)];
    i2c_hw_t *hw = i2c_get_hw(bus);
    r->len = (uint8_t)(len < TILES_I2C_SPLIT_MAX ? len : TILES_I2C_SPLIT_MAX);
    r->start_us = time_us_32();
    r->running = true;
    /* The SDK's read returns before its STOP is out: that STOP would pass
     * for this read's. */
    while ((hw->status & I2C_IC_STATUS_MST_ACTIVITY_BITS) != 0u && time_us_32() - r->start_us < TILES_I2C_TIMEOUT_US) {
        tight_loop_contents();
    }
    hw->enable = 0;
    hw->tar = addr;
    hw->enable = 1;
    (void)hw->clr_tx_abrt;
    (void)hw->clr_stop_det;
    hw->data_cmd = reg;
    for (uint8_t i = 0; i < r->len; i++) {
        hw->data_cmd = I2C_IC_DATA_CMD_CMD_BITS | (i == 0u ? I2C_IC_DATA_CMD_RESTART_BITS : 0u) |
                       (i + 1u == r->len ? I2C_IC_DATA_CMD_STOP_BITS : 0u);
    }
}

bool tiles_i2c_read_reg_finish(i2c_inst_t *bus, uint8_t *dst, size_t len) {
    split_settle(bus);
    split_read_t *r = &s_split[i2c_get_index(bus)];
    if (!r->ok || len != r->len) {
        return false;
    }
    r->ok = false; /* taken */
    memcpy(dst, r->data, len);
    return true;
}

bool tiles_i2c_write(i2c_inst_t *bus, uint8_t addr, const uint8_t *src, size_t len, bool nostop) {
    split_settle(bus);
    bool ok = i2c_write_timeout_us(bus, addr, src, len, nostop, TILES_I2C_TIMEOUT_US) == (int)len;
    if (!ok) {
        board_i2c_recover_bus(bus);
    }
    return ok;
}

bool tiles_i2c_read(i2c_inst_t *bus, uint8_t addr, uint8_t *dst, size_t len, bool nostop) {
    split_settle(bus);
    /* The SDK's own wait for TX FIFO room ignores its timeout (see the header),
     * so do it here first. */
    absolute_time_t fifo_deadline = make_timeout_time_us(TILES_I2C_TIMEOUT_US);
    while (i2c_get_write_available(bus) == 0) {
        if (time_reached(fifo_deadline)) {
            board_i2c_recover_bus(bus);
            return false;
        }
        tight_loop_contents();
    }

    bool ok = i2c_read_timeout_us(bus, addr, dst, len, nostop, TILES_I2C_TIMEOUT_US) == (int)len;
    if (!ok) {
        board_i2c_recover_bus(bus);
    }
    return ok;
}
