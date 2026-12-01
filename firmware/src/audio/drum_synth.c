#include "drum_synth.h"

#include "audio_engine.h"
#include "audio_hot.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

/* Every model: a body (a sine swept down, metal squares or filtered noise)
 * under one or two exponential envelopes. Times and pitches are first
 * guesses, tuned by ear on the board. */

#define RATE ((float)TILES_AUDIO_RATE_HZ)
#define SILENT 0.0005f      /* -66 dB: the voice ends */
#define MS(x) ((uint32_t)((x) * RATE / 1000.0f))
#define CLAP_BURST_MS 10.0f /* three bursts this far apart, then the tail */
#define METALS 6u

typedef struct {
    float b0, b1, b2, a1, a2;
} biquad_t;

typedef struct {
    bool on;
    float level;          /* the hit's, from velocity */
    float amp, amp_k;     /* the main envelope and its per-sample factor */
    float env2, env2_k;   /* the second: the pitch sweep, the body or a burst */
    float phase, phase2;  /* sines, in cycles */
    float z1, z2, hp_x;   /* filter memory */
    uint32_t t;           /* samples since the hit */
    uint32_t metal[METALS];
} voice_t;

typedef struct {
    float amp_ms, env2_ms;
} model_t;

/* Main and second envelope's time constants, per model. */
static const model_t k_model[TILES_DRUM_MODELS] = {
    [TILES_DRUM_KICK] = {340.0f, 24.0f},  /* body, pitch sweep */
    [TILES_DRUM_SNARE] = {150.0f, 60.0f}, /* noise, body */
    [TILES_DRUM_HAT] = {42.0f, 0.0f},
    [TILES_DRUM_CLAP] = {190.0f, 3.0f},   /* tail, each burst */
    [TILES_DRUM_TOM] = {280.0f, 70.0f},   /* body, pitch sweep */
    [TILES_DRUM_RIM] = {24.0f, 7.0f},     /* low ring, high click */
    [TILES_DRUM_CYMBAL] = {950.0f, 0.0f},
    [TILES_DRUM_ZAP] = {150.0f, 28.0f},   /* body, pitch sweep */
};

/* The metal: six squares at inharmonic ratios, for the hat and the cymbal. */
static const float k_metal_hz[METALS] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};

static voice_t s_v[TILES_DRUM_MODELS];
static float s_amp_k[TILES_DRUM_MODELS], s_env2_k[TILES_DRUM_MODELS];
static uint32_t s_metal_inc[2][METALS];  /* hat, cymbal (a fifth up) */
static biquad_t s_hat_hp, s_cym_hp, s_clap_bp;
static float s_snare_hp_a, s_rim_hp_a;
static uint32_t s_noise = 0x2545F491u;

static float decay_k(float ms) {
    return ms > 0.0f ? expf(-1000.0f / (ms * RATE)) : 0.0f;
}

/* RBJ's high-pass and band-pass (constant peak), worked out once. */
static biquad_t biquad(bool band, float hz, float q) {
    float w = 6.2831853f * hz / RATE, c = cosf(w), alpha = sinf(w) / (2.0f * q), a0 = 1.0f + alpha;
    biquad_t f;
    if (band) {
        f.b0 = alpha / a0;
        f.b1 = 0.0f;
        f.b2 = -alpha / a0;
    } else {
        f.b0 = (1.0f + c) * 0.5f / a0;
        f.b1 = -(1.0f + c) / a0;
        f.b2 = f.b0;
    }
    f.a1 = -2.0f * c / a0;
    f.a2 = (1.0f - alpha) / a0;
    return f;
}

TILES_AUDIO_COLD void tiles_drum_synth_init(void) {
    memset(s_v, 0, sizeof(s_v));
    for (uint32_t m = 0; m < TILES_DRUM_MODELS; m++) {
        s_amp_k[m] = decay_k(k_model[m].amp_ms);
        s_env2_k[m] = decay_k(k_model[m].env2_ms);
    }
    for (uint32_t i = 0; i < METALS; i++) {
        s_metal_inc[0][i] = (uint32_t)(k_metal_hz[i] / RATE * 4294967296.0f);
        s_metal_inc[1][i] = (uint32_t)(k_metal_hz[i] * 1.5f / RATE * 4294967296.0f);
    }
    s_hat_hp = biquad(false, 7000.0f, 0.9f);
    s_cym_hp = biquad(false, 5200.0f, 0.7f);
    s_clap_bp = biquad(true, 1150.0f, 1.3f);
    s_snare_hp_a = 1.0f / (1.0f + 6.2831853f * 1400.0f / RATE);
    s_rim_hp_a = 1.0f / (1.0f + 6.2831853f * 2500.0f / RATE);
}

void tiles_drum_synth_hit(uint8_t model, uint8_t velocity) {
    if (model >= TILES_DRUM_MODELS || velocity == 0u) {
        return;
    }
    voice_t *v = &s_v[model];
    float vel = (float)(velocity > 127u ? 127u : velocity) / 127.0f;
    v->on = true;
    v->level = vel * (0.45f + 0.55f * vel);
    v->amp = 1.0f;
    v->amp_k = s_amp_k[model];
    v->env2 = 1.0f;
    v->env2_k = s_env2_k[model];
    v->t = 0u;
    /* The sines restart in phase: every hit has the same attack. */
    v->phase = 0.0f;
    v->phase2 = 0.0f;
    if (model == TILES_DRUM_CLAP) {
        v->amp = 0.0f; /* the tail starts after the bursts */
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

static inline float run_biquad(const biquad_t *f, voice_t *v, float x) {
    float y = f->b0 * x + v->z1;
    v->z1 = f->b1 * x - f->a1 * y + v->z2;
    v->z2 = f->b2 * x - f->a2 * y;
    return y;
}

static inline float step_phase(float p, float hz) {
    p += hz * (1.0f / RATE);
    return p >= 1.0f ? p - 1.0f : p;
}

static inline float metal(voice_t *v, const uint32_t *inc) {
    float sum = 0.0f;
    for (uint32_t i = 0; i < METALS; i++) {
        v->metal[i] += inc[i];
        sum += (int32_t)v->metal[i] < 0 ? 1.0f : -1.0f;
    }
    return sum * (1.0f / (float)METALS);
}

/* A model's next sample, before its level; false once it has rung out. */
static inline float sample(uint32_t m, voice_t *v) {
    float y = 0.0f;
    switch (m) {
    case TILES_DRUM_KICK: { /* 150 Hz falling to 46, a click on top, pushed into a soft clip */
        float hz = 46.0f + 104.0f * v->env2;
        v->phase = step_phase(v->phase, hz);
        float click = v->t < MS(2.0f) ? noise() * 0.35f * (1.0f - (float)v->t / (float)MS(2.0f)) : 0.0f;
        float x = 2.4f * (sin01(v->phase) * v->amp + click);
        y = 1.15f * x / (1.0f + fabsf(x));
        break;
    }
    case TILES_DRUM_SNARE: { /* two tuned heads under bright noise */
        v->phase = step_phase(v->phase, 180.0f);
        v->phase2 = step_phase(v->phase2, 330.0f);
        float n = noise(), hp = s_snare_hp_a * (v->z1 + n - v->hp_x);
        v->z1 = hp;
        v->hp_x = n;
        y = 0.26f * (sin01(v->phase) + 0.6f * sin01(v->phase2)) * v->env2 + 0.4f * hp * v->amp;
        break;
    }
    case TILES_DRUM_HAT: /* metal and a little noise, high-passed, short */
        y = 0.9f * run_biquad(&s_hat_hp, v, metal(v, s_metal_inc[0]) + 0.35f * noise()) * v->amp;
        break;
    case TILES_DRUM_CLAP: { /* three quick bursts of band-passed noise, then the tail */
        uint32_t burst = MS(CLAP_BURST_MS);
        if (v->t < 3u * burst) {
            if (v->t % burst == 0u) {
                v->env2 = 1.0f;
            }
        } else if (v->t == 3u * burst) {
            v->amp = 1.0f;
        }
        float env = v->t < 3u * burst ? v->env2 : 0.75f * v->amp;
        y = 2.2f * run_biquad(&s_clap_bp, v, noise()) * env;
        break;
    }
    case TILES_DRUM_TOM: { /* 135 Hz falling to 98 */
        float hz = 98.0f + 37.0f * v->env2;
        v->phase = step_phase(v->phase, hz);
        float click = v->t < MS(1.5f) ? noise() * 0.2f : 0.0f;
        y = 0.64f * (sin01(v->phase) * v->amp + click);
        break;
    }
    case TILES_DRUM_RIM: { /* a high click over a short low ring */
        v->phase = step_phase(v->phase, 470.0f);
        v->phase2 = step_phase(v->phase2, 1700.0f);
        float n = noise(), hp = s_rim_hp_a * (v->z1 + n - v->hp_x);
        v->z1 = hp;
        v->hp_x = n;
        y = 0.31f * sin01(v->phase) * v->amp + 0.28f * sin01(v->phase2) * v->env2 + (v->t < MS(1.0f) ? 0.25f * hp : 0.0f);
        break;
    }
    case TILES_DRUM_CYMBAL: /* the hat's metal a fifth up, long */
        y = 0.45f * run_biquad(&s_cym_hp, v, metal(v, s_metal_inc[1]) + 0.5f * noise()) * v->amp;
        break;
    case TILES_DRUM_ZAP: { /* a sine diving from 2.6 kHz */
        float hz = 70.0f + 2530.0f * v->env2;
        v->phase = step_phase(v->phase, hz);
        y = 0.6f * sin01(v->phase) * v->amp;
        break;
    }
    default:
        break;
    }
    v->amp *= v->amp_k;
    v->env2 *= v->env2_k;
    v->t++;
    return y;
}

void TILES_AUDIO_HOT(tiles_drum_synth_render)(float *l, float *r, uint32_t n) {
    for (uint32_t m = 0; m < TILES_DRUM_MODELS; m++) {
        voice_t *v = &s_v[m];
        if (!v->on) {
            continue;
        }
        float g = v->level;
        /* The hat a little right, the cymbal a little left; the rest centred. */
        float gl = m == TILES_DRUM_HAT ? 0.85f * g : g, gr = m == TILES_DRUM_CYMBAL ? 0.85f * g : g;
        for (uint32_t i = 0; i < n; i++) {
            float y = sample(m, v);
            l[i] += y * gl;
            r[i] += y * gr;
        }
        bool bursting = m == TILES_DRUM_CLAP && v->t < 3u * MS(CLAP_BURST_MS);
        if (!bursting && v->amp < SILENT && v->env2 < SILENT) {
            v->on = false;
            v->z1 = v->z2 = v->hp_x = 0.0f;
        }
    }
}

uint8_t tiles_drum_synth_voices(void) {
    uint8_t n = 0;
    for (uint32_t m = 0; m < TILES_DRUM_MODELS; m++) {
        n = (uint8_t)(n + (s_v[m].on ? 1u : 0u));
    }
    return n;
}
