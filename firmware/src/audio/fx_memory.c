#include "fx_memory.h"

#include "fx.h"

#include <stddef.h>
#include <string.h>

#ifdef PICO_ON_DEVICE
#include "pico/time.h"
#endif

static uint32_t s_memory[TILES_FX_MEMORY_BYTES / 4u];
static volatile bool s_active; /* core 1's effects run: it must let go */
static volatile bool s_want;   /* core 0 wants the area */
static volatile bool s_lent;   /* core 1 has let go of it */
static void (*s_lend_hook)(void);
static bool s_controller;
static uint32_t s_taken; /* the front's bytes taken for controller mode's patterns */

void *tiles_fx_memory(void) {
    return s_memory;
}

void tiles_fx_memory_controller_mode(void) {
    s_controller = true;
}

void *tiles_fx_memory_take(uint32_t bytes) {
    bytes = (bytes + 7u) & ~7u;
    if (bytes > TILES_FX_MEMORY_BYTES - s_taken) {
        return NULL;
    }
    uint8_t *part = (uint8_t *)s_memory + s_taken;
    s_taken += bytes;
    if (s_controller) {
        memset(part, 0, bytes);
    }
    return part;
}

static uint32_t lent_from(void) {
    return s_controller ? s_taken : 0u;
}

uint32_t tiles_fx_memory_borrow_bytes(void) {
    return TILES_FX_MEMORY_BYTES - lent_from();
}

void tiles_fx_memory_activate(void) {
    s_active = true;
}

void *tiles_fx_memory_borrow(void) {
    s_want = true;
    if (!s_active) {
        s_lent = true;
        return (uint8_t *)s_memory + lent_from();
    }
#ifdef PICO_ON_DEVICE
    uint32_t t0 = time_us_32();
    while (!s_lent && time_us_32() - t0 < 20000u) {
        tight_loop_contents();
    }
#endif
    if (!s_lent) {
        s_want = false; /* core 1 takes it back if it lets go later */
        return NULL;
    }
    return (uint8_t *)s_memory + lent_from();
}

void tiles_fx_memory_return(void) {
    s_want = false;
    if (!s_active) {
        s_lent = false;
    }
}

bool tiles_fx_memory_lent(void) {
    return s_lent;
}

void tiles_fx_memory_set_lend_hook(void (*hook)(void)) {
    s_lend_hook = hook;
}

void tiles_fx_memory_service(void) {
    if (s_want && !s_lent) {
        if (s_lend_hook != NULL) {
            s_lend_hook();
        }
        tiles_fx_set_bypass(true);
        s_lent = true;
    } else if (!s_want && s_lent) {
        tiles_fx_init(s_memory);
        s_lent = false;
    }
}
