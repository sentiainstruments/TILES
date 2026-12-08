#include "bowed_voice.h"

#include "audio_engine.h"
#include "audio_hot.h"

#include <math.h>
#include <string.h>

#define RATE ((float)TILES_AUDIO_RATE_HZ)
#define TOP_HZ (0.4f * RATE) /* modes stop below this */
#define SILENT 1e-5f         /* the smoothed output a lifted bow's string ends at */
#define RETUNE_SEMIS 0.005f  /* a pitch move that sets the modes again (half a cent: vibrato retunes every few blocks) */
#define OUT_NORM 0.2f        /* the bridge to full scale: a string at full pressure peaks near 0.5 (by render) */
#define PULSE_NORM 0.5f
#define BOW_SCALE 0.2f       /* the bow's top speed in the modes' units (first guess) */
#ifndef BOW_GRIP
#define BOW_GRIP 1.3f        /* the static friction's limit over kappa x the bow's speed at full weight (by render: 0.4 airy, 2.6 pressed flat, 6 crunch) */
#endif
#define SLIDE_DROP 0.4f      /* sliding friction over static, at a fast slip */
#define SLIDE_V0 0.15f       /* the slip speed where it has fallen halfway, over the top speed */
#define ROSIN 0.6f           /* the grip's noise while slipping, over the limit, at noise 1 (by render) */
#define BITE 1.5f            /* a hard note starts this much heavier (x velocity squared): the bow's bite */
#define BITE_S 0.05f         /* and settles to its weight over this long */
#define VIB_FADE_S 0.35f     /* the vibrato grows in over this, after the sound's LFO delay */

static const tiles_bowed_params_t *params_of(const synth_patch_t *p) {
    return p->bowed;
}

/* Mode k's frequency over the lowest's (k from 0). */
static float ratio_of(const tiles_bowed_params_t *b, uint32_t k) {
    float n = (float)(k + 1u);
    switch (b->material) {
    case TILES_BOWED_BAR: /* a free bar: ((n + 1/2) / 1.5)^2 */
        return (n + 0.5f) * (n + 0.5f) * (1.0f / 2.25f);
    case TILES_BOWED_GLASS: { /* a glass or bowl's rim: m (m^2 - 1) / sqrt(m^2 + 1), m = n + 1 */
        float m = n + 1.0f, f = m * (m * m - 1.0f) / sqrtf(m * m + 1.0f);
        return f * (1.0f / 2.6832816f);
    }
    default: /* a stiff string */
        return n * sqrtf((1.0f + b->stiffness * n * n) / (1.0f + b->stiffness));
    }
}

/* Every mode's turn and decay for the pitch: the lowest's from the
 * library's sine and cosine (the fast ones are too coarse at low notes),
 * a string's next ones by rotating on (a stiff string's stretch by the fast
 * sine: a small angle), a bar's and a glass's each its own. */
static void TILES_AUDIO_HOT(retune)(tiles_bowed_voice_t *v, const tiles_bowed_params_t *b, float semis) {
    float f0 = 440.0f * synth_exp2((semis - 69.0f) * (1.0f / 12.0f));
    float w0 = 6.2831853f * f0 / RATE;
    float c1 = cosf(w0), s1 = sinf(w0);
    float er = 1.0f, ei = 0.0f; /* e^{i k w0} */
    float decay = b->decay_s > 0.05f ? b->decay_s : 0.05f, tilt = 1.0f - b->brightness;
    uint32_t modes = 0, most = b->modes >= 1u && b->modes <= TILES_BOWED_MODES ? b->modes : TILES_BOWED_MODES;
    for (uint32_t k = 0; k < most; k++) {
        float ratio = ratio_of(b, k);
        if (ratio * f0 > TOP_HZ) {
            break;
        }
        float t = er * c1 - ei * s1;
        ei = er * s1 + ei * c1;
        er = t;
        float pr = er, pi = ei;
        float extra = ratio - (float)(k + 1u); /* turns of w0 past the harmonic */
        if (b->material != TILES_BOWED_STRING) {
            pr = cosf(w0 * ratio);
            pi = sinf(w0 * ratio);
        } else if (extra != 0.0f) {
            float a = w0 * extra * (1.0f / 6.2831853f), sr = synth_sin_turns(a + 0.25f), si = synth_sin_turns(a);
            pr = er * sr - ei * si;
            pi = er * si + ei * sr;
        }
        /* Higher modes ring shorter as the brightness falls. */
        float t60 = decay / (1.0f + tilt * 0.6f * (ratio - 1.0f));
        float r = synth_exp2(-6.9077553f * 1.4426950f / (t60 * RATE));
        v->cr[k] = r * pr;
        v->ci[k] = r * pi;
        modes++;
    }
    for (uint32_t k = modes; k < v->modes; k++) {
        v->zr[k] = v->zi[k] = 0.0f;
    }
    v->modes = (uint8_t)modes;
    v->semis = semis;
}

/* Where the bow touches: its mode shapes, how much a push there moves the
 * string under it (kappa: the push that moves it by one), and how much it
 * moves the bridge. */
static void TILES_AUDIO_HOT(place_bow)(tiles_bowed_voice_t *v, const tiles_bowed_params_t *b) {
    float x = synth_clamp(b->position + b->position_slide * v->slide_s + b->position_pressure * v->pressure_s, 0.03f, 0.5f);
    v->reach = b->position / x; /* a real bow needs more weight nearer the bridge to keep the string sticking */
    v->phi1 = synth_sin_turns(0.5f * x);
    v->c2 = 2.0f * synth_sin_turns(0.5f * x + 0.25f);
    float prev = 0.0f, phi = v->phi1, sum = 0.0f;
    v->sum_phi = 0.0f;
    for (uint32_t k = 0; k < v->modes; k++) {
        sum += phi * phi;
        v->sum_phi += phi;
        float next = v->c2 * phi - prev;
        prev = phi;
        phi = next;
    }
    v->kappa = sum > 1e-4f ? 1.0f / sum : 0.0f;
}

static float approach(float ms) {
    return ms > 0.1f ? 1.0f - synth_exp2(-1.4426950f * 1000.0f / (ms * RATE)) : 1.0f;
}

void tiles_bowed_voice_start(tiles_bowed_voice_t *v, const synth_patch_t *patch, const synth_input_t *in,
                             uint32_t seed, bool legato) {
    const tiles_bowed_params_t *b = params_of(patch);
    if (b == NULL) {
        v->sounding = false;
        return;
    }
    bool keep = legato && v->sounding && v->patch == patch;
    if (!keep) {
        memset(v, 0, sizeof(*v));
        v->rng = seed | 1u;
        v->pitch = in->note;
        v->pressure_s = in->pressure;
        v->slide_s = in->slide;
    }
    v->patch = patch;
    v->sounding = true;
    v->released = false;
    v->bowing = true;
    v->glide_coef = patch->glide_ms > 0.0f ? approach(patch->glide_ms) : 1.0f;
    v->k_on = approach(b->attack_ms);
    v->k_off = approach(b->release_ms);
    float velocity = 1.0f - patch->velocity_level + patch->velocity_level * in->velocity * in->velocity;
    v->gain = patch->level * velocity;
    if (!keep) {
        float weight = synth_clamp(b->force + b->force_pressure * in->pressure, 0.0f, 1.0f);
        v->force = weight * (1.0f + BITE * in->velocity * in->velocity);
        retune(v, b, v->pitch);
    }
    place_bow(v, b);
}

void tiles_bowed_voice_release(tiles_bowed_voice_t *v) {
    v->released = true;
}

void tiles_bowed_voice_kill(tiles_bowed_voice_t *v) {
    v->sounding = false;
}

/* The bow's push on the string for a sample: what keeps the string moving
 * with the bow (sticking) while that stays under the static friction's
 * limit; past it the string slips, dragged by the sliding friction, which
 * falls as the slip speeds up. */
static inline float friction(float dv, float kappa, float limit, float v0) {
    float stick = kappa * dv, a = __builtin_fabsf(dv);
    if (__builtin_fabsf(stick) <= limit) {
        return stick;
    }
    float slide = limit * (SLIDE_DROP + (1.0f - SLIDE_DROP) * v0 / (v0 + a));
    return __builtin_copysignf(slide, dv);
}

void TILES_AUDIO_HOT(tiles_bowed_voice_render)(tiles_bowed_voice_t *v, const synth_input_t *in, float *l, float *r,
                                                 uint32_t n) {
    const tiles_bowed_params_t *b = v->patch != NULL ? params_of(v->patch) : NULL;
    if (!v->sounding || b == NULL) {
        v->sounding = false;
        return;
    }
    /* Control, once a block. */
    float pressure = v->pressure_s + 0.3f * (in->pressure - v->pressure_s);
    float slide = v->slide_s + 0.3f * (in->slide - v->slide_s);
    bool moved = __builtin_fabsf(slide - v->slide_s) > 1e-4f ||
                 (b->position_pressure != 0.0f && __builtin_fabsf(pressure - v->pressure_s) > 1e-4f);
    v->pressure_s = pressure;
    v->slide_s = slide;
    v->pitch += v->glide_coef * (in->note - v->pitch);
    /* The sound's vibrato (vibrato_cents at its LFO's rate), growing in
     * after its delay, as a player's does on a held note. */
    const synth_patch_t *pp = v->patch;
    float semis = v->pitch, dt = (float)n / RATE;
    if (pp->vibrato_cents != 0.0f) {
        float rate = pp->lfo.synced ? 5.5f : synth_clamp(pp->lfo.rate, 0.1f, 12.0f);
        float grown = synth_clamp((v->age - pp->lfo.delay_ms * 0.001f) * (1.0f / VIB_FADE_S), 0.0f, 1.0f);
        v->vib_phase += rate * dt;
        v->vib_phase -= v->vib_phase >= 1.0f ? 1.0f : 0.0f;
        semis += pp->vibrato_cents * 0.01f * grown * synth_sin_turns(v->vib_phase);
    }
    v->age += dt;
    if (__builtin_fabsf(semis - v->semis) > RETUNE_SEMIS) {
        retune(v, b, semis);
        moved = true;
    }
    if (moved) {
        place_bow(v, b);
    }
    float p = v->pressure_s;
    v->bow_to = v->released ? 0.0f : synth_clamp(b->speed * (0.35f + 0.65f * in->velocity) + b->speed_pressure * p, 0.0f, 1.0f);
    float weight = synth_clamp(b->force + b->force_pressure * p, 0.0f, 1.0f);
    v->force += (1.0f - synth_exp2(-1.4426950f * dt / BITE_S)) * (weight - v->force);
    float k_bow = v->released ? v->k_off : v->k_on;
    /* The grip follows the bow's speed, so the weight over the speed (the
     * timbre) stays put as the bow speeds up. */
    float limit = BOW_GRIP * v->force * v->reach * v->kappa * v->bow * BOW_SCALE, v0 = SLIDE_V0 * BOW_SCALE;
    if (v->released && v->bow < 0.03f) {
        v->bowing = false; /* nearly stopped, lifted: the string rings on its own */
    }
    float rosin = b->noise * ROSIN * limit, jitter = b->noise * 0.2f;
    float pulse = b->pulse * PULSE_NORM * (1.0f + b->pulse_pressure * v->pressure_s + b->pulse_slide * v->slide_s);
    /* The tone: the sound's cutoff, opened by pressure and slide (its
     * pressure_oct and slide_oct), as every engine brightens (0: open). */
    float tone_g = 1.0f;
    if (pp->cutoff_hz > 0.0f) {
        float hz = pp->cutoff_hz * synth_exp2(pp->pressure_oct * v->pressure_s + pp->slide_oct * v->slide_s);
        hz = synth_clamp(hz, 20.0f, 0.45f * RATE);
        tone_g = 1.0f - synth_exp2(-6.2831853f * 1.4426950f * hz / RATE);
    }
    float gain = v->gain * OUT_NORM;
    uint32_t modes = v->modes;
    float energy = v->energy;
    for (uint32_t i = 0; i < n; i++) {
        v->bow += k_bow * (v->bow_to - v->bow);
        /* Every mode takes the last push at its shape under the bow, turns
         * and decays, and adds to the string's speed there (free of this
         * sample's push) and at the bridge. */
        float push = v->push, prev = 0.0f, phi = v->phi1, vfree = 0.0f, bridge = 0.0f;
        for (uint32_t k = 0; k < modes; k++) {
            float r0 = v->zr[k] + phi * push;
            float zr = v->cr[k] * r0 - v->ci[k] * v->zi[k];
            float zi = v->ci[k] * r0 + v->cr[k] * v->zi[k];
            v->zr[k] = zr;
            v->zi[k] = zi;
            vfree += phi * zr;
            bridge += zr;
            float next = v->c2 * phi - prev;
            prev = phi;
            phi = next;
        }
        float f = 0.0f;
        if (v->bowing) {
            float dv = v->bow * BOW_SCALE * (1.0f + jitter * synth_rand_bipolar(&v->rng)) - vfree; /* the hair's unevenness: starts a still string */
            f = friction(dv, v->kappa, limit, v0);
            if (__builtin_fabsf(v->kappa * dv) > limit) {
                f += rosin * synth_rand_bipolar(&v->rng); /* the rosin rasps only while the string slips */
            }
        }
        v->push = f;
        bridge += f * v->sum_phi; /* this sample's push, in each mode from the next sample on */
        /* The bow's pulse, without the steady drag (a DC blocker). */
        float hp = f - v->hp_x + 0.995f * v->hp_y;
        v->hp_x = f;
        v->hp_y = hp;
        float out = bridge + pulse * hp * 40.0f;
        v->tone[0] += tone_g * (out - v->tone[0]);
        v->tone[1] += tone_g * (v->tone[0] - v->tone[1]);
        out = v->tone[1] * gain;
        l[i] += out;
        r[i] += out;
        energy += 0.0005f * (__builtin_fabsf(out) - energy);
    }
    v->energy = energy;
    if (v->released) {
        /* Let go: it rings on, dying away over four release times (a hand
         * damping it), so no note rings for ever. */
        float t60 = 4.0f * (b->release_ms > 10.0f ? b->release_ms : 10.0f) * 0.001f;
        float d = synth_exp2(-6.9077553f * 1.4426950f * (float)n / (t60 * RATE));
        for (uint32_t k = 0; k < modes; k++) {
            v->zr[k] *= d;
            v->zi[k] *= d;
        }
    }
    if (!v->bowing && energy < SILENT) {
        v->sounding = false;
    }
}

float tiles_bowed_cost(const tiles_bowed_params_t *b) {
    uint32_t modes = b->modes >= 1u && b->modes <= TILES_BOWED_MODES ? b->modes : TILES_BOWED_MODES;
    return 60.0f + 13.0f * (float)modes; /* first guess, learned live */
}

/* A violin's body over its lowest resonance (A0): the two main plate modes
 * (B1-, B1+), two higher, and the bridge's broad hill, whose place scales
 * less than the body (a cello's near 1.4 kHz, a violin's 2.5). After
 * published mobility curves; the levels are first guesses, by render. */
static const float k_peak_ratio[TILES_BOWED_BODY_PEAKS - 1u] = {1.0f, 1.7f, 1.98f, 2.6f, 3.6f};
static const float k_peak_q[TILES_BOWED_BODY_PEAKS] = {12.0f, 18.0f, 18.0f, 10.0f, 8.0f, 2.5f};
static const float k_peak_gain[TILES_BOWED_BODY_PEAKS] = {0.8f, 1.0f, 1.0f, 0.5f, 0.4f, 0.9f};
#define HILL_HZ 2500.0f /* a violin's bridge hill, at A0 275 Hz */

static TILES_AUDIO_COLD void body_set(tiles_bowed_body_t *body, const tiles_bowed_params_t *b) {
    body->hz = b->body_hz;
    body->res = b->body_res;
    body->mix = b->body_mix;
    body->material = b->material;
    uint32_t peaks = b->material == TILES_BOWED_STRING ? TILES_BOWED_BODY_PEAKS : 1u, used = 0;
    for (uint32_t k = 0; k < peaks; k++) {
        float hz = k + 1u < TILES_BOWED_BODY_PEAKS ? b->body_hz * k_peak_ratio[k] : HILL_HZ * powf(b->body_hz / 275.0f, 0.6f);
        if (peaks == 1u) {
            hz = b->body_hz;
        }
        if (hz < 20.0f || hz > 0.45f * RATE) {
            continue;
        }
        float q = peaks == 1u ? 1.0f + 20.0f * b->body_res : k_peak_q[k] * (0.5f + b->body_res);
        float gain = peaks == 1u ? 1.0f : k_peak_gain[k];
        float w = 6.2831853f * hz / RATE, alpha = sinf(w) / (2.0f * q), a0 = 1.0f + alpha;
        body->b[used] = gain * b->body_mix * alpha / a0; /* a band-pass at unity peak, scaled */
        body->a1[used] = -2.0f * cosf(w) / a0;
        body->a2[used] = (1.0f - alpha) / a0;
        used++;
    }
    body->peaks = (uint8_t)used;
}

void TILES_AUDIO_HOT(tiles_bowed_body_render)(tiles_bowed_body_t *body, const tiles_bowed_params_t *b, float *l, float *r,
                                               uint32_t n) {
    if (b == NULL) {
        return;
    }
    if (body->hz != b->body_hz || body->res != b->body_res || body->mix != b->body_mix || body->material != b->material) {
        body_set(body, b);
    }
    if (body->mix <= 0.0f) {
        return;
    }
    /* The peaks over a dry path that drops as the body takes over: its valleys. */
    float dry = 1.0f - 0.5f * synth_clamp(body->mix, 0.0f, 1.0f);
    uint32_t peaks = body->peaks;
    float x1 = body->x1, x2 = body->x2;
    for (uint32_t i = 0; i < n; i++) {
        float x = 0.5f * (l[i] + r[i]), acc = dry * x;
        for (uint32_t k = 0; k < peaks; k++) {
            float y = body->b[k] * (x - x2) - body->a1[k] * body->y1[k] - body->a2[k] * body->y2[k];
            body->y2[k] = body->y1[k];
            body->y1[k] = y;
            acc += y;
        }
        x2 = x1;
        x1 = x;
        l[i] = acc;
        r[i] = acc;
    }
    body->x1 = x1;
    body->x2 = x2;
}
