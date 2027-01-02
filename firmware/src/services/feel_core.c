#include "feel_core.h"

#include <math.h>

/* A note this loud is a full one; a louder sound's own peak takes its place
 * in ~80 ms and is let go of over seconds. */
#define FULL_LEVEL 0.14f
#define PEAK_RISE_MS 80.0f
#define PEAK_FALL_MS 5000.0f
#define HAND_SHARE 0.6f /* of a followed sound's strength: a light finger feels it softer */
#define HELD_MS 250.0f
#define EDGE_STEADY 0.35f /* a full edge: what stays is this much softer, */
#define EDGE_MOVES 1.2f   /* and what moves this much stronger */
#define MOTOR_MS 30.0f
#define MOTOR_LEAD 1.0f
#define DRUM_FALL_MS 20.0f
/* The drive: under TURNS the motor stands; STEADY the most it is held at
 * (heat), what rises past it is the lead's, for tens of ms. */
#define SILENT 0.08f
#define ALIVE 8.0f /* under an eighth of its peak a note takes the hand's share with it */
#define TURNS 0.2f
#define STEADY 0.6f

static float clamp01(float x) {
    return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

static float toward(float from, float to, float dt, float ms) {
    return from + (to - from) * (dt / (dt + ms));
}

void tiles_feel_start(tiles_feel_state_t *s) {
    s->peak = FULL_LEVEL;
    s->held = 0.0f;
    s->motor = 0.0f;
}

float tiles_feel_step(tiles_feel_state_t *s, const tiles_feel_t *f, float energy, float routes, float hand, float dt_ms) {
    float dt = dt_ms > 50.0f ? 50.0f : dt_ms;
    float level = energy > 0.0f && energy < 1e6f ? sqrtf(energy) : 0.0f; /* a NaN is 0 too */
    float peak = level > s->peak ? toward(s->peak, level, dt, PEAK_RISE_MS) : toward(s->peak, level, dt, PEAK_FALL_MS);
    s->peak = peak > FULL_LEVEL ? peak : FULL_LEVEL;
    hand = clamp01(hand);
    float loud = clamp01(level / s->peak), sound = loud * (1.0f - HAND_SHARE + HAND_SHARE * hand);
    float x = (1.0f - f->follow) * hand * clamp01(ALIVE * loud) + f->follow * sound + (fabsf(routes) < 8.0f ? routes : 0.0f);
    x = clamp01(x);
    s->held = toward(s->held, x, dt, HELD_MS);
    x = clamp01(x * (1.0f - EDGE_STEADY * f->edge) + EDGE_MOVES * f->edge * (x - s->held));
    /* Ahead of the motor: more while it rises, less while it falls. */
    s->motor = toward(s->motor, x, dt, MOTOR_MS);
    float lead = x + MOTOR_LEAD * (x - s->motor);
    return lead <= SILENT ? 0.0f : clamp01(TURNS + (STEADY - TURNS) * lead + (lead > 1.0f ? (1.0f - STEADY) * (lead - 1.0f) : 0.0f));
}

float tiles_feel_drum(tiles_feel_state_t *s, float energy, bool falls, float dt_ms) {
    float dt = dt_ms > 50.0f ? 50.0f : dt_ms;
    float level = energy > 0.0f && energy < 1e6f ? sqrtf(energy) : 0.0f; /* a NaN is 0 too */
    s->peak = level > s->peak ? level : s->peak;
    float x = s->peak > 0.0f ? level / s->peak : 0.0f;
    /* A low drum's own waves don't show; only its fall does. */
    s->held = x = x > s->held && !falls ? x : toward(s->held, fminf(x, s->held), dt, DRUM_FALL_MS);
    s->motor = toward(s->motor, x, dt, MOTOR_MS);
    return x <= SILENT ? 0.0f : clamp01(TURNS + (1.0f - TURNS) * (x + MOTOR_LEAD * (x - s->motor)));
}

float tiles_feel_spin_ms(float level) {
    return -MOTOR_MS * logf(1.0f - fminf(clamp01(level), 0.95f));
}

/* Under it a knock isn't one. */
#define KNOCK_MIN 0.05f
#define KNOCK_MS_MIN 10.0f /* to start the motor at all */

void tiles_feel_knock(float strike, float whole_ms, float whole_drive, float *ms, float *drive) {
    strike = clamp01(strike);
    if (strike < KNOCK_MIN) {
        *ms = *drive = 0.0f;
        return;
    }
    *ms = KNOCK_MS_MIN + (whole_ms - KNOCK_MS_MIN) * strike;
    *drive = whole_drive * (0.5f + 0.5f * strike);
}

/* Four corners of the middle first, then outward: a beat felt all over. */
static const uint8_t k_spread[24] = {8, 11, 14, 17, 1, 6, 19, 24, 9, 10, 15, 16, 7, 12, 13, 18, 3, 4, 21, 22, 2, 5, 20, 23};

uint8_t tiles_feel_beat_pads(uint32_t touched, uint32_t sounds, uint8_t n, uint8_t *out) {
    const uint32_t passes[3] = {touched & sounds, touched & ~sounds, ~(touched | sounds)};
    uint8_t count = 0u;
    for (uint8_t pass = 0; pass < 3u; pass++) {
        for (uint8_t i = 0; i < 24u && count < n; i++) {
            if (((passes[pass] >> (k_spread[i] - 1u)) & 1u) != 0u) {
                out[count++] = k_spread[i];
            }
        }
    }
    return count;
}
