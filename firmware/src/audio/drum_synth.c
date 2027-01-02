#include "drum_synth.h"

#include "feel.h"

#include "audio_engine.h"
#include "audio_hot.h"
#include "drum_kits.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#define RATE ((float)TILES_AUDIO_RATE_HZ)
#define SILENT 0.0005f /* -66 dB: the drum has ended */
#define GONE 0.00001f  /* -100 dB: a layer of it has */
#define BLOCK 16u
#define FRAMES(ms) ((uint32_t)((ms) * RATE / 1000.0f))
#define REST_K 0.99308f /* 3 ms: cut shorter, a low drum clicks */
#define CHOKE_MS 5.0f

/* b1 and b2 follow from b0 and the kind (run_filter()). */
typedef struct {
    float b0, a1, a2, z[4]; /* its memory: the middle's, the sides' */
} filter_t;

typedef struct {
    bool on;
    uint8_t f1, f2, from, squares, bursts, hold; /* the grain holds a sample while (its place & hold) */
    float level_l, level_r;
    float tone, tone2, tone_k, tone2_k; /* the sines' levels, falling */
    float step, ratio, phase, phase2;   /* cycles a sample; in cycles */
    float sweep, sweep_k;
    uint32_t body;                      /* frames before the sines start to fall */
    float noise, metal, up;
    float env, env_k;                   /* the layer's envelope */
    float tail, tail_k, burst_k;
    uint32_t metal_at;                  /* where the metal's squares were at the hit: no two alike */
    uint32_t t, next, gap;              /* frames since the hit; to the next burst or the hold's end; between bursts */
    float click, click_step;
    float drive, step_size;             /* the grain's, against the drum's own level (0: none) */
    float wide, room, room_k;           /* the layer to the sides; its room, falling */
    filter_t a, b;
    float last_l, last_r, rest_l, rest_r; /* its last sample out; what a hit cut off, dying away */
} voice_t;

static voice_t s_v[TILES_DRUM_MODELS];
/* Core 0 writes them, a hit on core 1 reads them: one float each, whole. */
static volatile float s_pitch[TILES_DRUM_MODELS], s_decay[TILES_DRUM_MODELS];
static uint32_t s_noise = 0x2545F491u;

TILES_AUDIO_COLD static float decay_k(float ms) {
    return ms > 0.0f ? expf(-1000.0f / (ms * RATE)) : 0.0f;
}

/* RBJ's low-, high- and band-pass (constant peak), or one pole; its memory kept. */
TILES_AUDIO_COLD static void set_filter(filter_t *f, uint8_t kind, float hz, float q) {
    if (kind == F_OFF) {
        return;
    }
    hz = hz > 0.45f * RATE ? 0.45f * RATE : hz;
    if (kind == F_HP1) {
        f->b0 = 1.0f / (1.0f + 6.2831853f * hz / RATE);
        f->a1 = -f->b0;
        f->a2 = 0.0f;
        return;
    }
    float w = 6.2831853f * hz / RATE, c = cosf(w), alpha = sinf(w) / (2.0f * q), a0 = 1.0f + alpha;
    f->b0 = (kind == F_BP ? alpha : kind == F_LP ? 0.5f * (1.0f - c) : 0.5f * (1.0f + c)) / a0;
    f->a1 = -2.0f * c / a0;
    f->a2 = (1.0f - alpha) / a0;
}

TILES_AUDIO_COLD void tiles_drum_synth_init(void) {
    memset(s_v, 0, sizeof(s_v));
    for (uint32_t m = 0; m < TILES_DRUM_MODELS; m++) {
        s_pitch[m] = 1.0f;
        s_decay[m] = 1.0f;
    }
}

TILES_AUDIO_COLD void tiles_drum_synth_rest(void) {
    memset(s_v, 0, sizeof(s_v));
}

TILES_AUDIO_COLD void tiles_drum_synth_shape(uint8_t drum, float pitch, float decay) {
    if (drum < TILES_DRUM_MODELS) {
        s_pitch[drum] = pitch < 0.5f ? 0.5f : pitch > 2.0f ? 2.0f : pitch;
        s_decay[drum] = decay < 0.25f ? 0.25f : decay > 4.0f ? 4.0f : decay;
    }
}

TILES_AUDIO_COLD void tiles_drum_synth_hit(uint8_t kit, uint8_t drum, uint8_t velocity) {
    if (kit >= TILES_DRUM_SYNTH_KITS || drum >= TILES_DRUM_MODELS || velocity == 0u) {
        return;
    }
    const drum_t *d = &k_kits[kit][drum];
    voice_t *v = &s_v[drum];
    float vel = (float)(velocity > 127u ? 127u : velocity) / 127.0f;
    float level = vel * (0.45f + 0.55f * vel) * d->gain, p = s_pitch[drum], decay = s_decay[drum];
    /* Still ringing: no step where the new hit takes over. */
    v->rest_l = v->on ? v->last_l : 0.0f;
    v->rest_r = v->on ? v->last_r : 0.0f;
    v->level_l = level * (d->pan > 0.0f ? 1.0f - d->pan : 1.0f);
    v->level_r = level * (d->pan < 0.0f ? 1.0f + d->pan : 1.0f);
    /* The sines restart in phase: every hit has the same attack. */
    v->phase = v->phase2 = 0.0f;
    v->step = d->hz * p / RATE;
    v->ratio = d->ratio;
    v->tone = d->tone;
    v->tone2 = d->tone2;
    v->tone_k = decay_k(d->tone_ms * decay);
    v->tone2_k = decay_k(d->tone2_ms * decay);
    v->sweep = d->sweep;
    v->body = FRAMES(d->body_ms * decay);
    v->sweep_k = decay_k(d->sweep_ms);
    /* A band widens with its tune: as loud at any. */
    v->noise = d->f1 == F_BP ? d->noise / sqrtf(p) : d->noise;
    v->metal = d->squares != 0u ? d->metal / (float)d->squares : d->metal * (1.0f / (float)METALS);
    v->from = d->from;
    v->squares = d->squares != 0u ? d->squares : METALS;
    v->up = d->up * p * 4294967296.0f / RATE;
    v->bursts = d->bursts;
    v->gap = FRAMES(d->burst_gap);
    v->next = d->bursts != 0u ? v->gap : FRAMES(d->hold_ms);
    v->burst_k = decay_k(d->burst_ms);
    v->tail = d->bursts != 0u ? d->tail : 1.0f;
    v->tail_k = decay_k(d->noise_ms * decay);
    v->env = d->noise != 0.0f || d->metal != 0.0f ? 1.0f : 0.0f;
    v->env_k = d->bursts != 0u ? v->burst_k : 1.0f;
    v->click = d->click;
    v->click_step = d->click_ms > 0.0f ? d->click / (float)FRAMES(d->click_ms) : 0.0f;
    v->drive = d->drive;
    v->step_size = d->bits != 0u ? 1.0f / (float)(1u << (d->bits - 1u)) : 0.0f;
    v->hold = d->coarse != 0u ? (uint8_t)(d->coarse - 1u) : 0u;
    v->wide = d->wide;
    v->room = d->room;
    v->room_k = decay_k(d->room_ms * decay);
    v->f1 = d->f1;
    v->f2 = d->f2;
    set_filter(&v->a, d->f1, d->f1_hz * p, d->f1_q);
    set_filter(&v->b, d->f2, d->f2_hz, d->f2_q);
    v->t = 0u;
    v->metal_at = s_noise;
    v->on = true;
    if (d->chokes != 0u) { /* the closed hat ends the open one */
        voice_t *c = &s_v[d->chokes - 1u];
        c->tone_k = c->tone2_k = c->env_k = c->tail_k = c->room_k = decay_k(CHOKE_MS);
        c->tail = c->env;
        c->body = 0u;
        c->next = c->t;
        c->bursts = 0u;
    }
}

/* sin(2 pi p), p in [0, 1): a parabola refined (error ~0.1 %). */
static inline float sin01(float p) {
    float x = p - 0.5f, s = x * (8.0f - 16.0f * fabsf(x));
    return -(0.225f * (s * fabsf(s) - s) + s);
}

static inline float noise(void) {
    s_noise ^= s_noise << 13;
    s_noise ^= s_noise >> 17;
    s_noise ^= s_noise << 5;
    return (float)(int32_t)s_noise * (1.0f / 2147483648.0f);
}

/* Over x, and over s if there are sides: together, neither waits on itself. */
static __attribute__((noinline)) void TILES_AUDIO_HOT(run_filter)(filter_t *f, uint8_t kind, float *x, float *s, uint32_t n) {
    float b0 = f->b0, a1 = f->a1, a2 = f->a2, z1 = f->z[0], z2 = f->z[1];
    float b1 = kind == F_LP ? 2.0f * b0 : kind == F_HP ? -2.0f * b0 : kind == F_BP ? 0.0f : -b0;
    float b2 = kind == F_BP ? -b0 : kind == F_HP1 ? 0.0f : b0;
    if (s != NULL) {
        float w1 = f->z[2], w2 = f->z[3];
        for (uint32_t i = 0; i < n; i++) {
            float in = x[i], is = s[i], y = b0 * in + z1, ys = b0 * is + w1;
            z1 = b1 * in - a1 * y + z2;
            w1 = b1 * is - a1 * ys + w2;
            z2 = b2 * in - a2 * y;
            w2 = b2 * is - a2 * ys;
            x[i] = y;
            s[i] = ys;
        }
        f->z[2] = w1;
        f->z[3] = w2;
    } else {
        for (uint32_t i = 0; i < n; i++) {
            float in = x[i], y = b0 * in + z1;
            z1 = b1 * in - a1 * y + z2;
            z2 = b2 * in - a2 * y;
            x[i] = y;
        }
    }
    f->z[0] = z1;
    f->z[1] = z2;
}

/* A block's noise, one for the middle and one for the sides, every drum's. */
static float s_white[2][BLOCK];
static float s_felt[TILES_DRUM_MODELS]; /* each drum's energy, for the motors (feel.h) */

/* The noise and the metal, filtered, under their envelope: over x, and to
 * the sides over s (left +, right -) if it goes there: true. Their room is
 * the same noise, falling slower, as much to the sides as in the middle. */
static inline bool layer(voice_t *v, float *x, float *s, uint32_t n) {
    if (v->t >= v->next) { /* the next burst; after the last, or the hold, the tail */
        if (v->bursts > 1u) {
            v->bursts--;
            v->next += v->gap;
            v->env = 1.0f;
        } else if (v->bursts != 0u || v->env_k != v->tail_k) {
            v->bursts = 0u;
            v->env = v->tail;
            v->env_k = v->tail_k;
        }
    }
    bool sides = v->wide + v->room > 0.0f;
    float noise = v->noise, metal = v->metal;
    for (uint32_t i = 0; i < n; i++) {
        x[i] = noise * s_white[0][i];
        s[i] = noise * s_white[1][i];
    }
    if (metal != 0.0f) {
        /* How many squares are up, the even ones and, 16 bits higher, the
         * odd: those lean the other way to the sides. */
        uint32_t up[BLOCK] = {0}, squares = v->squares;
        for (uint32_t q = v->from; q < v->from + squares; q += 2u) {
            uint32_t inc = (uint32_t)(s_metal_hz[q] * v->up), inc2 = (uint32_t)(s_metal_hz[q + 1u] * v->up);
            uint32_t from = v->metal_at + v->t, at = from * inc, at2 = from * inc2;
            for (uint32_t i = 0; i < n; i++) {
                at += inc;
                at2 += inc2;
                up[i] += (at >> 31) + ((at2 >> 31) << 16);
            }
        }
        for (uint32_t i = 0; i < n; i++) {
            int32_t even = (int32_t)(up[i] & 0xFFFFu), odd = (int32_t)(up[i] >> 16);
            x[i] += metal * (float)(2 * (even + odd) - (int32_t)squares);
            s[i] += metal * (float)(2 * (odd - even));
        }
    }
    if (v->f1 != F_OFF) {
        run_filter(&v->a, v->f1, x, sides ? s : NULL, n);
    }
    float env = v->env, k = v->env_k, room = v->room, rk = v->room_k, wide = v->wide;
    for (uint32_t i = 0; i < n; i++) {
        x[i] *= env + room;
        s[i] *= env * wide + room;
        env *= k;
        room *= rk;
    }
    v->env = env;
    v->room = room;
    return sides;
}

/* One of the drum's sines, over x. */
static __attribute__((noinline)) void TILES_AUDIO_HOT(sine)(const voice_t *v, float *phase, float *level, float k, float step,
                                                            float *x, uint32_t n) {
    float p = *phase, a = *level, sweep = step * v->sweep, sweep_k = v->sweep_k;
    k = v->t >= v->body ? k : 1.0f;
    for (uint32_t i = 0; i < n; i++) {
        p += step + sweep;
        p -= (float)(int32_t)p;
        x[i] += sin01(p) * a;
        a *= k;
        sweep *= sweep_k;
    }
    *phase = p;
    *level = a;
}

static void TILES_AUDIO_HOT(render_drum)(voice_t *v, float *l, float *r, uint32_t n) {
    float x[BLOCK], s[BLOCK];
    bool sides = false;
    if (v->env + v->room > GONE || v->bursts != 0u) {
        sides = layer(v, x, s, n);
    } else {
        memset(x, 0, sizeof(x));
    }
    if (v->tone > GONE) {
        sine(v, &v->phase, &v->tone, v->tone_k, v->step, x, n);
    }
    if (v->tone2 > GONE) {
        sine(v, &v->phase2, &v->tone2, v->tone2_k, v->step * v->ratio, x, n);
    }
    for (uint32_t i = 0; i < n; i++) {
        v->sweep *= v->sweep_k;
    }
    for (uint32_t i = 0; i < n && v->click > 0.0f; i++) {
        x[i] += v->click * s_white[0][i];
        v->click -= v->click_step;
    }
    if (v->drive != 0.0f) {
        for (uint32_t i = 0; i < n; i++) {
            float y = v->drive * x[i];
            x[i] = y / (1.0f + fabsf(y));
        }
    }
    if (v->f2 != F_OFF) {
        run_filter(&v->b, v->f2, x, sides ? s : NULL, n);
    }
    float loud = v->tone + v->tone2 + (v->bursts != 0u ? 1.0f : v->env + v->room); /* what still rings */
    if (v->step_size != 0.0f) {
        /* The grain fades with the drum, as a sample's does through its envelope. */
        float size = v->step_size * (loud > 1.0f ? 1.0f : loud) + 1e-6f, per = 1.0f / size;
        for (uint32_t i = 0; i < n; i++) {
            x[i] = (i & v->hold) != 0u ? x[i - 1u] : size * (float)(int32_t)(per * x[i] + (x[i] < 0.0f ? -0.5f : 0.5f));
        }
    }
    if (!sides) {
        memset(s, 0, sizeof(s));
    }
    float ll = v->level_l, lr = v->level_r;
    for (uint32_t i = 0; i < n; i++) {
        l[i] += (x[i] + s[i]) * ll;
        r[i] += (x[i] - s[i]) * lr;
    }
    v->last_l = (x[n - 1u] + s[n - 1u]) * ll;
    v->last_r = (x[n - 1u] - s[n - 1u]) * lr;
    float rl = v->rest_l, rr = v->rest_r;
    if (fabsf(rl) + fabsf(rr) > GONE) {
        for (uint32_t i = 0; i < n; i++) {
            l[i] += rl;
            r[i] += rr;
            rl *= REST_K;
            rr *= REST_K;
        }
        v->last_l += v->rest_l = rl;
        v->last_r += v->rest_r = rr;
    }
    v->t += n;
    if (loud * (v->drive > 1.0f ? v->drive : 1.0f) < SILENT && v->click <= 0.0f) {
        v->on = false;
        memset(v->a.z, 0, sizeof(v->a.z));
        memset(v->b.z, 0, sizeof(v->b.z));
    }
}

void TILES_AUDIO_HOT(tiles_drum_synth_render)(uint8_t drums, float *l, float *r, uint32_t n) {
    for (uint32_t at = 0; at < n; at += BLOCK) {
        uint32_t some = n - at < BLOCK ? n - at : BLOCK;
        bool any = false;
        for (uint32_t m = 0; m < TILES_DRUM_MODELS; m++) {
            if (((drums >> m) & 1u) == 0u) {
                continue;
            }
            s_felt[m] *= 1.0f - TILES_FEEL_SMOOTH;
            if (!s_v[m].on) {
                continue;
            }
            for (uint32_t i = 0; i < some && !any; i++) {
                s_white[0][i] = noise();
                s_white[1][i] = noise();
            }
            any = true;
            render_drum(&s_v[m], &l[at], &r[at], some);
            s_felt[m] += TILES_FEEL_SMOOTH * (s_v[m].last_l * s_v[m].last_l + s_v[m].last_r * s_v[m].last_r);
        }
    }
}

TILES_AUDIO_COLD float tiles_drum_synth_felt(uint8_t drum) {
    return drum < TILES_DRUM_MODELS ? s_felt[drum] : 0.0f;
}

uint8_t tiles_drum_synth_voices(void) {
    uint8_t n = 0;
    for (uint32_t m = 0; m < TILES_DRUM_MODELS; m++) {
        n = (uint8_t)(n + (s_v[m].on ? 1u : 0u));
    }
    return n;
}
