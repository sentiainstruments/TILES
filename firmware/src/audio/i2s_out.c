#include "i2s_out.h"

#include <stddef.h>

#include "board_pins.h"

#if TILES_BOARD_FIRST_EDITION

#include "audio_hot.h"
#include "i2s_out.pio.h"
#include "out_queue.h"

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
#define IDLE_BLOCKS (48000u / TILES_I2S_OUT_BLOCK_FRAMES)
#define BCK_HZ (64u * 48000u)
#define PIO_CYCLES_A_BIT 5u
#define BLOCK_WORDS (2u * TILES_I2S_OUT_BLOCK_FRAMES)
#define RING_WORDS (TILES_OUT_QUEUE_BLOCKS * BLOCK_WORDS)
#define RING_BITS 10u /* the channel's read address wraps in the ring */
_Static_assert(RING_WORDS * 4u == 1u << RING_BITS, "the blocks are the channel's ring");
#define QUIET_WORD 0x100 /* 1 LSB of 24, -138 dB */

/* In scratch Y, main RAM having no room left. The 1 KB between it and core
 * 0's 2 KB stack is that stack's too: a note or a string rendered in its
 * interrupt takes it past 2 KB (INFO stack0_free counts both). */
static int32_t __scratch_y("i2s_out") __attribute__((aligned(RING_WORDS * 4u))) s_ring[RING_WORDS];
static PIO s_pio;
static uint s_sm;
static int s_dma = -1;
static tiles_out_queue_t s_queue;
static volatile bool s_silenced; /* core 0 filled the ring with silence, core 1 paused */
static bool s_on;          /* XSMT high: DAC and amp on */
static uint32_t s_woke_us;
static uint32_t s_quiet;   /* blocks of exact zeros in a row */
static float s_gain;       /* the gain the last block ended on */
static uint32_t s_stalls;  /* the DAC's clock stood still, no data: a pop */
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
    s_dma = dma_claim_unused_channel(false);
    if (s_dma < 0) {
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

    for (uint32_t i = 0; i < RING_WORDS; i++) {
        s_ring[i] = 0;
    }
    dma_channel_config d = dma_channel_get_default_config((uint)s_dma);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_32);
    channel_config_set_read_increment(&d, true);
    channel_config_set_write_increment(&d, false);
    /* Round for good: a flash write pauses core 1 for up to hundreds of ms. */
    channel_config_set_ring(&d, false, RING_BITS);
    channel_config_set_dreq(&d, pio_get_dreq(s_pio, s_sm, true));
    tiles_out_queue_restart(&s_queue, 0u);
    s_on = false;
    s_quiet = 0u;
    s_gain = 0.0f;
    dma_channel_configure((uint)s_dma, &d, &s_pio->txf[s_sm], s_ring, dma_encode_endless_transfer_count(), true);
    pio_sm_set_enabled(s_pio, s_sm, true);
    return true;
}

static uint32_t playing(void) {
    uint32_t at = dma_channel_hw_addr((uint)s_dma)->read_addr - (uint32_t)(uintptr_t)s_ring;
    return at / (BLOCK_WORDS * 4u) % TILES_OUT_QUEUE_BLOCKS;
}

int32_t *tiles_i2s_out_due(void) {
    if (s_dma < 0) {
        return NULL;
    }
    uint32_t stalled = 1u << (PIO_FDEBUG_TXSTALL_LSB + s_sm);
    if ((s_pio->fdebug & stalled) != 0u) {
        s_pio->fdebug = stalled;
        s_stalls++;
    }
    uint32_t now = playing();
    if (s_silenced) {
        s_silenced = false;
        tiles_out_queue_restart(&s_queue, now);
    }
    int32_t block = tiles_out_queue_due(&s_queue, now);
    return block < 0 ? NULL : &s_ring[(uint32_t)block * BLOCK_WORDS];
}

uint32_t tiles_i2s_out_underruns(void) {
    return s_queue.late;
}

uint32_t tiles_i2s_out_stalls(void) {
    return s_stalls;
}

uint32_t tiles_i2s_out_low(void) {
    uint32_t low = s_queue.low;
    s_queue.low = TILES_OUT_QUEUE_BLOCKS;
    return low;
}

void tiles_i2s_out_silence(void) {
    if (s_dma < 0) {
        return;
    }
    for (uint32_t i = 0; i < RING_WORDS; i++) {
        s_ring[i] = QUIET_WORD;
    }
    s_silenced = true;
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
    if (!sounding && s_quiet >= IDLE_BLOCKS) {
        gpio_put(TILES_GPIO_DAC_XSMT, false);
        s_on = false;
    }
    return false;
}

void TILES_AUDIO_HOT(tiles_i2s_out_done)(int32_t *block, float gain) {
    if (s_dma < 0 || block == NULL) {
        return;
    }
    /* The knob moves in small steps: ~5 ms to follow one, or they'd be heard. */
    float to = __builtin_fabsf(gain - s_gain) < 1e-5f ? gain : s_gain + (gain - s_gain) * 0.06f;
    float g = s_gain, step = (to - g) * (1.0f / (float)TILES_I2S_OUT_BLOCK_FRAMES);
    int32_t any = 0;
#pragma GCC unroll 1 /* 16 of them written out would take 1 KB of RAM */
    for (uint32_t i = 0; i < TILES_I2S_OUT_BLOCK_FRAMES; i++) {
        any |= block[2u * i] | block[2u * i + 1u];
        g += step;
        /* Never all zeros, so the DAC doesn't mute itself (a click;
         * PCM5102A can't turn that off). */
        block[2u * i] = (int32_t)((float)block[2u * i] * g) | QUIET_WORD;
        block[2u * i + 1u] = (int32_t)((float)block[2u * i + 1u] * g) | QUIET_WORD;
    }
    s_gain = to;
    s_quiet = any != 0 ? 0u : s_quiet + 1u;
    tiles_out_queue_done(&s_queue, playing());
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
uint32_t tiles_i2s_out_stalls(void) {
    return 0u;
}
uint32_t tiles_i2s_out_low(void) {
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
void tiles_i2s_out_done(int32_t *block, float gain) {
    (void)block;
    (void)gain;
}

#endif
