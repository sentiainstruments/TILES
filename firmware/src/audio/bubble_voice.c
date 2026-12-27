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

/* synth_exp2(), one copy for the file: inlined a dozen times it is 1 KB of RAM. */
static float TILES_AUDIO_HOT(octaves)(float x) {
    return synth_exp2(x);
}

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

/* A sound with places to climb: the tilt picks higher ones, no glide out of key. */
static inline bool climbs(const tiles_bubble_params_t *b) {
    return b->reach > 0.0f;
}

/* The step the tempo is on (a sound's own finer than a 64th: a 64th). */
static inline int32_t step_now(const tiles_bubble_params_t *b, const tiles_bubble_world_t *w) {
    return (int32_t)floorf(w->at / __builtin_fmaxf(b->grid, 0.25f));
}

/* The next bubble's place, semitones above the note: up through the held
 * notes, or with one held up the key by `stride`. `height`: 0..1 of the way. */
TILES_AUDIO_COLD static float place(tiles_bubble_voice_t *v, const tiles_bubble_params_t *b,
                                    const tiles_bubble_world_t *w, uint8_t key, float *height) {
    uint16_t mask = w->held;
    uint32_t stride = 1u;
    if ((mask & (mask - 1u)) == 0u) { /* one note: the key's */
        mask = w->scale;
        stride = (uint32_t)synth_clamp(b->stride + 0.5f, 1.0f, 7.0f);
    }
    float tilt = synth_clamp(v->morph_s, 0.0f, 1.0f);
    int32_t top = (int32_t)(12.0f * (b->reach * (0.6f + 0.4f * v->pressure_s) + tilt) + 0.5f);
    int8_t at[32];
    uint32_t count = 0, k = 0;
    for (int32_t s = 0; s <= top && count < 32u; s++) {
        if (s == 0 || ((mask >> (((uint32_t)key + (uint32_t)s) % 12u)) & 1u) != 0u) {
            if (k++ % stride == 0u) {
                at[count++] = (int8_t)s;
            }
        }
    }
    uint32_t pick;
    if (frand(&v->rng) < __builtin_fabsf(b->climb)) {
        v->walk++;
        pick = v->walk % count;
        pick = b->climb < 0.0f ? count - 1u - pick : pick;
    } else {
        pick = (uint32_t)(frand(&v->rng) * (float)count);
        pick = pick >= count ? count - 1u : pick;
    }
    *height = count > 1u ? (float)pick / (float)(count - 1u) : 0.5f;
    return (float)at[pick] + 12.0f * b->from;
}

/* A new bubble of size `sz` (0..1), `up` semitones higher, its rise `rise`
 * octaves, in the place of the quietest; false while they are all loud.
 * `placed`: it lands on `up`, no stray; `pan`: 0..1, or < 0 anywhere. */
static bool TILES_AUDIO_HOT(spawn)(tiles_bubble_voice_t *v, const tiles_bubble_params_t *b, float sz, float up,
                                   float rise, float gain, bool placed, float pan) {
    tiles_bubble_t *q = &v->b[0];
    for (uint32_t i = 1; i < TILES_BUBBLES_MAX; i++) {
        q = v->b[i].amp < q->amp ? &v->b[i] : q;
    }
    if (q->amp > GIVES_WAY) {
        return false;
    }
    sz = synth_clamp(sz, 0.0f, 1.0f);
    float semis = 0.0f;
    if (!placed) {
        semis = (0.5f - sz) * 24.0f * b->size_spread + b->pitch_spread * (2.0f * frand(&v->rng) - 1.0f);
        if (frand(&v->rng) < b->scale_lock) {
            semis = snap(semis);
        }
    }
    semis += up + v->shift;
    float life = synth_clamp(b->decay_ms, 5.0f, 5000.0f) * 0.001f * (0.4f + 1.2f * sz) * SYNTH_RATE;
    q->phase = 0.0f;
    q->inc = synth_clamp(F_NOTE0 * octaves((v->pitch + semis) * (1.0f / 12.0f)), 0.0f, 0.45f);
    q->k = octaves(rise * (1.0f - b->settle) / life);
    q->dip = b->settle > 0.0f ? rise * b->settle : 0.0f;
    q->dip_k = 0.0f;
    if (b->settle > 0.0f) { /* a big one takes longer */
        q->dip_k = octaves(-STEP_MS * 3.0f / synth_clamp(b->settle_ms * (0.5f + sz), 1.0f, 500.0f));
    }
    q->amp = gain * BUBBLE_GAIN;
    q->decay = octaves(-9.966f / life); /* -60 dB over its life */
    pan = pan < 0.0f ? frand(&v->rng) : pan;
    pan = 0.5f + 0.5f * b->spread * (2.0f * pan - 1.0f);
    q->gl = sqrtf(1.0f - pan);
    q->gr = sqrtf(pan);
    /* In over its first wave (0.3 to 3.3 ms): a sine at full from the start ticks. */
    q->in = 0.0f;
    q->in_step = synth_clamp((float)SYNTH_CTRL * q->inc, 0.1f, 1.0f);
    q->mod = 0.0f;
    q->shine = 0.0f;
    if (b->shine > 0.0f) {
        /* Struck hard, leaned on or tilted it shines more; the highest less, or they fold back. */
        float s = b->shine * (0.35f + 0.9f * v->bright + 0.5f * v->pressure_s +
                              0.6f * synth_clamp(v->morph_s, 0.0f, 1.0f));
        s *= synth_clamp((0.42f - q->inc * (1.0f + b->ratio)) / (q->inc * b->ratio * 2.0f + 0.02f), 0.0f, 1.0f);
        q->shine = s;
        q->rest = s * b->shine_rest;
        q->shine_k = octaves(-9.966f / (life * synth_clamp(b->shine_life, 0.02f, 1.0f)));
    }
    return true;
}

TILES_AUDIO_COLD void tiles_bubble_voice_start(tiles_bubble_voice_t *v, const synth_patch_t *patch,
                                               const synth_input_t *in, uint32_t seed, bool legato) {
    const tiles_bubble_params_t *b = patch->bubble;
    if (!legato) {
        memset(v, 0, sizeof(*v));
        v->rng = seed | 1u;
        v->pitch = in->note;
        v->pressure_s = in->pressure;
        v->morph_s = synth_clamp(in->macro + in->slide, -1.0f, 1.5f);
        v->shift = b != NULL && climbs(b) ? 0.0f : SHIFT_SEMIS * v->morph_s;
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
    v->bright = in->velocity * in->velocity;
    uint32_t burst = (uint32_t)(1.0f + (synth_clamp(b->burst, 1.0f, (float)TILES_BUBBLES_MAX) - 1.0f) * in->velocity);
    for (uint32_t i = 0; i < burst; i++) {
        float one = sz + b->size_spread * 0.5f * (2.0f * frand(&v->rng) - 1.0f);
        if (climbs(b)) { /* the note in the middle, the others an octave over it */
            spawn(v, b, one, i == 0u ? 0.0f : 12.0f, rise, i == 0u ? 1.0f : 0.35f, true, i == 0u ? 0.5f : -1.0f);
        } else {
            spawn(v, b, one, 0.0f, rise, i == 0u ? 1.0f : 0.6f, false, -1.0f);
        }
    }
    /* A hard one splashes: small bubbles an octave and more up. */
    uint32_t splash = (uint32_t)(2.5f * in->velocity * in->velocity);
    for (uint32_t i = 0; i < splash && !climbs(b); i++) {
        spawn(v, b, 0.0f, i == 0u ? 12.0f : 19.0f, rise, 0.5f * in->velocity, false, -1.0f);
    }
    v->until_next = SYNTH_RATE * (0.5f + frand(&v->rng));
    v->born = 0.0f; /* here too: a legato note strikes again */
    v->wait = -1.0f;
    v->at_step = INT32_MIN;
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

static float stream_size(tiles_bubble_voice_t *v, const tiles_bubble_params_t *b) {
    return b->size - 0.3f * v->morph_s + b->size_spread * (2.0f * frand(&v->rng) - 1.0f);
}

/* A bubble of the stream, `gain` its strength. */
TILES_AUDIO_COLD static bool stream(tiles_bubble_voice_t *v, const tiles_bubble_params_t *b,
                                    const tiles_bubble_world_t *w, uint8_t key, float sz, float gain) {
    if (w == NULL || !climbs(b)) {
        return spawn(v, b, sz, 0.0f, b->rise, gain, false, -1.0f);
    }
    float height, up = place(v, b, w, key, &height);
    /* Higher ones smaller and softer; side to side as they climb. */
    float pan = (v->walk & 1u) != 0u ? 0.5f + 0.5f * height : 0.5f - 0.5f * height;
    return spawn(v, b, sz - 0.25f * height, up, b->rise, gain * (1.0f - 0.35f * height), true, pan);
}

/* A new step of the grid: its bubble, when its turn comes (`hits` spread
 * evenly over 16 steps, each held note's pattern behind the one below it). */
TILES_AUDIO_COLD static void on_step(tiles_bubble_voice_t *v, const tiles_bubble_params_t *b,
                                     const tiles_bubble_world_t *w, uint8_t key, int32_t step) {
    bool first = v->at_step == INT32_MIN;
    v->at_step = step;
    if (first || v->born * w->step < 0.4f * b->grid) { /* the strike was this step's */
        return;
    }
    uint32_t below = 0;
    for (uint32_t i = 0; i < key; i++) {
        below += (w->low[i >> 3] >> (i & 7u)) & 1u;
    }
    uint32_t hits = (uint32_t)synth_clamp(b->hits + b->hits_pressure * v->pressure_s + 0.5f, 0.0f, 16.0f);
    uint32_t at = ((uint32_t)step - (uint32_t)(b->weave * (float)below + 0.5f)) & 15u;
    if ((at * hits) % 16u >= hits) {
        return;
    }
    bool beat = (((uint32_t)step * (uint32_t)(b->grid + 0.5f)) & 3u) == 0u;
    v->wait = b->loose_ms * 0.001f * SYNTH_RATE * frand(&v->rng);
    v->wait_gain = (beat ? 0.85f : 0.55f) + 0.15f * frand(&v->rng);
}

void TILES_AUDIO_HOT(tiles_bubble_voice_render)(tiles_bubble_voice_t *v, const synth_patch_t *patch,
                                                const tiles_bubble_world_t *world, uint8_t key, const synth_input_t *in,
                                                float *l, float *r, uint32_t n) {
    const tiles_bubble_params_t *b = patch->bubble;
    if (b == NULL) {
        v->amp.stage = SYNTH_ENV_IDLE;
        return;
    }
    for (uint32_t base = 0; base < n; base += SYNTH_CTRL) {
        /* Glass has its shine instead. */
        const float bite = b->shine > 0.0f ? 0.0f : synth_clamp(b->tone + v->bright + 0.3f * v->morph_s, 0.0f, 1.0f);
        const float tone = bite * 0.33f;
        v->bright *= STRIKE_FADE;
        v->pressure_s += (in->pressure - v->pressure_s) * INPUT_SMOOTH;
        v->morph_s += (synth_clamp(in->macro + in->slide, -1.0f, 1.5f) - v->morph_s) * INPUT_SMOOTH;
        /* The bubbles sounding glide with the tilt. */
        float shift = climbs(b) ? 0.0f : SHIFT_SEMIS * v->morph_s;
        if (__builtin_fabsf(shift - v->shift) > 0.01f) {
            float ratio = octaves((shift - v->shift) * (1.0f / 12.0f));
            for (uint32_t k = 0; k < TILES_BUBBLES_MAX; k++) {
                v->b[k].inc = synth_clamp(v->b[k].inc * ratio, 0.0f, 0.45f);
            }
            v->shift = shift;
        }
        float was = v->pitch;
        v->pitch += (in->note - v->pitch) * v->glide_coef;
        float bent = 1.0f; /* bubbles that ring on their note follow its bend */
        if (b->settle > 0.0f && __builtin_fabsf(v->pitch - was) > 1e-5f) {
            bent = octaves((v->pitch - was) * (1.0f / 12.0f));
        }
        float env = synth_env_step(&v->amp);
        float target = env * patch->level * (1.0f + patch->pressure_level * v->pressure_s) *
                       (1.0f - patch->velocity_level + patch->velocity_level * in->velocity * in->velocity);
        /* The stream: more bubbles with pressure, while the note is held;
         * the count runs at the rate of the moment. */
        if (v->amp.stage != SYNTH_ENV_RELEASE) {
            if (b->grid > 0.0f && world != NULL) {
                int32_t now = step_now(b, world);
                if (now != v->at_step) {
                    on_step(v, b, world, key, now);
                }
                if (v->wait >= 0.0f) {
                    v->wait -= (float)SYNTH_CTRL;
                    if (v->wait < 0.0f) {
                        stream(v, b, world, key, stream_size(v, b), v->wait_gain);
                    }
                }
            } else {
                float rate = b->rate + b->rate_pressure * v->pressure_s;
                v->until_next -= (float)SYNTH_CTRL * (rate > 0.0f ? rate : 0.0f);
                if (v->until_next <= 0.0f) {
                    /* A dense stream grows denser more than louder: the overlap's
                     * fourth root (its sum grows as the square root). */
                    float overlap = rate * b->decay_ms * 0.001f;
                    float thin = overlap > 1.0f ? 1.0f / sqrtf(sqrtf(overlap)) : 1.0f;
                    float sz = stream_size(v, b);
                    bool room = stream(v, b, world, key, sz, (0.5f + 0.5f * frand(&v->rng)) * thin);
                    v->until_next = room ? SYNTH_RATE * (0.5f + frand(&v->rng)) : 0.0f;
                }
            }
        }
        v->born += (float)SYNTH_CTRL;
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
            q->inc = synth_clamp(q->inc * bent, 0.0f, 0.45f);
            float ph = q->phase, inc = q->inc, a = q->amp;
            /* Up onto its note: the pitch under it this step and the next. */
            float under = 1.0f, under_step = 0.0f;
            if (q->dip > 0.002f) {
                under = octaves(-q->dip);
                q->dip *= q->dip_k;
                under_step = (octaves(-q->dip) - under) * (1.0f / (float)SYNTH_CTRL);
            }
            if (l == NULL) {
                bool shines = q->shine > 0.0004f && inc * b->ratio < 0.7f;
                for (uint32_t s = 0; s < SYNTH_CTRL; s++) { /* unheard: it moves on */
                    ph += inc * under;
                    q->mod += shines ? inc * under * b->ratio : 0.0f;
                    under += under_step;
                    inc = inc * q->k < 0.45f ? inc * q->k : inc;
                    q->shine = shines ? q->rest + (q->shine - q->rest) * q->shine_k : q->shine;
                    a *= q->decay;
                }
                ph -= (float)(int32_t)ph;
                q->mod -= (float)(int32_t)q->mod;
            } else if (q->shine > 0.0004f && inc * b->ratio < 0.7f) {
                float mod = q->mod, sh = q->shine;
                const float rest = q->rest, ratio = b->ratio;
                for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
                    float x = synth_sin_turns(ph + sh * synth_sin_turns(mod)) * a * g;
                    l[base + s] += x * q->gl;
                    r[base + s] += x * q->gr;
                    float now = inc * under;
                    ph += now;
                    ph -= ph >= 1.0f ? 1.0f : 0.0f;
                    mod += now * ratio;
                    mod -= mod >= 1.0f ? 1.0f : 0.0f;
                    under += under_step;
                    inc = inc * q->k < 0.45f ? inc * q->k : inc;
                    sh = rest + (sh - rest) * q->shine_k;
                    a *= q->decay;
                    g += step;
                }
                q->mod = mod;
                q->shine = sh;
            } else {
                for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
                    float x = synth_sin_turns(ph);
                    x = (x - tone * x * x * x) * a * g;
                    l[base + s] += x * q->gl;
                    r[base + s] += x * q->gr;
                    ph += inc * under;
                    ph -= ph >= 1.0f ? 1.0f : 0.0f;
                    under += under_step;
                    inc = inc * q->k < 0.45f ? inc * q->k : inc;
                    a *= q->decay;
                    g += step;
                }
            }
            q->phase = ph;
            q->inc = inc;
            q->amp = a;
        }
    }
}
