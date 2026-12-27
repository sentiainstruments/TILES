#include "piano_voice.h"

#include "audio_hot.h"

#include <math.h>
#include <string.h>

extern const uint8_t tiles_piano_set[]; /* piano_set.S */

#define STEP_S ((float)SYNTH_CTRL / SYNTH_RATE)
#define INPUT_SMOOTH 0.2256f /* as the wavetable voice's: ~8 ms */
#define BYTES 13u            /* a block: the scale and predictor, then 3 bits a sample */
#define STEP_MAX 8.0f        /* samples a sample: a bend's furthest */
#define OPEN_OCT 4.4f        /* over 1 kHz: the filter is out of the way */
/* Measured on the piano: a medium strike is a loud one closed to 1.8 kHz, a
 * soft one a medium one closed to 800 Hz. */
#define LOUD_FROM_OCT 0.85f
#define SOFT_OCT (-0.32f)
#define SOFT_VELOCITY 0.24f
#define HIGH_OCT 0.05f       /* a semitone over C5: a high note's own tone is up there */
#define UNDAMPED 88.0f       /* the keys from here up have no damper */
#define QUIET 0.0003f

/* The set's head, then its notes: for each key the loud one, then the medium. */
typedef struct {
    char magic[4];
    uint32_t count, bytes, unused;
} head_t;

static inline const tiles_piano_note_t *notes(uint32_t *count) {
    const head_t *h = (const head_t *)(const void *)tiles_piano_set;
    *count = h->count;
    return (const tiles_piano_note_t *)(const void *)(tiles_piano_set + sizeof(head_t));
}

static float TILES_AUDIO_HOT(octaves)(float x) {
    return synth_exp2(x);
}

/* One block of one side: x's last four samples lead on to the next 32. */
static void TILES_AUDIO_HOT(decode)(const uint8_t *d, const float (*predict)[4], float *x) {
    static const float k_scale[2] = {0.5f, 0.70710678f};
    const float *p = predict[d[0] & 7u];
    const uint32_t s = d[0] >> 3;
    const float scale = k_scale[s & 1u] * (float)(1u << (s >> 1));
    float value[8];
    for (uint32_t i = 0; i < 8u; i++) {
        value[i] = ((float)(int32_t)i - 3.5f) * scale;
    }
    float h4 = x[TILES_PIANO_BLOCK], h3 = x[TILES_PIANO_BLOCK + 1u], h2 = x[TILES_PIANO_BLOCK + 2u],
          h1 = x[TILES_PIANO_BLOCK + 3u];
    const float p1 = p[0], p2 = p[1], p3 = p[2], p4 = p[3];
    x[0] = h4;
    x[1] = h3;
    x[2] = h2;
    x[3] = h1;
    x += TILES_PIANO_PAST;
    d++;
    for (uint32_t g = 0; g < TILES_PIANO_BLOCK / 8u; g++, d += 3) {
        uint32_t bits = (uint32_t)d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16;
        for (uint32_t i = 0; i < 8u; i++, bits >>= 3) {
            float y = value[bits & 7u] + p1 * h1 + p2 * h2 + p3 * h3 + p4 * h4;
            h4 = h3;
            h3 = h2;
            h2 = h1;
            h1 = y;
            *x++ = y;
        }
    }
}

/* The next block, both sides; the loop's end leads back to its start. */
static void TILES_AUDIO_HOT(next_block)(tiles_piano_voice_t *v) {
    const tiles_piano_note_t *z = v->note;
    if (v->block == z->blocks) {
        v->block = z->loop;
        /* What the first pass decoded from: the loop repeats to the bit. The
         * samples themselves are the end's, for the reading between them. */
        float end[2][TILES_PIANO_PAST];
        for (uint32_t c = 0; c < 2u; c++) {
            memcpy(end[c], &v->x[c][TILES_PIANO_BLOCK], sizeof(end[c]));
            memcpy(&v->x[c][TILES_PIANO_BLOCK], v->back[c], sizeof(end[c]));
        }
        const uint8_t *d = v->data + v->block * 2u * BYTES;
        decode(d, z->predict, v->x[0]);
        decode(d + BYTES, z->predict, v->x[1]);
        memcpy(v->x[0], end[0], sizeof(end[0]));
        memcpy(v->x[1], end[1], sizeof(end[1]));
        v->block++;
        return;
    }
    if (v->block == z->loop && !v->looping) {
        v->looping = true;
        memcpy(v->back[0], &v->x[0][TILES_PIANO_BLOCK], sizeof(v->back[0]));
        memcpy(v->back[1], &v->x[1][TILES_PIANO_BLOCK], sizeof(v->back[1]));
    }
    const uint8_t *d = v->data + v->block * 2u * BYTES;
    decode(d, z->predict, v->x[0]);
    decode(d + BYTES, z->predict, v->x[1]);
    v->block++;
}

/* The filter for a brightness, octaves over 1 kHz: two poles, no peak. */
static void TILES_AUDIO_HOT(set_filter)(tiles_piano_voice_t *v, float oct) {
    float g = synth_tan_pi(1000.0f * octaves(oct) * (1.0f / SYNTH_RATE));
    v->oct = oct;
    v->a1 = 1.0f / (1.0f + g * (g + 2.0f));
    v->a2 = g * v->a1;
    v->a3 = g * v->a2;
}

/* The nearest key's recording: the loud one from `velocity` over the
 * sound's `wave` (1: never). */
TILES_AUDIO_COLD static const tiles_piano_note_t *pick(float note, bool loud) {
    uint32_t count;
    const tiles_piano_note_t *n = notes(&count), *best = n;
    for (uint32_t i = loud ? 0u : 1u; i < count; i += 2u) {
        best = __builtin_fabsf((float)n[i].key - note) < __builtin_fabsf((float)best->key - note) || i < 2u ? &n[i] : best;
    }
    return best;
}

TILES_AUDIO_COLD void tiles_piano_voice_start(tiles_piano_voice_t *v, const synth_patch_t *patch,
                                              const synth_input_t *in, bool legato) {
    const float loud_from = synth_clamp(patch->wave, 0.05f, 1.0f);
    const bool loud = in->velocity > loud_from;
    memset(v, 0, sizeof(*v));
    v->note = pick(in->note, loud);
    v->data = tiles_piano_set + v->note->at;
    v->pitch = in->note;
    v->pressure_s = in->pressure;
    v->slide_s = in->slide + in->macro;
    v->glide_coef = 1.0f;
    (void)legato;
    float at = loud ? (in->velocity - loud_from) / (1.0f - loud_from)
                    : synth_clamp((in->velocity - SOFT_VELOCITY) / __builtin_fmaxf(loud_from - SOFT_VELOCITY, 0.05f), -0.5f, 1.0f);
    float from = loud ? LOUD_FROM_OCT : SOFT_OCT;
    v->touch = from + (OPEN_OCT - from) * at + HIGH_OCT * __builtin_fmaxf(v->note->root - 72.0f, 0.0f);
    v->quick = v->note->quick;
    v->slow = 1.0f - v->note->quick;
    v->open = 1.0f;
    v->pos = (TILES_PIANO_PAST + TILES_PIANO_BLOCK) << 16;
    v->oct = -100.0f;
    synth_env_start(&v->amp, &patch->amp, true);
}

/* The dampers: a low string takes longer to stop, the top ones have none. */
TILES_AUDIO_COLD void tiles_piano_voice_release(tiles_piano_voice_t *v, float lift) {
    float key = v->note != NULL ? v->note->root : 60.0f;
    float slower = key >= UNDAMPED ? 7.0f : synth_clamp(1.0f + (60.0f - key) * (1.0f / 36.0f), 0.65f, 2.0f);
    synth_env_release_scaled(&v->amp, slower * synth_lift_tail(lift));
}

float tiles_piano_voice_level(const tiles_piano_voice_t *v) {
    return v->amp.value * (v->quick + v->slow);
}

void TILES_AUDIO_HOT(tiles_piano_voice_render)(tiles_piano_voice_t *v, const synth_patch_t *patch,
                                               const synth_input_t *in, float *l, float *r, uint32_t n) {
    const tiles_piano_note_t *z = v->note;
    if (z == NULL) {
        v->amp.stage = SYNTH_ENV_IDLE;
        return;
    }
    for (uint32_t base = 0; base < n; base += SYNTH_CTRL) {
        v->pressure_s += (in->pressure - v->pressure_s) * INPUT_SMOOTH;
        v->slide_s += (in->slide + in->macro - v->slide_s) * INPUT_SMOOTH;
        v->pitch += (in->note - v->pitch) * v->glide_coef;
        if (v->looping) { /* leaning in, the strings give up less */
            float dt = STEP_S * (1.0f - synth_clamp(patch->pressure_hold * v->pressure_s, 0.0f, 0.95f));
            v->quick -= v->quick * dt / z->tau_quick;
            v->slow -= v->slow * dt / z->tau_slow;
            v->open -= v->open * dt / z->tau_dark;
        }
        /* The strike's brightness and the string's own, one filter: the
         * darker of the two, softly. */
        float touch = v->touch + patch->pressure_oct * v->pressure_s + patch->slide_oct * v->slide_s;
        float oct = synth_clamp(touch, -1.5f, OPEN_OCT);
        if (v->looping) {
            float hz = z->dark_hz * 0.001f;
            float sum = octaves(-2.0f * oct) + (1.0f - v->open) / (hz * hz); /* 1 / kHz^2 */
            union {
                float f;
                int32_t i;
            } u = {sum}; /* -log2(sum) / 2, to 0.04 of an octave */
            oct = -0.5f * ((float)(u.i - 0x3F800000) * (1.0f / 8388608.0f));
        }
        if (__builtin_fabsf(oct - v->oct) > 0.01f) {
            set_filter(v, oct);
        }
        float env = synth_env_step(&v->amp) * (v->quick + v->slow);
        if (env < QUIET && v->looping) {
            v->amp.stage = SYNTH_ENV_IDLE;
        }
        float target = env * patch->level * z->gain * (1.0f + patch->pressure_level * v->pressure_s) *
                       (1.0f - patch->velocity_level + patch->velocity_level * in->velocity * in->velocity);
        float g = v->level, dg = (target - g) * (1.0f / (float)SYNTH_CTRL);
        v->level = target;
        float rate = synth_clamp(z->step * octaves((v->pitch - z->root) * (1.0f / 12.0f)), 0.01f, STEP_MAX);
        const uint32_t inc = (uint32_t)(rate * 65536.0f);
        uint32_t pos = v->pos;
        if (l == NULL) { /* unheard: it moves on */
            pos += inc * SYNTH_CTRL;
            while (pos >= (TILES_PIANO_PAST + TILES_PIANO_BLOCK - 2u) << 16) {
                next_block(v);
                pos -= TILES_PIANO_BLOCK << 16;
            }
            v->pos = pos;
            continue;
        }
        const float a1 = v->a1, a2 = v->a2, a3 = v->a3;
        float l1 = v->ic[0][0], l2 = v->ic[0][1], r1 = v->ic[1][0], r2 = v->ic[1][1];
        float *lo = l + base, *ro = r + base;
        for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
            while (pos >= (TILES_PIANO_PAST + TILES_PIANO_BLOCK - 2u) << 16) {
                next_block(v);
                pos -= TILES_PIANO_BLOCK << 16;
            }
            const uint32_t i = pos >> 16;
            const float f = (float)(int32_t)(pos & 0xFFFFu) * (1.0f / 65536.0f);
            pos += inc;
            /* Between the samples: a cubic through four (Catmull-Rom). */
            const float h = 0.5f * f, m = 1.0f - f, hm = h * m;
            const float w0 = -hm * m, w3 = -hm * f;
            const float w2 = f + w0 - 2.0f * w3, w1 = 1.0f - w0 - w2 - w3;
            const float *a = &v->x[0][i - 1u], *b = &v->x[1][i - 1u];
            float x = w0 * a[0] + w1 * a[1] + w2 * a[2] + w3 * a[3];
            float y = w0 * b[0] + w1 * b[1] + w2 * b[2] + w3 * b[3];
            float t3 = x - l2, t1 = a1 * l1 + a2 * t3, t2 = l2 + a2 * l1 + a3 * t3;
            l1 = 2.0f * t1 - l1;
            l2 = 2.0f * t2 - l2;
            lo[s] += t2 * g;
            t3 = y - r2;
            t1 = a1 * r1 + a2 * t3;
            t2 = r2 + a2 * r1 + a3 * t3;
            r1 = 2.0f * t1 - r1;
            r2 = 2.0f * t2 - r2;
            ro[s] += t2 * g;
            g += dg;
        }
        v->pos = pos;
        v->ic[0][0] = l1;
        v->ic[0][1] = l2;
        v->ic[1][0] = r1;
        v->ic[1][1] = r2;
    }
}
