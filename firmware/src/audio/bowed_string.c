#include "bowed_string.h"

#include "audio_hot.h"
#include "synth_dsp.h"

#include <math.h>
#include <string.h>
#if defined(__ARM_FEATURE_SAT)
#include <arm_acle.h>
#endif

#define FULL 9000.0f  /* a line's units to a speed of 1 */
#define GUARD 3u      /* a line's first samples again after its last: four in a row anywhere */
#define GIVE 1.3f     /* the string rolls under the bow: it gives more there than its waves do */
#define SLIDE 0.3f    /* sliding friction over static, at a fast slip */
#define SLIDE_V 0.08f /* the slip's speed where it has fallen halfway */
#define TOP_COS 0.79335334f /* cos(2 pi 5000 / 48000): the top's ring is set at 5 kHz */
#define DB60 9.9657843f     /* log2(1000) */

static inline int32_t sat16(int32_t v) {
#if defined(__ARM_FEATURE_SAT)
    return __ssat(v, 16);
#else
    return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
#endif
}

/* Toward zero: a quiet string dies, it never cycles. */
static inline int16_t to16(float v) {
    return (int16_t)sat16((int32_t)(v * FULL));
}

/* A trip's one-pole for the share `g` of the lowest's gain left at 5 kHz. */
static float one_pole(float g) {
    g = g < 0.999f ? g * g : 0.998f;
    float q = 1.0f - g * TOP_COS, h = 1.0f - g;
    return synth_clamp((q - __builtin_sqrtf(q * q - h * h)) / h, 0.0f, 0.85f);
}

void tiles_string_init(tiles_string_t *s, int16_t *lines, uint32_t units, float period, float place) {
    memset(s, 0, sizeof(*s));
    memset(lines, 0, units * TILES_STRING_UNIT * sizeof(int16_t));
    uint32_t near = units * TILES_STRING_UNIT * 3u / 16u;
    s->near = lines;
    s->near_n = (uint16_t)(near - GUARD);
    s->far = lines + near;
    s->far_n = (uint16_t)(units * TILES_STRING_UNIT - near - GUARD);
    s->longest = (float)(units * TILES_STRING_UNIT_PERIOD);
    s->period = period < s->longest ? period : s->longest;
    s->place = place;
}

void tiles_string_loss(tiles_string_t *s, float hz, float ring_s, float top_s) {
    s->gain = synth_exp2(-DB60 / (ring_s * hz));
    s->loss = one_pole(synth_exp2(-DB60 / (top_s * hz)) / s->gain);
    float w = hz * (1.0f / SYNTH_RATE);
    float y = s->loss * synth_sin_turns(w) / (1.0f - s->loss * synth_sin_turns(w + 0.25f));
    s->late = y * (1.0f - y * y * (1.0f / 3.0f)) / (6.2831853f * w); /* its phase: an arctangent, y small */
    s->loss_hz = hz;
}

/* Fills a line with what passed over the last trips: line[size - i] is i
 * samples old. */
static void put(int16_t *line, uint32_t size, uint32_t i, float v) {
    uint32_t k = i != 0u ? size - i : 0u;
    int16_t x = to16(v);
    line[k] = x;
    if (k < GUARD) {
        line[size + k] = x;
    }
}

/* A rising ramp and a drop a period, the drop a bow's place later on the
 * finger's side. */
void tiles_string_seed(tiles_string_t *s, float speed) {
    float p = s->period, slope = speed / (s->place * p), t = 0.0f;
    for (uint32_t i = 0; i < s->near_n; i++) {
        put(s->near, s->near_n, i, (0.5f * p - t) * slope);
        t += 1.0f;
        t -= t >= p ? p : 0.0f;
    }
    t = s->place * p;
    for (uint32_t i = 0; i < s->far_n; i++) {
        put(s->far, s->far_n, i, (t - 0.5f * p) * slope);
        t += 1.0f;
        t -= t >= p ? p : 0.0f;
    }
    s->near_w = s->far_w = 0u;
}

/* A string pulled to a corner is two waves of its slope; the finger's
 * width rounds them. */
void tiles_string_pluck(tiles_string_t *s, float at, float amount) {
    float len = 0.5f * s->period, bow = s->place * len, corner = at * len, soft = 0.0f;
    float up = amount * 0.5f / at, down = -amount * 0.5f / (1.0f - at);
    for (uint32_t i = s->near_n; i-- > 0u;) {
        soft += 0.25f * ((__builtin_fabsf(bow - (float)i) < corner ? up : down) - soft);
        put(s->near, s->near_n, i, soft);
    }
    soft = 0.0f;
    for (uint32_t i = s->far_n; i-- > 0u;) {
        soft += 0.25f * ((len - __builtin_fabsf(len - bow - (float)i) < corner ? up : down) - soft);
        put(s->far, s->far_n, i, -soft);
    }
    s->near_w = s->far_w = 0u;
}

/* A line `d` samples ago (at least 1), in its units: between four samples
 * (Lagrange). w: the newest. */
static inline float tap(const int16_t *line, int32_t size, int32_t w, float d) {
    int32_t i = (int32_t)d, k = w - i - 2;
    float f = d - (float)i, f1 = f - 1.0f, f2 = f - 2.0f, g = f + 1.0f;
    const int16_t *x = line + (k < 0 ? k + size : k);
    float x3 = (float)x[0], x2 = (float)x[1], x1 = (float)x[2], x0 = (float)x[3];
    return f1 * f2 * (0.5f * g * x1 - (1.0f / 6.0f) * f * x0) + f * g * ((1.0f / 6.0f) * f1 * x3 - 0.5f * f2 * x2);
}

static inline int32_t push(int16_t *line, int32_t size, int32_t w, float v) {
    w = w + 1 >= size ? 0 : w + 1;
    int16_t x = to16(v);
    line[w] = x;
    if (w < (int32_t)GUARD) {
        line[size + w] = x;
    }
    return w;
}

void TILES_AUDIO_HOT(tiles_string_run)(tiles_string_t *s, tiles_string_bow_t *b, float period, float place, uint32_t *rng,
                                       float *out, uint32_t n) {
    int16_t *near = s->near, *far = s->far;
    const int32_t near_n = s->near_n, far_n = s->far_n;
    int32_t near_w = s->near_w, far_w = s->far_w;
    period = period < s->longest ? period : s->longest;
    const float most_near = (float)near_n - 3.0f, most_far = (float)far_n - 3.0f, around = 2.0f + s->late;
    float d = synth_clamp(s->place * s->period - 1.0f, 1.0f, most_near), e = synth_clamp(s->period - d - around, 1.0f, most_far);
    float d_to = synth_clamp(place * period - 1.0f, 1.0f, most_near), e_to = synth_clamp(period - d_to - around, 1.0f, most_far);
    const float per = 1.0f / (float)n, d_step = (d_to - d) * per, e_step = (e_to - e) * per;
    s->period = period;
    s->place = place;
    const float keep = s->loss, take = (1.0f - s->loss) * s->gain * (1.0f / FULL), limit = b->on ? b->limit * GIVE : 0.0f;
    const float rasp = b->rasp, jitter = b->jitter, to = b->to, k = b->k;
    float speed = b->speed, ramp = b->ramp, lp = s->lp, hair = s->hair;
    bool slips = s->slips && limit > 0.0f;
    for (uint32_t i = 0; i < n; i++) {
        d += d_step;
        e += e_step;
        float bridge = tap(near, near_n, near_w, d);
        lp = keep * lp + take * bridge;
        float from_finger = tap(far, far_n, far_w, e) * (-1.0f / FULL), from_bridge = -lp, f = 0.0f;
        out[i] = bridge * (1.0f / FULL);
        if (b->on) {
            hair += 0.35f * (synth_rand_bipolar(rng) - hair);
            if (ramp > 0.0f) {
                speed += ramp; /* a steady acceleration, as a bow starts */
                if (speed >= to) {
                    speed = to;
                    ramp = 0.0f;
                }
            } else {
                speed += k * (to - speed);
            }
        }
        if (limit > 0.0f) {
            /* Stuck, the string goes with the bow. Past the grip it slips
             * at the speed where the sliding friction holds it, and goes
             * on slipping until there is none. */
            float pull = speed * (1.0f + jitter * hair) - from_finger - from_bridge, a = __builtin_fabsf(pull), slip = 0.0f;
            float grip = slips ? limit * (1.0f + rasp * hair) : limit;
            if (a > grip || slips) {
                float h = 0.5f * (a - SLIDE_V - grip * SLIDE), q = h * h + SLIDE_V * (a - grip);
                slip = q > 0.0f ? __builtin_fmaxf(h + __builtin_sqrtf(q), 0.0f) : 0.0f;
            }
#ifdef TILES_BOWED_PROBE
            {
                extern uint32_t g_bowed_probe_slips;
                g_bowed_probe_slips += slip > 0.0f && !slips;
            }
#endif
            slips = slip > 0.0f;
            f = __builtin_copysignf((a - slip) * (1.0f / GIVE), pull);
        }
        near_w = push(near, near_n, near_w, from_finger + f);
        far_w = push(far, far_n, far_w, from_bridge + f);
    }
    s->near_w = (uint16_t)near_w;
    s->far_w = (uint16_t)far_w;
    s->lp = lp;
    s->hair = hair;
    s->slips = slips;
    b->speed = speed;
    b->ramp = ramp;
}

/* The lines' lengths at size 1, and which add to the output or take the
 * input upside down (a bit a line): the first four the middle's. */
static const uint8_t k_len[TILES_BODY_NET_LINES] = {53, 101, 151, 173, 67, 83, 113, 131};
#define OUT_NEG 0x5Cu
#define IN_NEG 0x82u
#define NET_RING_S 0.16f
#define NET_TOP_S 0.03f
#define NET_WIDTH 0.45f

void tiles_body_net_set(tiles_body_net_t *b, int16_t *lines, float size, float from_hz) {
    memset(b, 0, sizeof(*b));
    memset(lines, 0, TILES_BODY_NET_SAMPLES * sizeof(int16_t));
    b->lines = lines;
    b->loss = one_pole(synth_exp2(-DB60 * 110.0f * size / SYNTH_RATE * (1.0f / NET_TOP_S - 1.0f / NET_RING_S)));
    for (uint32_t k = 0; k < TILES_BODY_NET_LINES; k++) {
        b->len[k] = (uint8_t)((uint32_t)(size * (float)k_len[k]) | 1u);
        b->gain[k] = (1.0f - b->loss) * synth_exp2(-DB60 * (float)b->len[k] / (NET_RING_S * SYNTH_RATE));
    }
    b->k_hp = 1.0f - synth_exp2(-9.0647203f * from_hz / SYNTH_RATE);
}

void TILES_AUDIO_HOT(tiles_body_net_run)(tiles_body_net_t *b, const float *in, float level, float *l, float *r, uint32_t n) {
    /* Every line is longer than a block: each gives its whole block first,
     * then takes the others' sum and the input in the same places. */
    float sum[16] = {0}, wide[2][16] = {{0}};
    const float loss = b->loss;
    int16_t *line = b->lines;
    for (uint32_t k = 0; k < TILES_BODY_NET_LINES; k++) {
        const uint32_t len = b->len[k];
        const float gain = b->gain[k], sign = (OUT_NEG >> k & 1u) != 0u ? -1.0f : 1.0f;
        float lp = b->lp[k], *y = wide[k >> 2];
        uint32_t p = b->pos[k];
        for (uint32_t i = 0; i < n; i++) {
            float v = (float)line[p];
            lp = loss * lp + gain * v;
            y[i] += sign * v;
            sum[i] += lp;
            line[p] = (int16_t)(int32_t)lp;
            p = p + 1u >= len ? 0u : p + 1u;
        }
        b->lp[k] = lp;
        line += len;
    }
    int32_t add[2][16];
    float hp = b->hp;
    for (uint32_t i = 0; i < n; i++) {
        hp += b->k_hp * (in[i] - hp);
        float x = (in[i] - hp) * level * FULL, back = -0.25f * sum[i], mid = wide[0][i] * (1.0f / FULL),
              side = wide[1][i] * (NET_WIDTH / FULL);
        add[0][i] = (int32_t)(back + x);
        add[1][i] = (int32_t)(back - x);
        l[i] += mid + side;
        r[i] += mid - side;
    }
    b->hp = hp;
    line = b->lines;
    for (uint32_t k = 0; k < TILES_BODY_NET_LINES; k++) {
        const uint32_t len = b->len[k];
        const int32_t *a = add[IN_NEG >> k & 1u];
        uint32_t p = b->pos[k];
        for (uint32_t i = 0; i < n; i++) {
            line[p] = (int16_t)sat16((int32_t)line[p] + a[i]);
            p = p + 1u >= len ? 0u : p + 1u;
        }
        b->pos[k] = (uint8_t)p;
        line += len;
    }
}
