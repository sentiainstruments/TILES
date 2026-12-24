#include "arp_core.h"

static bool valid(uint8_t pad) {
    return pad >= 1u && pad <= TILES_ARP_PADS;
}

static void start(tiles_arp_t *a, uint8_t pad) {
    a->sounding = pad;
    a->last_pad = pad;
    a->last_note = a->note[pad - 1u];
    a->on_at = a->last_at;
}

/* The held pad next up from the last one played (two pads of one note: by
 * pad), or the lowest. */
static uint8_t next_up(const tiles_arp_t *a) {
    uint32_t last = ((uint32_t)a->last_note << 8) | a->last_pad;
    uint32_t above = UINT32_MAX, lowest = UINT32_MAX;
    for (uint8_t pad = 1u; pad <= TILES_ARP_PADS; pad++) {
        if (a->velocity[pad - 1u] == 0u) {
            continue;
        }
        uint32_t key = ((uint32_t)a->note[pad - 1u] << 8) | pad;
        if (key < lowest) {
            lowest = key;
        }
        if (key > last && key < above) {
            above = key;
        }
    }
    return (uint8_t)((above != UINT32_MAX ? above : lowest) & 0xFFu);
}

bool tiles_arp_press(tiles_arp_t *a, uint8_t pad, uint8_t note, uint8_t velocity) {
    if (!valid(pad)) {
        return false;
    }
    if (a->velocity[pad - 1u] == 0u) {
        a->held++;
    }
    a->note[pad - 1u] = note;
    a->velocity[pad - 1u] = velocity != 0u ? velocity : 1u;
    if (a->held > 1u) {
        return false;
    }
    start(a, pad);
    return true;
}

bool tiles_arp_release(tiles_arp_t *a, uint8_t pad) {
    if (!valid(pad) || a->velocity[pad - 1u] == 0u) {
        return false;
    }
    a->velocity[pad - 1u] = 0u;
    a->held--;
    if (a->sounding != pad) {
        return false;
    }
    a->sounding = 0u;
    return true;
}

tiles_arp_step_t tiles_arp_advance(tiles_arp_t *a, uint32_t at, bool jumped) {
    tiles_arp_step_t out = {0u, 0u};
    if (jumped) { /* the note before ends; a step if the new place is on one */
        a->last_at = at - 1u;
        a->on_at = at - TILES_ARP_STEP_PULSES;
    }
    bool step = at / TILES_ARP_STEP_PULSES != a->last_at / TILES_ARP_STEP_PULSES;
    a->last_at = at;
    if (a->sounding != 0u && at - a->on_at >= TILES_ARP_GATE_PULSES) {
        out.off = a->sounding;
        a->sounding = 0u;
    }
    /* A first note just before the step was that step. */
    if (!step || a->held == 0u || at - a->on_at < TILES_ARP_STEP_PULSES / 2u) {
        return out;
    }
    if (a->sounding != 0u) {
        out.off = a->sounding;
    }
    start(a, next_up(a));
    out.on = a->sounding;
    return out;
}
