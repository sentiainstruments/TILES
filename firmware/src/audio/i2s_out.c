#include "i2s_out.h"

#include <stddef.h>

#include "board_pins.h"

#if TILES_BOARD_FIRST_EDITION

#include "audio_hot.h"
#include "i2s_out.pio.h"

#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "pico/time.h"

/* The DAC and amp come on with a sound and wait this long on zeros before
 * it plays (the amp starts in 0.4 ms, the DAC's soft unmute takes ~104
 * samples), then go off after a second of exact zeros, every effect's tail
 * done: off, the supply's LED and motor noise doesn't reach the jack. */
#define WAKE_US 3000u
#define IDLE_HALVES (48000u / TILES_I2S_OUT_HALF_FRAMES)
#define BCK_HZ (64u * 48000u)
#define PIO_CYCLES_A_BIT 5u
#define HALF_WORDS (2u * TILES_I2S_OUT_HALF_FRAMES)
#define HALF_BYTES (HALF_WORDS * 4u)
#define HALF_RING_BITS 8u /* each channel's read address wraps in its half */
_Static_assert(HALF_BYTES == 1u << HALF_RING_BITS, "a half is its channel's ring");
#define QUIET_WORD 0x100 /* 1 LSB of 24, -138 dB */

/* In scratch Y, below core 0's 2 KB stack: main RAM has no room left. */
static int32_t __scratch_y("i2s_out") __attribute__((aligned(HALF_BYTES))) s_half[2][HALF_WORDS];
static PIO s_pio;
static uint s_sm;
static int s_dma[2] = {-1, -1};
static int s_playing = -1; /* the channel last seen busy */
static bool s_due[2];      /* its half played, not filled again yet */
static uint32_t s_underruns;
static bool s_on;          /* XSMT high: DAC and amp on */
static uint32_t s_woke_us;
static uint32_t s_quiet;   /* halves of exact zeros in a row */
static float s_gain;       /* the gain the last half ended on */
static volatile bool s_forced; /* TEST AMP ON: on in silence too (noise tests) */

bool tiles_i2s_out_start(void) {
    gpio_init(TILES_GPIO_DAC_XSMT); /* low: DAC muted, amp off */
    gpio_set_dir(TILES_GPIO_DAC_XSMT, GPIO_OUT);
    uint offset;
    if (!pio_claim_free_sm_and_add_program_for_gpio_range(&tiles_i2s_program, &s_pio, &s_sm, &offset,
                                                          TILES_GPIO_I2S_DIN,
                                                          TILES_GPIO_I2S_LRCK - TILES_GPIO_I2S_DIN + 1u, true)) {
        return false;
    }
    s_dma[0] = dma_claim_unused_channel(false);
    s_dma[1] = dma_claim_unused_channel(false);
    if (s_dma[0] < 0 || s_dma[1] < 0) {
        return false;
    }
    pio_gpio_init(s_pio, TILES_GPIO_I2S_DIN);
    pio_gpio_init(s_pio, TILES_GPIO_I2S_BCK);
    pio_gpio_init(s_pio, TILES_GPIO_I2S_LRCK);
    pio_sm_set_consecutive_pindirs(s_pio, s_sm, TILES_GPIO_I2S_DIN, 1u, true);
    pio_sm_set_consecutive_pindirs(s_pio, s_sm, TILES_GPIO_I2S_BCK, 2u, true);
    pio_sm_config c = tiles_i2s_program_get_default_config(offset);
    sm_config_set_out_pins(&c, TILES_GPIO_I2S_DIN, 1u);
    sm_config_set_sideset_pins(&c, TILES_GPIO_I2S_BCK);
    sm_config_set_out_shift(&c, false, true, 32u);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    /* An integer divider (15 at 230.4 MHz, 20 at 307.2) keeps BCK free of jitter. */
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (float)(BCK_HZ * PIO_CYCLES_A_BIT));
    pio_sm_init(s_pio, s_sm, offset, &c);
    pio_sm_exec(s_pio, s_sm, pio_encode_set(pio_x, 30u));

    for (uint32_t h = 0; h < 2u; h++) {
        for (uint32_t i = 0; i < HALF_WORDS; i++) {
            s_half[h][i] = 0;
        }
        dma_channel_config d = dma_channel_get_default_config((uint)s_dma[h]);
        channel_config_set_transfer_data_size(&d, DMA_SIZE_32);
        channel_config_set_read_increment(&d, true);
        channel_config_set_write_increment(&d, false);
        /* A flash write pauses core 1 for up to hundreds of ms: without the
         * ring the reads run off the RAM's end, and a bus error stops the
         * channel for good. */
        channel_config_set_ring(&d, false, HALF_RING_BITS);
        channel_config_set_dreq(&d, pio_get_dreq(s_pio, s_sm, true));
        channel_config_set_chain_to(&d, (uint)s_dma[1u - h]);
        dma_channel_configure((uint)s_dma[h], &d, &s_pio->txf[s_sm], s_half[h], HALF_WORDS, false);
    }
    s_playing = -1;
    s_due[0] = s_due[1] = false;
    s_on = false;
    s_quiet = 0u;
    s_gain = 0.0f;
    dma_channel_start((uint)s_dma[0]);
    pio_sm_set_enabled(s_pio, s_sm, true);
    return true;
}

int32_t *tiles_i2s_out_due(void) {
    if (s_dma[0] < 0) {
        return NULL;
    }
    int now = dma_channel_is_busy((uint)s_dma[0]) ? 0 : dma_channel_is_busy((uint)s_dma[1]) ? 1 : -1;
    if (now >= 0 && now != s_playing) {
        /* A switch: the other half has just played. */
        int other = 1 - now;
        if (s_playing >= 0) {
            if (s_due[other]) {
                s_underruns++; /* it played again before it was filled */
            }
            s_due[other] = true;
        }
        s_playing = now;
    }
    for (int h = 0; h < 2; h++) {
        if (s_due[h] && h != s_playing) {
            return s_half[h];
        }
    }
    return NULL;
}

uint32_t tiles_i2s_out_underruns(void) {
    return s_underruns;
}

void tiles_i2s_out_silence(void) {
    if (s_dma[0] < 0) {
        return;
    }
    for (uint32_t i = 0; i < 2u * HALF_WORDS; i++) {
        s_half[i / HALF_WORDS][i % HALF_WORDS] = QUIET_WORD;
    }
}

void tiles_i2s_out_force_on(bool on) {
    s_forced = on;
}

bool tiles_i2s_out_hold(bool wake, bool sounding) {
    wake |= s_forced;
    sounding |= s_forced;
    if (!s_on) {
        if (!wake && s_quiet != 0u) {
            return false;
        }
        gpio_put(TILES_GPIO_DAC_XSMT, true);
        s_on = true;
        s_woke_us = time_us_32();
        return true;
    }
    if (time_us_32() - s_woke_us < WAKE_US) {
        return true;
    }
    if (!sounding && s_quiet >= IDLE_HALVES) {
        gpio_put(TILES_GPIO_DAC_XSMT, false);
        s_on = false;
    }
    return false;
}

void TILES_AUDIO_HOT(tiles_i2s_out_done)(int32_t *half, float gain) {
    if (s_dma[0] < 0 || half == NULL) {
        return;
    }
    float to = gain;
    float g = s_gain, step = (to - g) * (1.0f / (float)TILES_I2S_OUT_HALF_FRAMES);
    int32_t any = 0;
    for (uint32_t i = 0; i < TILES_I2S_OUT_HALF_FRAMES; i++) {
        any |= half[2u * i] | half[2u * i + 1u];
        g += step;
        /* Never all zeros, so the DAC doesn't mute itself (a click;
         * PCM5102A can't turn that off). */
        half[2u * i] = (int32_t)((float)half[2u * i] * g) | QUIET_WORD;
        half[2u * i + 1u] = (int32_t)((float)half[2u * i + 1u] * g) | QUIET_WORD;
    }
    s_gain = to;
    s_quiet = any != 0 ? 0u : s_quiet + 1u;
    s_due[half == s_half[0] ? 0 : 1] = false;
}

#else

bool tiles_i2s_out_start(void) {
    return false;
}
int32_t *tiles_i2s_out_due(void) {
    return NULL;
}
uint32_t tiles_i2s_out_underruns(void) {
    return 0u;
}
void tiles_i2s_out_silence(void) {
}
void tiles_i2s_out_force_on(bool on) {
    (void)on;
}
bool tiles_i2s_out_hold(bool wake, bool sounding) {
    (void)wake;
    (void)sounding;
    return false;
}
void tiles_i2s_out_done(int32_t *half, float gain) {
    (void)half;
    (void)gain;
}

#endif
