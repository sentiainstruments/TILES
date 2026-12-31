#include "fault_record.h"

#include "loop_stats.h"

#include <stdio.h>
#include <string.h>

/* As power.h has them. */
static const char *const k_power[] = {"usb_only", "external_only", "usb_and_external", "fault"};

bool tiles_fault_saved_read(tiles_kv_t *kv, tiles_fault_saved_t *out) {
    uint16_t len = 0, version = 0;
    memset(out, 0, sizeof(*out));
    if (tiles_kv_read(kv, (uint8_t *)out, sizeof(*out), &len, &version) &&
        ((version == TILES_FAULT_SAVED_VERSION && len == sizeof(*out)) ||
         (version == 2u && len == offsetof(tiles_fault_saved_t, doing)))) {
        return out->count > 0u;
    }
    memset(out, 0, sizeof(*out));
    return false;
}

void tiles_fault_dips_text(uint8_t dips, char *text, size_t cap) {
    size_t n = 0;
    snprintf(text, cap, "none");
    for (uint32_t i = 0; i < 4u; i++) {
        if ((dips & (1u << i)) && n + 3u <= cap) {
            n += (size_t)snprintf(&text[n], cap - n, n > 0u ? ",%lu" : "%lu", (unsigned long)i);
        }
    }
}

/* The loop part's name out of loop_stats.h's list. */
static void part_text(uint8_t part, char *text, size_t cap) {
    const char *at = part < TILES_LOOP_PARTS ? TILES_LOOP_PART_NAMES : "start-up";
    for (uint8_t i = 0; part < TILES_LOOP_PARTS && i < part; i++) {
        at = strchr(at, ',') + 1;
    }
    snprintf(text, cap, "%.*s", (int)strcspn(at, ","), at);
}

bool tiles_fault_doing_text(const tiles_fault_doing_t *d, uint8_t line, char *text, size_t cap) {
    if (d->known == 0u) {
        return false;
    }
    if (line == 0u) {
        char part[12], wrote[32] = "nothing saved";
        uint64_t up_ms = (((uint64_t)d->up_us[1] << 32) | d->up_us[0]) / 1000u;
        part_text(d->part, part, sizeof(part));
        if (d->flags & TILES_DOING_FLASH_WRITE) {
            snprintf(wrote, sizeof(wrote), "saving");
        } else if (d->wrote_ms != 0u) {
            snprintf(wrote, sizeof(wrote), "saved %lu s before", (unsigned long)(((uint32_t)up_ms - d->wrote_ms) / 1000u));
        }
        snprintf(text, cap, "doing=up %lu s, untouched %u s, in %s, %s", (unsigned long)(up_ms / 1000u),
                 (unsigned)d->idle_s, part, wrote);
        return true;
    }
    if (line == 1u) {
        char dips[8];
        int c10 = d->temp_c10;
        tiles_fault_dips_text(d->dips, dips, sizeof(dips));
        snprintf(text, cap, "power=%s, %u mV, dips %s, %s%d.%d C", d->power < 4u ? k_power[d->power] : "unknown",
                 (unsigned)d->vreg_mv, dips, c10 < 0 ? "-" : "", (c10 < 0 ? -c10 : c10) / 10, (c10 < 0 ? -c10 : c10) % 10);
        return true;
    }
    if (line == 2u) {
        snprintf(text, cap, "sound=%s mode %u, load %u %%, voices %u, drums %u, sounds %u,%u,%u,%u%s",
                 d->flags & TILES_DOING_STANDALONE ? "standalone" : "controller", (unsigned)d->mode, (unsigned)d->load_pct,
                 (unsigned)d->voices, (unsigned)d->drums, (unsigned)d->sounds[0], (unsigned)d->sounds[1],
                 (unsigned)d->sounds[2], (unsigned)d->sounds[3],
                 d->flags & TILES_DOING_COMPUTER_SOUND ? ", computer sound" : "");
        return true;
    }
    return false;
}
