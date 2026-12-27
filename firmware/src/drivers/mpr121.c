#include "mpr121.h"

#include "i2c_bus.h"

#include <stddef.h>

/* Register addresses, MPR121 datasheet Rev 4, sections 5.2-5.13. */
#define REG_ELE0_7_TOUCH_STATUS 0x00u
#define REG_ELE8_PROX_TOUCH_STATUS 0x01u
#define REG_OUT_OF_RANGE 0x02u

#define REG_MHDR 0x2Bu
#define REG_NHDR 0x2Cu
#define REG_NCLR 0x2Du
#define REG_FDLR 0x2Eu
#define REG_MHDF 0x2Fu
#define REG_NHDF 0x30u
#define REG_NCLF 0x31u
#define REG_FDLF 0x32u
#define REG_NHDT 0x33u
#define REG_NCLT 0x34u
#define REG_FDLT 0x35u

/* Touch threshold for electrode N is 0x41+2N, release 0x42+2N (5.6). */
#define REG_ELE0_TOUCH_THR 0x41u

#define REG_DEBOUNCE 0x5Bu
#define REG_FILTER_GLOBAL_CDC 0x5Cu
#define REG_FILTER_GLOBAL_CDT 0x5Du
#define REG_ECR 0x5Eu
#define REG_AUTOCONFIG0 0x7Bu
#define REG_AUTOCONFIG1 0x7Cu
#define REG_AUTOCONFIG_USL 0x7Du
#define REG_AUTOCONFIG_LSL 0x7Eu
#define REG_AUTOCONFIG_TARGET 0x7Fu
#define REG_SOFT_RESET 0x80u

#define NUM_ELECTRODES 12u
#define ECR_RUN 0x8Fu

/* Charging (5.8-5.11): the chip finds each electrode's current at 1 us, so
 * an untouched pad reads near the target. Limits for 3.3 V (Eqn. 1-3):
 * (3.3 - 0.7) / 3.3 * 256, 90 % and 65 % of it; readings are 4 times these. */
#define AUTOCONFIG_USL 201u
#define AUTOCONFIG_TARGET 181u
#define AUTOCONFIG_LSL 131u
#define AUTOCONFIG0_ON 0x19u         /* 2 retries, BVA as ECR's CL, ACE */
#define AUTOCONFIG1_KEEP_TIME 0x80u  /* SCTS: only the current is searched */
#define CDT_1US 0x40u                /* ESI 1 ms, 4 samples */
#define CDT_HALF_US 0x20u
/* The one setting every electrode can take, for a chip whose search fails:
 * a fifth of the signal, with thresholds to match. */
#define FIXED_TOUCH_THRESHOLD 12u
#define FIXED_RELEASE_THRESHOLD 9u

/* Touch is read every main-loop pass, so this is one of the busiest I2C
 * users; all access goes through drivers/i2c_bus. */

static bool write_reg(i2c_inst_t *bus, uint8_t addr, uint8_t reg, uint8_t value) {
    uint8_t buf[2] = {reg, value};
    return tiles_i2c_write(bus, addr, buf, 2, false);
}

static bool read_regs(i2c_inst_t *bus, uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) {
    if (!tiles_i2c_write(bus, addr, &reg, 1, true)) {
        return false;
    }
    return tiles_i2c_read(bus, addr, buf, len, false);
}

static bool write_thresholds(const tiles_mpr121_t *dev, uint8_t touch, uint8_t release) {
    for (uint8_t e = 0; e < NUM_ELECTRODES; e++) {
        uint8_t reg = (uint8_t)(REG_ELE0_TOUCH_THR + 2u * e);
        if (!write_reg(dev->bus, dev->addr, reg, touch) || !write_reg(dev->bus, dev->addr, (uint8_t)(reg + 1u), release)) {
            return false;
        }
    }
    return true;
}

bool tiles_mpr121_init(tiles_mpr121_t *dev, i2c_inst_t *bus, uint8_t addr, uint8_t touch, uint8_t release) {
    bool search = touch != 0u;
    dev->bus = bus;
    dev->addr = addr;

    /* Soft reset (5.13: write 0x63 to 0x80). Most registers only take writes in
     * Stop Mode, which reset returns to. */
    if (!write_reg(bus, addr, REG_SOFT_RESET, 0x63u)) {
        return false;
    }

    /* Stop Mode explicitly (ECR=0x00) rather than relying on post-reset state. */
    if (!write_reg(bus, addr, REG_ECR, 0x00u)) {
        return false;
    }

    /* Baseline filtering: Freescale's quickstart values (5.5). */
    static const struct {
        uint8_t reg;
        uint8_t value;
    } filter_regs[] = {
        {REG_MHDR, 0x01u}, {REG_NHDR, 0x01u}, {REG_NCLR, 0x00u}, {REG_FDLR, 0x00u},
        {REG_MHDF, 0x01u}, {REG_NHDF, 0x01u}, {REG_NCLF, 0xFFu}, {REG_FDLF, 0x02u},
        {REG_NHDT, 0x00u}, {REG_NCLT, 0x00u}, {REG_FDLT, 0x00u},
    };
    for (size_t i = 0; i < sizeof(filter_regs) / sizeof(filter_regs[0]); i++) {
        if (!write_reg(bus, addr, filter_regs[i].reg, filter_regs[i].value)) {
            return false;
        }
    }

    if (!write_thresholds(dev, search ? touch : FIXED_TOUCH_THRESHOLD, search ? release : FIXED_RELEASE_THRESHOLD)) {
        return false;
    }

    /* No debounce (threshold hysteresis only). */
    if (!write_reg(bus, addr, REG_DEBOUNCE, 0x00u)) {
        return false;
    }

    /* Global charge/filter settings (5.8). CDC (0x5C) stays at the reset default
     * 0x10 (FFI 6 samples, 16 uA), where the search starts. CDT (0x5D) sets ESI
     * to 1 ms instead of the 16 ms default: the chip's sample interval is a
     * latency floor polling can't beat. A full scan at 1 us is ~144 us
     * (6 samples x 2 us x 12 electrodes), well inside 1 ms. */
    if (!write_reg(bus, addr, REG_FILTER_GLOBAL_CDC, 0x10u) ||
        !write_reg(bus, addr, REG_FILTER_GLOBAL_CDT, search ? CDT_1US : CDT_HALF_US)) {
        return false;
    }
    if (search && (!write_reg(bus, addr, REG_AUTOCONFIG_USL, AUTOCONFIG_USL) ||
                   !write_reg(bus, addr, REG_AUTOCONFIG_LSL, AUTOCONFIG_LSL) ||
                   !write_reg(bus, addr, REG_AUTOCONFIG_TARGET, AUTOCONFIG_TARGET) ||
                   !write_reg(bus, addr, REG_AUTOCONFIG1, AUTOCONFIG1_KEEP_TIME) ||
                   !write_reg(bus, addr, REG_AUTOCONFIG0, AUTOCONFIG0_ON))) {
        return false;
    }

    /* Run Mode (5.11): CL=10b (baseline tracking, seeded from the first
     * reading), no proximity channel, all 12 electrodes -> 0x8F. */
    return write_reg(bus, addr, REG_ECR, ECR_RUN);
}

uint16_t tiles_mpr121_read_touched(tiles_mpr121_t *dev, bool *ok) {
    tiles_mpr121_touched_start(dev);
    return tiles_mpr121_touched_finish(dev, ok);
}

void tiles_mpr121_touched_start(tiles_mpr121_t *dev) {
    tiles_i2c_read_reg_start(dev->bus, dev->addr, REG_ELE0_7_TOUCH_STATUS, 2);
}

uint16_t tiles_mpr121_touched_finish(tiles_mpr121_t *dev, bool *ok) {
    uint8_t buf[2];
    bool success = tiles_i2c_read_reg_finish(dev->bus, buf, 2);
    if (ok != NULL) {
        *ok = success;
    }
    if (!success) {
        return 0;
    }
    /* buf[0] = ELE0-7; buf[1] bits 0-3 = ELE8-11 (bits 4-7 are not touch data). */
    return (uint16_t)(buf[0] | ((buf[1] & 0x0Fu) << 8));
}

bool tiles_mpr121_running(tiles_mpr121_t *dev) {
    uint8_t ecr;
    return read_regs(dev->bus, dev->addr, REG_ECR, &ecr, 1) && ecr == ECR_RUN;
}

#define REG_ELE0_FILTERED_L 0x04u
#define REG_ELE0_BASELINE 0x1Eu
/* Above the search's upper limit by this much: charged for a finger that has
 * since lifted, close to where readings clip. */
#define TOO_HIGH (AUTOCONFIG_USL + 24u)

bool tiles_mpr121_charge_ok(tiles_mpr121_t *dev, bool *failed) {
    uint8_t oor[2], base[NUM_ELECTRODES];
    *failed = false;
    if (!read_regs(dev->bus, dev->addr, REG_OUT_OF_RANGE, oor, sizeof(oor)) ||
        !read_regs(dev->bus, dev->addr, REG_ELE0_BASELINE, base, sizeof(base))) {
        return true; /* can't tell */
    }
    *failed = oor[0] != 0u || (oor[1] & 0x0Fu) != 0u;
    for (uint8_t e = 0; e < NUM_ELECTRODES; e++) {
        if (base[e] > TOO_HIGH) {
            return false;
        }
    }
    return !*failed;
}

bool tiles_mpr121_read_electrodes(tiles_mpr121_t *dev, uint16_t filtered[12], uint16_t baseline[12]) {
    uint8_t data[2u * NUM_ELECTRODES];
    uint8_t base[NUM_ELECTRODES];
    if (!read_regs(dev->bus, dev->addr, REG_ELE0_FILTERED_L, data, sizeof(data)) ||
        !read_regs(dev->bus, dev->addr, REG_ELE0_BASELINE, base, sizeof(base))) {
        return false;
    }
    for (uint8_t e = 0; e < NUM_ELECTRODES; e++) {
        filtered[e] = (uint16_t)((data[2u * e] | (data[2u * e + 1u] << 8)) & 0x3FFu);
        baseline[e] = (uint16_t)(base[e] << 2);
    }
    return true;
}
