#include "drum_strike.h"

#include <stddef.h>

typedef enum { READY = 0, FALLING, DOWN } strike_state_t;

typedef struct {
    float low;  /* READY: the depth it would be hit from */
    float peak; /* FALLING, DOWN: the deepest so far */
    uint32_t sample_ms, crossed_ms, hit_ms, touched_ms;
    uint8_t state, log; /* log: its hit's place + 1 */
    bool up;      /* READY: it came all the way up, so a slow push counts too */
    bool ignored, seen;
} strike_t;

static strike_t s_drum[TILES_DRUM_STRIKE_PADS];
static tiles_drum_strike_log_t s_log[TILES_DRUM_STRIKE_LOG];
static uint32_t s_hits;

/* A resting finger pressing slowly isn't a hit: `low` follows it up. */
#define LOW_FOLLOW_MS 80.0f
/* A tap can be off the pad before its key has passed the strike depth. */
#define TOUCH_RECENT_MS 30u

static void trace(strike_t *s, float depth) {
    tiles_drum_strike_log_t *l = &s_log[s->log - 1u];
    if (l->count < TILES_DRUM_STRIKE_TRACE) {
        l->depth[l->count++] = (uint16_t)depth;
    }
}

static void cross(strike_t *s, uint8_t d, float depth, uint32_t sample_ms) {
    s->state = FALLING;
    s->peak = depth;
    s->crossed_ms = sample_ms;
    s->log = (uint8_t)(s_hits++ % TILES_DRUM_STRIKE_LOG + 1u);
    s_log[s->log - 1u] = (tiles_drum_strike_log_t){.drum = d};
}

bool tiles_drum_strike_feed(uint8_t d, bool touched, float depth, uint32_t sample_ms, uint32_t now_ms, float full,
                            float *peak) {
    strike_t *s = &s_drum[d];
    if (!s->seen) {
        s->seen = s->up = true;
        s->touched_ms = s->hit_ms = now_ms - 1000u;
    }
    if (touched) {
        s->touched_ms = now_ms;
    }
    if (s->ignored) {
        if (touched) {
            return false;
        }
        s->ignored = false;
        s->state = DOWN; /* the key may still be on its way up */
        s->peak = depth;
        s->log = 0u;
    }
    bool fresh = sample_ms != s->sample_ms;
    float since = (float)(sample_ms - s->sample_ms);
    s->sample_ms = sample_ms;
    if (fresh && s->state == DOWN) {
        if (depth > s->peak) {
            s->peak = depth;
        }
        if (s->log != 0u && s_log[s->log - 1u].drum == d && s->peak > (float)s_log[s->log - 1u].deepest) {
            s_log[s->log - 1u].deepest = (uint16_t)s->peak;
        }
        bool up = depth < (float)tiles_tune()->key_up_depth;
        if (now_ms - s->hit_ms >= TILES_DRUM_STRIKE_MASK_MS && (up || depth < s->peak * tiles_tune()->drum_rearm)) {
            s->state = READY;
            s->low = depth;
            s->up = up;
            s->log = 0u;
        }
    } else if (fresh && s->state == READY) {
        float strike = tiles_tune()->strike_depth;
        s->up |= depth < (float)tiles_tune()->key_up_depth;
        if (now_ms - s->touched_ms <= TOUCH_RECENT_MS &&
            ((s->up && depth >= strike) || depth >= s->low + strike)) {
            cross(s, d, depth, sample_ms);
            trace(s, depth);
        } else {
            float k = since < LOW_FOLLOW_MS ? since / LOW_FOLLOW_MS : 1.0f;
            s->low = depth < s->low ? depth : s->low + (depth - s->low) * k;
        }
    } else if (fresh) {
        s->peak = depth > s->peak ? depth : s->peak;
        trace(s, depth);
    }
    if (s->state != FALLING || (s->peak < full && now_ms - s->crossed_ms < tiles_tune()->drum_window_ms)) {
        return false;
    }
    s->state = DOWN;
    s->hit_ms = now_ms;
    *peak = s->peak;
    return true;
}

void tiles_drum_strike_ignore(uint8_t d) {
    s_drum[d].ignored = true;
    s_drum[d].state = DOWN;
    s_drum[d].log = 0u;
}

bool tiles_drum_strike_is_down(uint8_t d) {
    return s_drum[d].ignored || s_drum[d].state == DOWN;
}

void tiles_drum_strike_sent(uint8_t d, uint8_t velocity) {
    if (s_drum[d].log != 0u) {
        s_log[s_drum[d].log - 1u].velocity = velocity;
    }
}

bool tiles_drum_strike_log(uint8_t back, tiles_drum_strike_log_t *out) {
    if (back >= TILES_DRUM_STRIKE_LOG || back >= s_hits) {
        return false;
    }
    *out = s_log[(s_hits - 1u - back) % TILES_DRUM_STRIKE_LOG];
    return true;
}
