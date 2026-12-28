#include "play_state.h"

#include "audio_engine.h"
#include "deck.h"
#include "deck_core.h"
#include "drum_kit.h"
#include "log_store.h"
#include "midi_clock.h"
#include "mode_overrides.h"
#include "note_map.h"

#include <stddef.h>
#include <string.h>

/* Record payload: mode, scale, octave (int8), key; version 2 adds the
 * drum kit after them, 3 what drum_kit.h lists past it, 4 the tracks'
 * sounds, their volumes (1 + 0-100, the drums' last) and the tempo (tenths
 * of a BPM, low byte first). A shorter record still loads, the rest 0. */
#define PLAY_STATE_VERSION 4u
#define PLAY_STATE_V1_BYTES 4u
#define PLAY_STATE_V2_BYTES (PLAY_STATE_V1_BYTES + TILES_DRUM_KIT_V2_BYTES)
#define PLAY_STATE_SOUNDS_AT (PLAY_STATE_V1_BYTES + TILES_DRUM_KIT_BYTES)
#define PLAY_STATE_LEVELS_AT (PLAY_STATE_SOUNDS_AT + TILES_AUDIO_TRACKS * TILES_AUDIO_KEPT_BYTES)
#define PLAY_STATE_TEMPO_AT (PLAY_STATE_LEVELS_AT + TILES_DECK_TRACKS)
#define PLAY_STATE_BYTES (PLAY_STATE_TEMPO_AT + 2u)
_Static_assert(PLAY_STATE_BYTES + TILES_LOG_HEADER_SIZE <= TILES_KV_PAGE_SIZE, "a save is one page");
/* First guesses: long enough that stepping through scales or octaves saves
 * once, at the end; a failed write retries a few seconds later. */
#define PLAY_STATE_QUIET_MS 2000u
#define PLAY_STATE_RETRY_MS 5000u

static tiles_log_t s_log;
static bool s_storage;
static uint8_t s_saved[PLAY_STATE_BYTES];
static bool s_have_saved;
/* What the last scan saw, and when it last changed (times the quiet gap). */
static uint8_t s_seen[PLAY_STATE_BYTES];
static uint32_t s_changed_ms;
static uint32_t s_retry_after_ms; /* 0 = no retry pending */
static bool s_boot_mode_valid;
static uint8_t s_boot_mode;
static uint32_t s_saves;

static void snapshot(uint8_t mode, uint8_t *out) {
    out[0] = mode;
    /* The global scale and key, not a mode's own (mode_overrides.h). */
    tiles_setting_value_t v;
    out[1] = tiles_ov_stashed(TILES_OVF_SCALE_NAME, &v) ? (uint8_t)v.u : (uint8_t)tiles_note_map_get_scale();
    out[2] = (uint8_t)tiles_note_map_get_octave_shift();
    out[3] = tiles_ov_stashed(TILES_OVF_KEY, &v) ? (uint8_t)v.i : (uint8_t)tiles_note_map_get_key_offset();
    tiles_drum_kit_save_bytes(&out[PLAY_STATE_V1_BYTES]);
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        uint32_t at = PLAY_STATE_SOUNDS_AT + t * TILES_AUDIO_KEPT_BYTES;
        if (!tiles_audio_engine_kept(t, &out[at])) { /* controller mode, or a sound no slot holds: the last one stays */
            memcpy(&out[at], &s_saved[at], TILES_AUDIO_KEPT_BYTES);
        }
    }
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        out[PLAY_STATE_LEVELS_AT + t] = (uint8_t)(1u + tiles_deck_mode_level(t));
    }
    float bpm = tiles_midi_clock_own_bpm(); /* a tap can go past what set_bpm() takes */
    uint16_t tenths = (uint16_t)((bpm < 20.0f ? 20.0f : bpm > 300.0f ? 300.0f : bpm) * 10.0f + 0.5f);
    out[PLAY_STATE_TEMPO_AT] = (uint8_t)tenths;
    out[PLAY_STATE_TEMPO_AT + 1u] = (uint8_t)(tenths >> 8);
}

void tiles_play_state_start_mix(void) {
    for (uint8_t t = 0; t < TILES_DECK_TRACKS; t++) {
        uint8_t level = s_saved[PLAY_STATE_LEVELS_AT + t];
        if (level != 0u) {
            tiles_deck_mode_set_level(t, (uint8_t)(level - 1u));
        }
    }
    tiles_midi_clock_begin_with_bpm((float)(s_saved[PLAY_STATE_TEMPO_AT] | s_saved[PLAY_STATE_TEMPO_AT + 1u] << 8) * 0.1f);
}

static bool read_record(uint8_t buf[PLAY_STATE_BYTES], uint16_t *version) {
    uint16_t len = 0u;
    memset(buf, 0, PLAY_STATE_BYTES);
    return tiles_log_read(&s_log, buf, PLAY_STATE_BYTES, &len, version) &&
           ((*version == 1u && len >= PLAY_STATE_V1_BYTES) ||
            (*version >= 2u && *version <= PLAY_STATE_VERSION && len >= PLAY_STATE_V2_BYTES));
}

const uint8_t *tiles_play_state_sounds(const tiles_kv_ops_t *ops) {
    uint16_t version;
    tiles_log_init(&s_log, ops);
    return ops != NULL && read_record(s_saved, &version) ? &s_saved[PLAY_STATE_SOUNDS_AT] : NULL;
}

void tiles_play_state_init(const tiles_kv_ops_t *ops, bool crash_recovered) {
    s_storage = ops != NULL;
    s_have_saved = false;
    s_boot_mode_valid = false;
    s_changed_ms = 0u;
    s_retry_after_ms = 0u;
    s_saves = 0u;
    memset(s_seen, 0, sizeof(s_seen));
    memset(s_saved, 0, sizeof(s_saved));
    tiles_log_init(&s_log, ops);
    uint8_t buf[PLAY_STATE_BYTES];
    uint16_t version = 0u;
    if (!s_storage || !read_record(buf, &version)) {
        return;
    }
    if (version == 1u) {
        tiles_drum_kit_save_bytes(&buf[PLAY_STATE_V1_BYTES]); /* the kit as it is */
    } else {
        tiles_drum_kit_load_bytes(&buf[PLAY_STATE_V1_BYTES]); /* RAM doesn't keep it, even after a crash */
    }
    memcpy(s_saved, buf, PLAY_STATE_BYTES);
    s_have_saved = true;
    if (crash_recovered) {
        return;
    }
    if (buf[1] < (uint8_t)TILES_NUM_SCALE_VALUES) {
        tiles_note_map_set_scale((tiles_scale_mode_t)buf[1]);
    }
    tiles_note_map_set_octave_shift((int8_t)buf[2]); /* clamps */
    tiles_note_map_set_key_offset((int8_t)buf[3]);   /* wraps */
    s_boot_mode = buf[0];
    s_boot_mode_valid = true;
}

bool tiles_play_state_boot_mode(uint8_t *mode) {
    if (s_boot_mode_valid) {
        *mode = s_boot_mode;
    }
    return s_boot_mode_valid;
}

void tiles_play_state_service(uint32_t now_ms, uint8_t mode, bool playing, bool pads_idle) {
    if (!s_storage) {
        return;
    }
    uint8_t now_state[PLAY_STATE_BYTES];
    snapshot(mode, now_state);
    if (memcmp(now_state, s_seen, sizeof(now_state)) != 0) {
        memcpy(s_seen, now_state, sizeof(now_state));
        s_changed_ms = now_ms;
    }
    if (s_have_saved && memcmp(now_state, s_saved, sizeof(now_state)) == 0) {
        /* Nothing to save. Stopped, silent and idle: erase the spare sector
         * now, so saves while playing never need to. */
        if (!playing && pads_idle && s_log.have_newest && !s_log.blank[1u - s_log.newest_slot]) {
            (void)tiles_log_prepare(&s_log);
        }
        return;
    }
    if (now_ms - s_changed_ms < PLAY_STATE_QUIET_MS || !pads_idle ||
        (s_retry_after_ms != 0u && (int32_t)(now_ms - s_retry_after_ms) < 0)) {
        return;
    }
    tiles_log_result_t r = tiles_log_append(&s_log, now_state, PLAY_STATE_BYTES, PLAY_STATE_VERSION, !playing);
    if (r == TILES_LOG_ERR_NEEDS_ERASE) {
        return; /* saved once the clock stops and the sound is silent */
    }
    if (r != TILES_LOG_OK) {
        s_retry_after_ms = now_ms + PLAY_STATE_RETRY_MS;
        if (s_retry_after_ms == 0u) {
            s_retry_after_ms = 1u;
        }
        return;
    }
    memcpy(s_saved, now_state, sizeof(now_state));
    s_have_saved = true;
    s_retry_after_ms = 0u;
    s_saves++;
}

tiles_play_state_info_t tiles_play_state_get_info(void) {
    tiles_play_state_info_t info;
    memset(&info, 0, sizeof(info));
    info.storage = s_storage;
    info.have_saved = s_have_saved;
    info.pending = s_storage && (!s_have_saved || memcmp(s_seen, s_saved, sizeof(s_saved)) != 0);
    if (s_have_saved) {
        info.mode = s_saved[0];
        info.scale = s_saved[1];
        info.octave = (int8_t)s_saved[2];
        info.key = (int8_t)s_saved[3];
    }
    info.saves = s_saves;
    return info;
}
