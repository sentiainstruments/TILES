#include "bubble_voice.h"

#include "audio_hot.h"

#include <math.h>
#include <string.h>

#define F_NOTE0 (440.0f * 0.018581361f / SYNTH_RATE) /* MIDI note 0, cycles a sample */
#define STEP_MS ((float)SYNTH_CTRL * 1000.0f / SYNTH_RATE)
#define INPUT_SMOOTH 0.2256f /* as the wavetable voice's: ~8 ms */
#define BUBBLE_GAIN 0.8f     /* a bubble at full: several together stay under the knee */
#define QUIET 0.0005f        /* a bubble this quiet is over (-66 dB) */
#define GIVES_WAY 0.02f      /* a new one waits until the quietest is this low: cut louder, it clicks */
#define SHIFT_SEMIS 7.0f     /* full tilt: a fifth higher */
#define STRIKE_FADE 0.95f    /* a hard strike's brightness, a control step: ~100 ms */

static inline float swell(float x) {
    return x * x * (3.0f - 2.0f * x);
}

static float frand(uint32_t *rng) {
    return (float)(synth_rand(rng) >> 8) * (1.0f / 16777216.0f);
}

/* Octaves and fifths around the note: where a stray bubble lands. */
static float snap(float semis) {
    static const float k_places[5] = {-12.0f, -5.0f, 0.0f, 7.0f, 12.0f};
    float best = k_places[0];
    for (uint32_t i = 1; i < 5u; i++) {
        best = __builtin_fabsf(k_places[i] - semis) < __builtin_fabsf(best - semis) ? k_places[i] : best;
    }
    return best;
}

/* A new bubble of size `sz` (0..1), `up` semitones higher, its rise `rise`
 * octaves, in the place of the quietest; false while they are all loud. */
static bool TILES_AUDIO_HOT(spawn)(tiles_bubble_voice_t *v, const tiles_bubble_params_t *b, float sz, float up,
                                   float rise, float gain) {
    tiles_bubble_t *q = &v->b[0];
    for (uint32_t i = 1; i < TILES_BUBBLES_MAX; i++) {
        q = v->b[i].amp < q->amp ? &v->b[i] : q;
    }
    if (q->amp > GIVES_WAY) {
        return false;
    }
    sz = synth_clamp(sz, 0.0f, 1.0f);
    float semis = (0.5f - sz) * 24.0f * b->size_spread + b->pitch_spread * (2.0f * frand(&v->rng) - 1.0f);
    if (frand(&v->rng) < b->scale_lock) {
        semis = snap(semis);
    }
    semis += up + v->shift;
    float life = synth_clamp(b->decay_ms, 5.0f, 5000.0f) * 0.001f * (0.4f + 1.2f * sz) * SYNTH_RATE;
    q->phase = 0.0f;
    q->inc = synth_clamp(F_NOTE0 * synth_exp2((v->pitch + semis) * (1.0f / 12.0f)), 0.0f, 0.45f);
    q->k = synth_exp2(rise / life);
    q->amp = gain * BUBBLE_GAIN;
    q->decay = synth_exp2(-9.966f / life); /* -60 dB over its life */
    float pan = 0.5f + 0.5f * b->spread * (2.0f * frand(&v->rng) - 1.0f);
    q->gl = sqrtf(1.0f - pan);
    q->gr = sqrtf(pan);
    /* In over its first wave (0.3 to 3.3 ms): a sine at full from the start ticks. */
    q->in = 0.0f;
    q->in_step = synth_clamp((float)SYNTH_CTRL * q->inc, 0.1f, 1.0f);
    return true;
}

void TILES_AUDIO_HOT(tiles_bubble_voice_start)(tiles_bubble_voice_t *v, const synth_patch_t *patch,
                                               const synth_input_t *in, uint32_t seed, bool legato) {
    const tiles_bubble_params_t *b = patch->bubble;
    if (!legato) {
        memset(v, 0, sizeof(*v));
        v->rng = seed | 1u;
        v->pitch = in->note;
        v->pressure_s = in->pressure;
        v->morph_s = synth_clamp(in->macro + in->slide, -1.0f, 1.5f);
        v->shift = SHIFT_SEMIS * v->morph_s;
    }
    v->glide_coef = legato && patch->glide_ms > 0.0f ? 1.0f - expf(-STEP_MS / patch->glide_ms) : 1.0f;
    synth_env_start(&v->amp, &patch->amp, !legato);
    if (b == NULL) {
        return;
    }
    /* The strike's bubbles: a hard one more of them, rising faster, its
     * first moments brighter. */
    float sz = b->size + b->size_velocity * (in->velocity - 0.5f) - 0.3f * v->morph_s;
    float rise = b->rise * (0.5f + in->velocity);
    uint32_t burst = (uint32_t)(1.0f + (synth_clamp(b->burst, 1.0f, (float)TILES_BUBBLES_MAX) - 1.0f) * in->velocity);
    for (uint32_t i = 0; i < burst; i++) {
        spawn(v, b, sz + b->size_spread * 0.5f * (2.0f * frand(&v->rng) - 1.0f), 0.0f, rise, i == 0u ? 1.0f : 0.6f);
    }
    /* A hard one splashes: small bubbles an octave and more up. */
    uint32_t splash = (uint32_t)(2.5f * in->velocity * in->velocity);
    for (uint32_t i = 0; i < splash; i++) {
        spawn(v, b, 0.0f, i == 0u ? 12.0f : 19.0f, rise, 0.5f * in->velocity);
    }
    v->bright = in->velocity * in->velocity;
    v->until_next = SYNTH_RATE * (0.5f + frand(&v->rng));
}

TILES_AUDIO_COLD void tiles_bubble_voice_release(tiles_bubble_voice_t *v, float lift) {
    synth_env_release_scaled(&v->amp, synth_lift_tail(lift));
}

bool tiles_bubble_voice_active(const tiles_bubble_voice_t *v) {
    return v->amp.stage != SYNTH_ENV_IDLE;
}

float tiles_bubble_voice_level(const tiles_bubble_voice_t *v) {
    return v->amp.value;
}

void TILES_AUDIO_HOT(tiles_bubble_voice_render)(tiles_bubble_voice_t *v, const synth_patch_t *patch,
                                                const synth_input_t *in, float *l, float *r, uint32_t n) {
    const tiles_bubble_params_t *b = patch->bubble;
    if (b == NULL) {
        v->amp.stage = SYNTH_ENV_IDLE;
        return;
    }
    for (uint32_t base = 0; base < n; base += SYNTH_CTRL) {
        const float tone = synth_clamp(b->tone + v->bright + 0.3f * v->morph_s, 0.0f, 1.0f) * 0.33f;
        v->bright *= STRIKE_FADE;
        v->pressure_s += (in->pressure - v->pressure_s) * INPUT_SMOOTH;
        v->morph_s += (synth_clamp(in->macro + in->slide, -1.0f, 1.5f) - v->morph_s) * INPUT_SMOOTH;
        /* The bubbles sounding glide with the tilt. */
        float shift = SHIFT_SEMIS * v->morph_s;
        if (__builtin_fabsf(shift - v->shift) > 0.01f) {
            float ratio = synth_exp2((shift - v->shift) * (1.0f / 12.0f));
            for (uint32_t k = 0; k < TILES_BUBBLES_MAX; k++) {
                v->b[k].inc = synth_clamp(v->b[k].inc * ratio, 0.0f, 0.45f);
            }
            v->shift = shift;
        }
        v->pitch += (in->note - v->pitch) * v->glide_coef;
        float env = synth_env_step(&v->amp);
        float target = env * patch->level * (1.0f + patch->pressure_level * v->pressure_s) *
                       (1.0f - patch->velocity_level + patch->velocity_level * in->velocity * in->velocity);
        /* The stream: more bubbles with pressure, while the note is held;
         * the count runs at the rate of the moment. */
        if (v->amp.stage != SYNTH_ENV_RELEASE) {
            float rate = b->rate + b->rate_pressure * v->pressure_s;
            v->until_next -= (float)SYNTH_CTRL * (rate > 0.0f ? rate : 0.0f);
            if (v->until_next <= 0.0f) {
                /* A dense stream grows denser more than louder: the overlap's
                 * fourth root (its sum grows as the square root). */
                float overlap = rate * b->decay_ms * 0.001f;
                float thin = overlap > 1.0f ? 1.0f / sqrtf(sqrtf(overlap)) : 1.0f;
                float sz = b->size - 0.3f * v->morph_s + b->size_spread * (2.0f * frand(&v->rng) - 1.0f);
                bool room = spawn(v, b, sz, 0.0f, b->rise, (0.5f + 0.5f * frand(&v->rng)) * thin);
                v->until_next = room ? SYNTH_RATE * (0.5f + frand(&v->rng)) : 0.0f;
            }
        }
        const float lvl = v->level;
        v->level = target;
        for (uint32_t k = 0; k < TILES_BUBBLES_MAX; k++) {
            tiles_bubble_t *q = &v->b[k];
            if (q->amp < QUIET) {
                q->amp = 0.0f;
                continue;
            }
            float g = lvl * swell(q->in);
            q->in = synth_clamp(q->in + q->in_step, 0.0f, 1.0f);
            float step = (target * swell(q->in) - g) * (1.0f / (float)SYNTH_CTRL);
            float ph = q->phase, inc = q->inc, a = q->amp;
            for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
                float x = synth_sin_turns(ph);
                x = (x - tone * x * x * x) * a * g;
                l[base + s] += x * q->gl;
                r[base + s] += x * q->gr;
                ph += inc;
                ph -= ph >= 1.0f ? 1.0f : 0.0f;
                inc = inc * q->k < 0.45f ? inc * q->k : inc;
                a *= q->decay;
                g += step;
            }
            q->phase = ph;
            q->inc = inc;
            q->amp = a;
        }
    }
}
