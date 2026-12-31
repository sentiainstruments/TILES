#include "settings_persist.h"

#include "flash_staging.h"
#include "settings.h"

#include <string.h>

/* 128 settings x 7 bytes is the registry's own ceiling (see settings.c). */
#define BLOB_CAP 1024u

static tiles_kv_t s_kv;
static bool s_ready;
static tiles_settings_idle_fn s_idle;

/* A snapshot is told apart by its length and checksum: no copy in RAM. (Any
 * one setting changed always changes a CRC-32.) */
typedef struct {
    uint32_t crc;
    uint16_t len;
} mark_t;
static mark_t s_saved;   /* what flash holds */
static mark_t s_pending; /* the changed snapshot being debounced */
static bool s_pending_valid;
static uint32_t s_changed_at_ms;
static uint32_t s_last_poll_ms;
static uint32_t s_retry_after_ms;
static bool s_have_poll;

static bool s_loaded;
static size_t s_applied;
static uint32_t s_save_failures;

static mark_t mark_of(const uint8_t *blob, uint16_t len) {
    return (mark_t){tiles_kv_crc32(0u, blob, len), len};
}

static bool same(mark_t a, mark_t b) {
    return a.len == b.len && a.crc == b.crc;
}

void tiles_settings_persist_init(const tiles_kv_ops_t *ops, tiles_settings_idle_fn idle) {
    s_idle = idle;
    s_saved = (mark_t){0u, 0u};
    s_pending_valid = false;
    s_have_poll = false;
    s_retry_after_ms = 0u;
    s_loaded = false;
    s_applied = 0u;
    s_save_failures = 0u;

    tiles_kv_init(&s_kv, ops);
    uint16_t len = 0u;
    uint16_t version = 0u;
    uint8_t *blob = tiles_flash_staging(); /* not the stack: the setters run on it */
    if (tiles_kv_read(&s_kv, blob, BLOB_CAP, &len, &version) && version == TILES_SETTINGS_BLOB_VERSION) {
        s_saved = mark_of(blob, len);
        s_applied = tiles_settings_apply_blob(blob, len);
        s_loaded = true;
    }
    /* A snapshot from an unknown (newer) blob version is ignored, not applied
     * and not "fixed" -- the first real change simply overwrites it. */
    s_ready = true;
}

bool tiles_settings_persist_peek(const tiles_kv_ops_t *ops, uint16_t id, uint32_t *value) {
    tiles_kv_t kv;
    tiles_kv_init(&kv, ops);
    uint16_t len = 0u;
    uint16_t version = 0u;
    const uint8_t *blob = tiles_flash_staging();
    if (ops == NULL || !tiles_kv_read(&kv, tiles_flash_staging(), BLOB_CAP, &len, &version) ||
        version != TILES_SETTINGS_BLOB_VERSION) {
        return false;
    }
    for (uint16_t at = 0u; at + 7u <= len; at += 7u) {
        if ((uint16_t)(blob[at] | (blob[at + 1u] << 8)) == id) {
            *value = (uint32_t)blob[at + 3u] | ((uint32_t)blob[at + 4u] << 8) |
                     ((uint32_t)blob[at + 5u] << 16) | ((uint32_t)blob[at + 6u] << 24);
            return true;
        }
    }
    return false;
}

static tiles_kv_result_t write_snapshot(const uint8_t *blob, uint16_t len) {
    tiles_kv_result_t r = tiles_kv_write(&s_kv, blob, len, TILES_SETTINGS_BLOB_VERSION);
    if (r == TILES_KV_OK) {
        s_saved = mark_of(blob, len);
        s_pending_valid = false;
    } else {
        s_save_failures++;
    }
    return r;
}

void tiles_settings_persist_service(uint32_t now_ms) {
    if (!s_ready) {
        return;
    }
    if (s_have_poll && (uint32_t)(now_ms - s_last_poll_ms) < TILES_SETTINGS_POLL_MS) {
        return;
    }
    s_have_poll = true;
    s_last_poll_ms = now_ms;

    uint8_t cur[BLOB_CAP];
    bool overflow;
    size_t n = tiles_settings_serialize(cur, sizeof(cur), &overflow);
    if (overflow) {
        return; /* can't be saved; never expected -- BLOB_CAP covers the whole registry */
    }
    mark_t now = mark_of(cur, (uint16_t)n);

    if (same(now, s_saved)) {
        s_pending_valid = false;
        return;
    }
    if (!s_pending_valid || !same(now, s_pending)) {
        s_pending = now;
        s_pending_valid = true;
        s_changed_at_ms = now_ms; /* still changing: restart the quiet period */
        return;
    }
    if ((uint32_t)(now_ms - s_changed_at_ms) < TILES_SETTINGS_SAVE_DEBOUNCE_MS) {
        return;
    }
    if (s_retry_after_ms != 0u && (int32_t)(now_ms - s_retry_after_ms) < 0) {
        return;
    }
    if (s_idle != NULL && !s_idle()) {
        return; /* hands on the pads: wait, keep the change pending */
    }
    if (write_snapshot(cur, now.len) != TILES_KV_OK) {
        s_retry_after_ms = now_ms + TILES_SETTINGS_SAVE_RETRY_MS;
        if (s_retry_after_ms == 0u) {
            s_retry_after_ms = 1u;
        }
    } else {
        s_retry_after_ms = 0u;
    }
}

tiles_kv_result_t tiles_settings_persist_save_now(void) {
    if (!s_ready) {
        return TILES_KV_ERR_NOT_INIT;
    }
    uint8_t cur[BLOB_CAP];
    bool overflow;
    size_t n = tiles_settings_serialize(cur, sizeof(cur), &overflow);
    if (overflow) {
        return TILES_KV_ERR_TOO_BIG;
    }
    if (same(mark_of(cur, (uint16_t)n), s_saved)) {
        return TILES_KV_OK;
    }
    return write_snapshot(cur, (uint16_t)n);
}

tiles_settings_persist_info_t tiles_settings_persist_get_info(void) {
    tiles_settings_persist_info_t i;
    i.kv = tiles_kv_get_info(&s_kv);
    i.loaded = s_loaded;
    i.applied = s_applied;
    i.pending = s_pending_valid;
    i.save_failures = s_save_failures;
    i.saved_bytes = s_saved.len;
    return i;
}
