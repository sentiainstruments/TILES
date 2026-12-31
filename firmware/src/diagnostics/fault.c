#include "fault.h"

#include "chip.h"
#include "loop_stats.h"
#include "storage_flash.h"

#include "hardware/irq.h"
#include "hardware/regs/addressmap.h"
#include "hardware/structs/powman.h"
#include "hardware/structs/scb.h"
#include "hardware/structs/timer.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "pico/multicore.h"
#include "pico/platform/sections.h"
#include "pico/time.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define FAULT_MAGIC 0xFA017EC2u /* the record's layout */
/* Core 1's loop passes every ~0.2 ms; a whole second still is a hang. */
#define CORE1_STILL_US 1000000u
/* Core 0 away this long (a flash write pauses core 1): start over. */
#define WATCH_GAP_US 100000u
/* Core 1 not taking the doorbell by then: its interrupts are off. */
#define BELL_WAIT_US 20000u

static uint32_t __uninitialized_ram(s_magic);
static tiles_fault_t __uninitialized_ram(s_record);
static tiles_fault_doing_t __uninitialized_ram(s_doing); /* live: a crash only adds to it */
static tiles_fault_t s_last;
static tiles_fault_doing_t s_last_doing;
static bool s_have_last;
static uint32_t s_reset_bits;
static char s_reset_cause[96];

static tiles_kv_t s_store;
static bool s_store_ready;
static tiles_fault_saved_t s_saved; /* count 0: none */
extern char __flash_binary_end;
extern uint32_t __data_start__, __data_end__, __etext; /* RAM's code and data, and where they load from */

void tiles_fault_boot(void) {
    s_reset_bits = powman_hw->chip_reset;
    static const struct {
        uint32_t bit;
        const char *name;
    } k_causes[] = {
        {POWMAN_CHIP_RESET_HAD_POR_BITS, "por"},
        {POWMAN_CHIP_RESET_HAD_BOR_BITS, "bor"},
        {POWMAN_CHIP_RESET_HAD_RUN_LOW_BITS, "run"},
        {POWMAN_CHIP_RESET_HAD_DP_RESET_REQ_BITS, "debug"},
        {POWMAN_CHIP_RESET_HAD_RESCUE_BITS, "rescue"},
        {POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_POWMAN_ASYNC_BITS | POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_POWMAN_BITS |
             POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_SWCORE_BITS | POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_PSM_BITS,
         "watchdog"},
        {POWMAN_CHIP_RESET_HAD_SWCORE_PD_BITS, "swcore_pd"},
        {POWMAN_CHIP_RESET_HAD_GLITCH_DETECT_BITS, "glitch"},
        {POWMAN_CHIP_RESET_HAD_HZD_SYS_RESET_REQ_BITS, "sysresetreq"},
    };
    s_reset_cause[0] = '\0';
    /* The chip's own restarts are the watchdog's; CHIP_RESET keeps "por"
     * through them. */
    uint32_t reason = watchdog_hw->reason;
    if (reason & WATCHDOG_REASON_TIMER_BITS) {
        strcpy(s_reset_cause, "watchdog-timer");
    } else if (reason & WATCHDOG_REASON_FORCE_BITS) {
        strcpy(s_reset_cause, "watchdog-force");
    }
    for (uint32_t i = 0; s_reset_cause[0] == '\0' && i < sizeof(k_causes) / sizeof(k_causes[0]); i++) {
        if (s_reset_bits & k_causes[i].bit) {
            if (s_reset_cause[0] != '\0') {
                strncat(s_reset_cause, " ", sizeof(s_reset_cause) - strlen(s_reset_cause) - 1u);
            }
            strncat(s_reset_cause, k_causes[i].name, sizeof(s_reset_cause) - strlen(s_reset_cause) - 1u);
        }
    }
    if (s_reset_cause[0] == '\0') {
        strcpy(s_reset_cause, "none");
    }
    s_have_last = s_magic == FAULT_MAGIC;
    if (s_have_last) {
        s_last = s_record;
        s_last_doing = s_doing;
    }
    s_magic = 0u;
    memset(&s_doing, 0, sizeof(s_doing));
    s_doing.known = 1u;
    s_doing.vreg_mv = (uint16_t)tiles_chip_vreg_mv();
}

const tiles_fault_t *tiles_fault_last(void) {
    return s_have_last ? &s_last : NULL;
}

tiles_fault_doing_t *tiles_fault_doing(void) {
    return &s_doing;
}

const char *tiles_fault_reset_cause(void) {
    return s_reset_cause;
}

uint32_t tiles_fault_reset_bits(void) {
    return s_reset_bits;
}

bool tiles_fault_restarted(void) {
    return s_have_last;
}

void tiles_fault_store_init(const tiles_kv_ops_t *ops, const char *firmware) {
    if (ops == NULL) {
        return;
    }
    tiles_kv_init(&s_store, ops);
    s_store_ready = true;
    (void)tiles_fault_saved_read(&s_store, &s_saved);
    if (!s_have_last) {
        return;
    }
    uint32_t count = s_saved.count;
    memset(&s_saved, 0, sizeof(s_saved));
    s_saved.fault = s_last;
    s_saved.doing = s_last_doing;
    s_saved.count = count + 1u;
    s_saved.image_bytes = (uint32_t)((uintptr_t)&__flash_binary_end - XIP_BASE);
    strncpy(s_saved.firmware, firmware, sizeof(s_saved.firmware) - 1u);
    (void)tiles_kv_write(&s_store, (const uint8_t *)&s_saved, sizeof(s_saved), TILES_FAULT_SAVED_VERSION);
}

const tiles_fault_saved_t *tiles_fault_saved(void) {
    return s_saved.count > 0u ? &s_saved : NULL;
}

bool tiles_fault_clear(void) {
    if (!s_store_ready) {
        return false;
    }
    tiles_fault_saved_t none;
    memset(&none, 0, sizeof(none));
    if (tiles_kv_write(&s_store, (const uint8_t *)&none, sizeof(none), TILES_FAULT_SAVED_VERSION) != TILES_KV_OK) {
        return false;
    }
    s_saved = none;
    return true;
}

/* What only the crash can tell: registers and RAM, no call into flash. */
static void __not_in_flash_func(note_crash)(void) {
    uint32_t hi, lo;
    do {
        hi = timer_hw->timerawh;
        lo = timer_hw->timerawl;
    } while (timer_hw->timerawh != hi);
    s_doing.up_us[0] = lo;
    s_doing.up_us[1] = hi;
    s_doing.wrote_ms = g_tiles_flash_wrote_ms;
    if (g_tiles_flash_writing) {
        s_doing.flags |= TILES_DOING_FLASH_WRITE;
    }
    s_doing.part = g_tiles_loop_part;
    s_doing.dips = (uint8_t)tiles_chip_dips();
}

/* Return addresses (odd, in the program's flash or RAM code) above sp. */
static void __not_in_flash_func(find_callers)(const uint32_t *sp, uint32_t words) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < words && n < 4u; i++) {
        uint32_t v = sp[i];
        if ((v & 1u) && ((v >= 0x10000000u && v < 0x10400000u) || (v >= 0x20000000u && v < 0x20082000u))) {
            s_record.callers[n++] = v & ~1u;
        }
    }
    for (; n < 4u; n++) {
        s_record.callers[n] = 0u;
    }
}

/* The SDK's panic() lands here (PICO_PANIC_FUNCTION): its words kept. */
void __attribute__((noreturn)) tiles_panic(const char *fmt, ...) {
    uint32_t here;
    memset(&s_record, 0, sizeof(s_record));
    s_record.core = *(volatile uint32_t *)0xD0000000u;
    s_record.sp = (uint32_t)(uintptr_t)&here;
    find_callers(&here, 48u);
    va_list args;
    va_start(args, fmt);
    vsnprintf(s_record.message, sizeof(s_record.message), fmt, args);
    va_end(args);
    note_crash();
    s_magic = FAULT_MAGIC;
    watchdog_reboot(0, 0, 0);
    for (;;) {
        __wfi();
    }
}

/* frame: r0-r3, r12, lr, pc, xpsr as the exception pushed them. */
static void __attribute__((noreturn)) __not_in_flash_func(record_frame)(const uint32_t *frame, const char *message) {
    s_record.core = *(volatile uint32_t *)0xD0000000u; /* SIO CPUID */
    s_record.lr = frame[5];
    s_record.pc = frame[6];
    s_record.psr = frame[7];
    s_record.sp = (uint32_t)(uintptr_t)frame;
    s_record.cfsr = *(volatile uint32_t *)0xE000ED28u;
    s_record.hfsr = *(volatile uint32_t *)0xE000ED2Cu;
    s_record.mmfar = *(volatile uint32_t *)0xE000ED34u;
    s_record.bfar = *(volatile uint32_t *)0xE000ED38u;
    uint32_t i = 0;
    for (; message[i] != '\0' && i < sizeof(s_record.message) - 1u; i++) {
        s_record.message[i] = message[i];
    }
    s_record.message[i] = '\0';
    find_callers(frame + 8, 32u);
    s_record.code = s_record.code_flash = 0u;
    note_crash();
    s_magic = FAULT_MAGIC; /* kept even if the reads below fault */
    uint32_t at = s_record.pc & ~3u;
    if (at >= (uint32_t)(uintptr_t)&__data_start__ && at < (uint32_t)(uintptr_t)&__data_end__) {
        s_record.code = *(const volatile uint32_t *)(uintptr_t)at;
        s_record.code_flash =
            *(const volatile uint32_t *)((uintptr_t)&__etext + (at - (uint32_t)(uintptr_t)&__data_start__));
    }
    watchdog_reboot(0, 0, 0);
    for (;;) {
        __wfi();
    }
}

void __used __not_in_flash_func(tiles_fault_record)(const uint32_t *frame) {
    record_frame(frame, "");
}

void __used __not_in_flash_func(tiles_fault_bell_record)(const uint32_t *frame) {
    record_frame(frame, "core 1 stuck");
}

/* The stack the faulting code used: MSP or PSP by EXC_RETURN bit 2. No
 * stack limit from here: past it is what may have faulted. */
void __attribute__((naked)) __not_in_flash_func(isr_hardfault)(void) {
    __asm volatile(
        "movs r0, #0\n"
        "msr msplim, r0\n"
        "movs r0, #4\n"
        "mov r1, lr\n"
        "tst r0, r1\n"
        "beq 1f\n"
        "mrs r0, psp\n"
        "b tiles_fault_record\n"
        "1:\n"
        "mrs r0, msp\n"
        "b tiles_fault_record\n");
}

static void __attribute__((naked)) __not_in_flash_func(bell_isr)(void) {
    __asm volatile(
        "movs r0, #4\n"
        "mov r1, lr\n"
        "tst r0, r1\n"
        "beq 1f\n"
        "mrs r0, psp\n"
        "b tiles_fault_bell_record\n"
        "1:\n"
        "mrs r0, msp\n"
        "b tiles_fault_bell_record\n");
}

volatile uint32_t g_tiles_core1_beat;
static volatile bool s_core1_armed;
static int s_bell = -1;
static uint32_t s_seen_beat, s_seen_us, s_last_call_us, s_rang_us;
static bool s_rang;

void tiles_fault_core1_arm(void) {
    s_bell = multicore_doorbell_claim_unused(1u << 1, false);
    if (s_bell < 0) {
        return;
    }
    multicore_doorbell_clear_current_core((uint)s_bell);
    irq_set_exclusive_handler(SIO_IRQ_BELL, bell_isr);
    irq_set_priority(SIO_IRQ_BELL, 0u); /* above USB: catches a stuck handler too */
    irq_set_enabled(SIO_IRQ_BELL, true);
    s_core1_armed = true;
}

void tiles_fault_watch_core1(void) {
    if (!s_core1_armed) {
        return;
    }
    uint32_t now = time_us_32();
    uint32_t beat = g_tiles_core1_beat;
    if (beat != s_seen_beat || now - s_last_call_us > WATCH_GAP_US) {
        s_seen_beat = beat;
        s_seen_us = now;
        s_rang = false;
    }
    s_last_call_us = now;
    if (!s_rang) {
        if (now - s_seen_us >= CORE1_STILL_US) {
            multicore_doorbell_set_other_core((uint)s_bell);
            s_rang = true;
            s_rang_us = now;
        }
        return;
    }
    if (now - s_rang_us >= BELL_WAIT_US) {
        memset(&s_record, 0, sizeof(s_record));
        s_record.core = 1u;
        strncpy(s_record.message, "core 1 stuck, interrupts off", sizeof(s_record.message) - 1u);
        note_crash();
        s_magic = FAULT_MAGIC;
        watchdog_reboot(0, 0, 0);
        for (;;) {
            __wfi();
        }
    }
}
