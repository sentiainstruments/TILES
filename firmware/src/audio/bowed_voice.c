#include "bowed_voice.h"

#include "audio_engine.h"
#include "audio_hot.h"

#include <math.h>
#include <string.h>

#define RATE ((float)TILES_AUDIO_RATE_HZ)
#define TOP_HZ (0.4f * RATE) /* modes stop below this */
#define STRING_TOP_HZ 7000.0f /* a string's past its 8th: 18 dB under the bridge's roll-off above, where the pulse stands in */
#define SILENT 1e-5f         /* the smoothed output a lifted bow's string ends at */
#define RETUNE_SEMIS 0.01f   /* a pitch move that sets the modes again (a cent: vibrato retunes every few blocks) */
#define OUT_NORM 0.8f        /* the bridge to the other engines' level: a string at full pressure peaks near 2 (by render) */
#define BODY_DC_R 0.99869f /* the bowed tracks' DC blocker: 10 Hz */
#define PULSE_NORM 0.5f
#define PULSE_HARMONIC 8.0f /* the pulse from this harmonic up (by the expression rule on the host) */
#define BOW_SCALE 0.2f       /* the bow's top speed in the modes' units (first guess) */
#define POS_REF 0.15f        /* the place a sound's force is measured at */
/* A string's force 0..1 spans its playable window, one slip a period from
 * the lightest to the heaviest: in the grip's units (after POS_REF) the
 * least is ~0.38 and the most rises with the place (measured on the host:
 * 0.6-0.7 at 0.1, 0.8-0.9 at 0.13, above 1 at 0.18). */
#define WINDOW_LO 0.38f
#define WINDOW_HI_A 0.35f
#define WINDOW_HI_B 3.0f
#define WINDOW_HI_NEAR 6.5f /* nearer the bridge than 0.1 the most falls faster: ~6.5 x place (the same points) */
#ifndef BOW_GRIP
#define BOW_GRIP 1.3f        /* the static friction's limit over kappa x the bow's speed at full weight (by render: 0.4 airy, 2.6 pressed flat, 6 crunch) */
#endif
#define SLIDE_DROP 0.4f      /* sliding friction over static, at a fast slip */
#define SLIDE_V0 0.15f       /* the slip speed where it has fallen halfway, over the top speed */
#define ROSIN 0.6f           /* the grip's noise while slipping, over the limit, at noise 1 (by render) */
/* The start (Guettler: a fast bow needs its weight first, or it slips
 * again and again): the bow reaches speed in attack_ms x RAMP_FAST at full
 * velocity, x RAMP_SLOW at none (a violin 16 to 64 ms), a hard note starting
 * up to 1 + BITE heavier (x velocity squared), held BITE_PERIODS periods
 * shedding ~9% (Guettler: < 0.3-0.9% a period) but no longer than
 * BITE_MAX_S, then settling over BITE_S. Swept on the host for the start
 * that most often lands on one slip a period (test_bowed counts them with
 * TILES_BOWED_PROBE). */
#ifndef BITE
#define BITE 2.0f
#endif
#ifndef RAMP_FAST
#define RAMP_FAST 0.4f
#endif
#define RAMP_SLOW 1.6f
#define BITE_PERIODS 15.0f
#define BITE_MAX_S 0.04f
#define BITE_S 0.05f
#define VIB_FADE_S 0.35f     /* the vibrato grows in over this, after the sound's LFO delay */
#define DRIFT_HZ 0.6f        /* the slow wander's pace (tuned by ear: no source measures it) */
/* The vibrato quickens over a held note, VIB_LATE more after VIB_LATE_S
 * (Prame 1994: ~15% toward a note's end). */
#define VIB_LATE 0.12f
#define VIB_LATE_S 3.0f
/* A string player's intonation: each note its own few cents off true, and
 * a start from up to SCOOP_SEMIS below (most on a soft start) settling
 * with a SCOOP_S time constant. First guesses. */
#define TUNE_SEMIS 0.04f
#define SCOOP_SEMIS 0.1f
#define SCOOP_S 0.025f
#define SCOOP_END_S 0.12f
/* The pluck: a strike past PLUCK_FROM plucks the string at PLUCK_AT of
 * its length as it lands (a bar or glass: a mallet), the bow following up
 * to PLUCK_WAIT_S later; let go first and the bow never touches it
 * (pizzicato). Levels by render (dry): a string's peak ~4-6 dB under the
 * bowed note's, a bar's or glass's about at it. */
#define PLUCK_FROM 0.8f
#define PLUCK_WAIT_S 0.08f
#define PLUCK_AT 0.23f
#define PLUCK_GAIN 2.0f
#define PLUCK_GAIN_BAR 0.8f
/* Let go: the string dies away over four release times, x0.5 for the
 * slowest lift to x16 for the quickest; from LIFT_OFF up the bow leaves the
 * string at once, below it slows on it. */
#define LIFT_OFF 0.5f
/* A string's bow changes direction when a stroke runs out: STROKE_S at
 * full speed (longer slower), +-STROKE_VAR, turning over CHANGE_S. */
#define STROKE_S 2.5f
#define STROKE_VAR 0.35f
#define CHANGE_S 0.08f
#define CHANGE_MS 30.0f
/* The wheel (Macro 2): a string's bow toward PLACE_NEAR (away from you:
 * near the bridge, glassy) or up to PLACE_FAR farther (toward you: over
 * the fingerboard, warm), its tone MACRO_TONE octaves open or closed;
 * beyond, it slips more than once a period (synth-engines.md, "Bowed").
 * A bar's or glass's place halves or doubles. */
#define PLACE_NEAR 0.12f
#define PLACE_FAR 0.15f
#define PLACE_MIN 0.085f
#define MACRO_TONE 1.5f

/* The wander's spread (one standard deviation): vibrato rate and depth,
 * the bow's weight and speed (fractions), the pitch (semitones). */
static const float k_drift[5] = {0.05f, 0.12f, 0.03f, 0.03f, 0.015f};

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
        if (ratio * f0 > TOP_HZ || (b->material == TILES_BOWED_STRING && k >= 8u && ratio * f0 > STRING_TOP_HZ)) {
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

/* Where the bow touches: the sound's place, moved by the wheel, slide
 * and pressure. */
static float place_of(const tiles_bowed_params_t *b, float slide, float pressure, float macro) {
    float m = synth_clamp(macro, -1.0f, 1.0f), x = b->position;
    if (b->material == TILES_BOWED_STRING) {
        x += m > 0.0f ? m * (PLACE_NEAR < x ? PLACE_NEAR - x : 0.0f) : -m * PLACE_FAR * x;
        x += b->position_slide * slide + b->position_pressure * pressure;
        return synth_clamp(x, PLACE_MIN, 0.5f);
    }
    x = x * (m > 0.0f ? 1.0f - 0.5f * m : 1.0f - m) + b->position_slide * slide + b->position_pressure * pressure;
    return synth_clamp(x, 0.03f, 0.5f);
}

/* The bow at x: how much a push there moves the string under it (kappa:
 * the push that moves it by one), and how much it moves the bridge. */
static void TILES_AUDIO_HOT(place_bow)(tiles_bowed_voice_t *v, float x) {
    v->x = x;
    float c2 = 2.0f * synth_sin_turns(0.5f * x + 0.25f);
    float prev = 0.0f, phi = synth_sin_turns(0.5f * x), sum = 0.0f;
    v->sum_phi = 0.0f;
    for (uint32_t k = 0; k < v->modes; k++) {
        sum += phi * phi;
        v->sum_phi += phi;
        float next = c2 * phi - prev;
        prev = phi;
        phi = next;
    }
    v->kappa = sum > 1e-4f ? 1.0f / sum : 0.0f;
}

static float approach(float ms) {
    return ms > 0.1f ? 1.0f - synth_exp2(-1.4426950f * 1000.0f / (ms * RATE)) : 1.0f;
}

static TILES_AUDIO_COLD float rand01(uint32_t *rng) {
    return 0.5f + 0.5f * synth_rand_bipolar(rng);
}

/* A finger's pluck at `at` of the length: each mode let go from rest, its
 * speed after a triangle's (sin(k pi at) / k). */
static TILES_AUDIO_COLD void pluck(tiles_bowed_voice_t *v, float at, float amount) {
    float c2 = 2.0f * synth_sin_turns(0.5f * at + 0.25f);
    float prev = 0.0f, s = synth_sin_turns(0.5f * at);
    for (uint32_t k = 0; k < v->modes; k++) {
        v->zi[k] += amount * s / (float)(k + 1u);
        float next = c2 * s - prev;
        prev = s;
        s = next;
    }
}

/* A note's start and end, once each: in flash (RAM is short; core 1
 * takes them between blocks). */
TILES_AUDIO_COLD void tiles_bowed_voice_start(tiles_bowed_voice_t *v, const synth_patch_t *patch,
                                              const synth_input_t *in, uint32_t seed, bool legato) {
    const tiles_bowed_params_t *b = params_of(patch);
    if (b == NULL) {
        v->sounding = false;
        return;
    }
    bool keep = legato && v->sounding && v->patch == patch;
    v->patch = patch;
    v->sounding = true;
    v->released = false;
    if (keep) {
        v->bowing = v->age >= 0.0f;
        return;
    }
    memset(v, 0, sizeof(*v));
    v->patch = patch;
    v->sounding = true;
    v->rng = seed | 1u;
    v->pressure_s = in->pressure;
    v->slide_s = in->slide;
    float pluck_amount = synth_clamp((in->velocity - PLUCK_FROM) * (1.0f / (1.0f - PLUCK_FROM)), 0.0f, 1.0f);
    v->pitch = in->note;
    if (b->material == TILES_BOWED_STRING) {
        v->tune = TUNE_SEMIS * synth_rand_bipolar(&v->rng);
        float scoop = SCOOP_SEMIS * (0.4f + 0.6f * rand01(&v->rng)) * (1.0f - 0.6f * in->velocity);
        v->pitch = in->note + v->tune - scoop * (1.0f - pluck_amount);
        v->stroke = STROKE_S * (1.0f + STROKE_VAR * synth_rand_bipolar(&v->rng));
    }
    /* The bow's weight before its speed: heavier for a hard note, held
     * for BITE_PERIODS; its speed ramps in a time the velocity sets. */
    float weight = synth_clamp(b->force + b->force_pressure * in->pressure + b->force_slide * in->slide, 0.0f, 1.0f);
    v->force = weight * (1.0f + BITE * in->velocity * in->velocity);
    v->bite = synth_clamp(BITE_PERIODS / (440.0f * synth_exp2((in->note - 69.0f) * (1.0f / 12.0f))), 0.0f, BITE_MAX_S);
    float to = synth_clamp(b->speed * (0.35f + 0.65f * in->velocity) + b->speed_pressure * in->pressure, 0.0f, 1.0f);
    float ms = b->attack_ms * (RAMP_SLOW - (RAMP_SLOW - RAMP_FAST) * in->velocity);
    v->ramp = to / ((ms > 3.0f ? ms : 3.0f) * 0.001f * RATE);
    v->age = -PLUCK_WAIT_S * sqrtf(pluck_amount);
    v->bowing = v->age >= 0.0f;
    retune(v, b, v->pitch);
    place_bow(v, place_of(b, v->slide_s, v->pressure_s, in->macro));
    if (pluck_amount > 0.0f) {
        float gain = b->material == TILES_BOWED_STRING ? PLUCK_GAIN : PLUCK_GAIN_BAR;
        pluck(v, PLUCK_AT * (1.0f + 0.1f * synth_rand_bipolar(&v->rng)), gain * BOW_SCALE * pluck_amount);
    }
}

TILES_AUDIO_COLD void tiles_bowed_voice_release(tiles_bowed_voice_t *v, float lift) {
    const tiles_bowed_params_t *b = v->patch != NULL ? params_of(v->patch) : NULL;
    v->released = true;
    float t60 = 4.0f * (b != NULL && b->release_ms > 10.0f ? b->release_ms : 10.0f) * 0.001f;
    if (lift >= 0.0f) {
        float l = synth_clamp(lift, 0.0f, 1.0f);
        t60 *= synth_exp2(5.0f * l - 1.0f);
        if (l >= LIFT_OFF) {
            v->bowing = false;
        }
    }
    v->ring = t60;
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

/* What a block's samples share, worked out once a block. */
typedef struct {
    float k_bow, limit, rosin, jitter, pulse, hp_a, tone_g, gain, phi1, c2;
} block_t;

/* Once a block: small rather than fast (RAM). */
#if defined(__clang__)
#define SMALL __attribute__((noinline))
#else
#define SMALL __attribute__((noinline, optimize("Os")))
#endif

static SMALL void control(tiles_bowed_voice_t *v, const tiles_bowed_params_t *b, const synth_input_t *in, uint32_t n,
                          block_t *k) {
    const synth_patch_t *pp = v->patch;
    bool string = b->material == TILES_BOWED_STRING;
    v->pressure_s += 0.3f * (in->pressure - v->pressure_s);
    v->slide_s += 0.3f * (in->slide - v->slide_s);
    float p = v->pressure_s;
    float dt = (float)n / RATE, k_drift_now = 6.2831853f * DRIFT_HZ * dt;
    /* A player is never quite steady: each voice's own slow wander (lowpassed
     * noise) in its vibrato, its bow and its pitch. */
    float scale = 1.0f / __builtin_sqrtf(0.5f * k_drift_now);
    for (uint32_t j = 0; j < 5u; j++) {
        v->drift[j] += k_drift_now * (k_drift[j] * scale * synth_rand_bipolar(&v->rng) * 1.7320508f - v->drift[j]);
    }
    /* The pitch: the start settles from below, then glides (or follows at
     * once); the bend's movement after it is the player's own vibrato. */
    float target = in->note + v->tune, follow = 1.0f;
    if (v->age < SCOOP_END_S) {
        follow = 1.0f - synth_exp2(-1.4426950f * dt / SCOOP_S);
    } else {
        synth_hand_follow(&v->hand, target - v->pitch, dt);
        follow = pp->glide_ms > 0.0f ? 1.0f - synth_exp2(-1.4426950f * dt * 1000.0f / pp->glide_ms) : 1.0f;
    }
    v->pitch += follow * (target - v->pitch);
    float semis = v->pitch + v->drift[4];
    /* The sound's vibrato (vibrato_cents at its LFO's rate), growing in
     * after its delay, as a player's does on a held note: higher notes a
     * little faster and wider, quickening as the note goes on, wider with
     * pressure, and giving way to the player's own. */
    if (pp->vibrato_cents != 0.0f) {
        float oct = synth_clamp((v->pitch - 60.0f) * (1.0f / 12.0f), -2.0f, 2.0f);
        float rate = (pp->lfo.synced ? 5.5f : synth_clamp(pp->lfo.rate, 0.1f, 12.0f)) * (1.0f + 0.05f * oct + v->drift[0]) *
                     (1.0f + VIB_LATE * synth_clamp(v->age * (1.0f / VIB_LATE_S), 0.0f, 1.0f));
        float depth = pp->vibrato_cents * 0.01f * synth_clamp(1.0f + 0.2f * oct + v->drift[1], 0.4f, 2.0f) *
                      synth_vibrato_pressure(p) * synth_hand_yield(v->hand);
        float grown = synth_clamp((v->age - pp->lfo.delay_ms * 0.001f) * (1.0f / VIB_FADE_S), 0.0f, 1.0f);
        v->vib_phase += rate * dt;
        v->vib_phase -= v->vib_phase >= 1.0f ? 1.0f : 0.0f;
        semis += depth * grown * synth_sin_turns(v->vib_phase);
    }
    v->age += dt;
    uint8_t had = v->modes;
    if (__builtin_fabsf(semis - v->semis) > RETUNE_SEMIS) {
        retune(v, b, semis);
    }
    float x = place_of(b, v->slide_s, p, in->macro);
    if (__builtin_fabsf(x - v->x) > 1e-4f || v->modes != had) {
        place_bow(v, x); /* the shapes move with the place and how many modes, not the pitch */
    }
    k->phi1 = synth_sin_turns(0.5f * v->x);
    k->c2 = 2.0f * synth_sin_turns(0.5f * v->x + 0.25f);
    /* A string's least force for one slip a period goes as 1 / place
     * squared (Schelleng): the grip scaled by it, so a sound's force means
     * the same at any place (on the host a violin at 0.1 slipped twice a
     * period below force 1 without it). A bar's or glass's as placed. */
    float reach = string ? (POS_REF * POS_REF) / (v->x * v->x) : b->position / v->x;
    if (!v->released) {
        v->bowing = v->age >= 0.0f; /* after a pluck's wait */
    }
    /* Bow changes: a stroke runs out by how fast the bow has gone. */
    if (string && v->bowing && !v->released && v->ramp == 0.0f) {
        v->stroke -= __builtin_fabsf(v->bow) * dt;
        if (v->stroke <= 0.0f) {
            v->up = !v->up;
            v->stroke = STROKE_S * (1.0f + STROKE_VAR * synth_rand_bipolar(&v->rng));
            v->turn = CHANGE_S;
        }
    }
    v->turn = v->turn > dt ? v->turn - dt : 0.0f;
    float speed = synth_clamp((b->speed * (0.35f + 0.65f * in->velocity) + b->speed_pressure * p) * (1.0f + v->drift[3]),
                              0.0f, 1.0f);
    v->bow_to = v->released ? 0.0f : v->up ? -speed : speed;
    /* Pressure is the bow's speed and weight, slide its weight: brightness
     * from the bow, as a player's. */
    float macro = synth_clamp(in->macro, -1.0f, 1.0f);
    float weight = synth_clamp((b->force + b->force_pressure * p + b->force_slide * v->slide_s) * (1.0f + v->drift[2]),
                               0.0f, 1.0f);
    if (v->bowing && v->bite > 0.0f) {
        float f0 = 440.0f * synth_exp2((v->semis - 69.0f) * (1.0f / 12.0f));
        v->force *= 1.0f - 0.006f * f0 * dt; /* ~0.6% a period */
        v->force = v->force > weight ? v->force : weight;
        v->bite -= dt;
    } else if (v->bowing) {
        v->force += (1.0f - synth_exp2(-1.4426950f * dt / BITE_S)) * (weight - v->force);
    }
    k->k_bow = approach(v->released ? b->release_ms : v->turn > 0.0f ? CHANGE_MS : b->attack_ms);
    if (v->released || __builtin_fabsf(v->bow_to) < __builtin_fabsf(v->bow)) {
        v->ramp = 0.0f; /* let go, or eased off, before it got there */
    }
    /* The grip follows the bow's speed, so the weight over the speed (the
     * timbre) stays put as the bow speeds up; while it starts, the speed
     * it's heading for: the weight is there before the speed. */
    float grip_speed = __builtin_fabsf(v->ramp > 0.0f ? v->bow_to : v->bow);
    float weight_now = v->force;
    if (string) {
        float hi = WINDOW_HI_A + WINDOW_HI_B * v->x, near = WINDOW_HI_NEAR * v->x;
        weight_now = WINDOW_LO + v->force * ((hi < near ? hi : near) - WINDOW_LO);
    }
    k->limit = BOW_GRIP * weight_now * reach * v->kappa * grip_speed * BOW_SCALE;
    if (v->released && __builtin_fabsf(v->bow) < 0.03f) {
        v->bowing = false; /* nearly stopped, lifted: the string rings on its own */
    }
    k->rosin = b->noise * ROSIN * k->limit;
    k->jitter = b->noise * 0.2f;
    k->pulse = b->pulse * PULSE_NORM * (1.0f + b->pulse_pressure * p + b->pulse_slide * v->slide_s);
    /* The pulse (the slip's sharp edge) from its PULSE_HARMONIC-th harmonic
     * up: the presence a pressed bow adds, above the low partials the
     * modes carry. */
    float top_hz = synth_clamp(PULSE_HARMONIC * 440.0f * synth_exp2((v->semis - 69.0f) * (1.0f / 12.0f)), 20.0f, TOP_HZ);
    k->hp_a = synth_exp2(-6.2831853f * 1.4426950f * top_hz / RATE);
    /* The tone: the sound's cutoff, opened by pressure and slide (its
     * pressure_oct and slide_oct), as every engine brightens (0: open). */
    k->tone_g = 1.0f;
    if (pp->cutoff_hz > 0.0f) {
        float hz = pp->cutoff_hz * synth_exp2(pp->pressure_oct * p + pp->slide_oct * v->slide_s + MACRO_TONE * macro);
        hz = synth_clamp(hz, 20.0f, 0.45f * RATE);
        k->tone_g = 1.0f - synth_exp2(-6.2831853f * 1.4426950f * hz / RATE);
    }
    float velocity = 1.0f - pp->velocity_level + pp->velocity_level * in->velocity * in->velocity;
    k->gain = pp->level * velocity * OUT_NORM;
}

/* Let go: it rings on, dying away in the time the lift set (a hand
 * damping it), so no note rings for ever. */
static SMALL void damp(tiles_bowed_voice_t *v, uint32_t n) {
    float t60 = v->ring > 0.01f ? v->ring : 0.01f;
    float d = synth_exp2(-6.9077553f * 1.4426950f * (float)n / (t60 * RATE));
    for (uint32_t k = 0; k < v->modes; k++) {
        v->zr[k] *= d;
        v->zi[k] *= d;
    }
}

void TILES_AUDIO_HOT(tiles_bowed_voice_render)(tiles_bowed_voice_t *v, const synth_input_t *in, float *l, float *r,
                                                 uint32_t n) {
    const tiles_bowed_params_t *b = v->patch != NULL ? params_of(v->patch) : NULL;
    if (!v->sounding || b == NULL) {
        v->sounding = false;
        return;
    }
    block_t c;
    control(v, b, in, n, &c);
    const float v0 = SLIDE_V0 * BOW_SCALE;
    uint32_t modes = v->modes;
    float energy = v->energy;
    for (uint32_t i = 0; i < n; i++) {
        if (!v->bowing) {
            /* off the string: waiting after a pluck, or lifted */
        } else if (v->ramp > 0.0f) {
            v->bow += v->ramp; /* a steady acceleration, as a bow starts */
            if (v->bow >= v->bow_to) {
                v->bow = v->bow_to;
                v->ramp = 0.0f;
            }
        } else {
            v->bow += c.k_bow * (v->bow_to - v->bow);
        }
        /* Every mode takes the last push at its shape under the bow, turns
         * and decays, and adds to the string's speed there (free of this
         * sample's push) and at the bridge. */
        float push = v->push, prev = 0.0f, phi = c.phi1, vfree = 0.0f, bridge = 0.0f;
        for (uint32_t k = 0; k < modes; k++) {
            float r0 = v->zr[k] + phi * push;
            float zr = v->cr[k] * r0 - v->ci[k] * v->zi[k];
            float zi = v->ci[k] * r0 + v->cr[k] * v->zi[k];
            v->zr[k] = zr;
            v->zi[k] = zi;
            vfree += phi * zr;
            bridge += zr;
            float next = c.c2 * phi - prev;
            prev = phi;
            phi = next;
        }
        float f = 0.0f, rasp = 0.0f;
        if (v->bowing) {
            float dv = v->bow * BOW_SCALE * (1.0f + c.jitter * synth_rand_bipolar(&v->rng)) - vfree; /* the hair's unevenness: starts a still string */
            f = friction(dv, v->kappa, c.limit, v0);
#ifdef TILES_BOWED_PROBE
            {
                extern uint32_t g_bowed_probe_slips;
                extern bool g_bowed_probe_was;
                bool slip = __builtin_fabsf(v->kappa * dv) > c.limit;
                g_bowed_probe_slips += slip && !g_bowed_probe_was;
                g_bowed_probe_was = slip;
            }
#endif
            if (__builtin_fabsf(v->kappa * dv) > c.limit) {
                rasp = c.rosin * synth_rand_bipolar(&v->rng); /* the rosin rasps only while the string slips */
            }
        }
        v->push = f; /* the rasp is heard, not fed back: it would shake the string out of one slip a period */
        f += rasp;
        bridge += f * v->sum_phi; /* this sample's push, in each mode from the next sample on */
        /* The bow's pulse above the top mode (a one-pole high-pass). */
        float hp = c.hp_a * (v->hp_y + f - v->hp_x);
        v->hp_x = f;
        v->hp_y = hp;
        float out = bridge + c.pulse * hp * 40.0f;
        v->tone[0] += c.tone_g * (out - v->tone[0]);
        v->tone[1] += c.tone_g * (v->tone[0] - v->tone[1]);
        out = v->tone[1] * c.gain;
        l[i] += out;
        r[i] += out;
        energy += 0.0005f * (__builtin_fabsf(out) - energy);
    }
    v->energy = energy;
    if (v->released) {
        damp(v, n);
    }
    if (!v->bowing && energy < SILENT && v->age >= 0.0f) {
        v->sounding = false;
    }
}

float tiles_bowed_cost(const tiles_bowed_params_t *b) {
    uint32_t modes = b->modes >= 1u && b->modes <= TILES_BOWED_MODES ? b->modes : TILES_BOWED_MODES;
    return 185.0f + 27.0f * (float)modes; /* unit 4's synth bench: 774 for 22 modes, 344 for 6; learned live */
}

/* A violin's body over its lowest resonance (A0, the air): its CBR, the
 * two main plate modes (B1-, B1+), the transitional cluster, and a broad
 * twist of the bridge at half the hill; measured on 17 violins (Bissinger
 * 2008: A0 275, CBR 407, B1- 475, B1+ 541 Hz; Q 25-50, Gough). Levels are
 * first guesses, by render (A0 radiates about as strongly as B1-). */
static const float k_low_ratio[TILES_BOWED_BODY_LOW] = {1.0f, 1.48f, 1.73f, 1.97f, 2.6f, 3.6f, 4.6f, 0.0f};
static const float k_low_q[TILES_BOWED_BODY_LOW] = {30.0f, 25.0f, 40.0f, 40.0f, 30.0f, 30.0f, 25.0f, 3.0f};
static const float k_low_gain[TILES_BOWED_BODY_LOW] = {0.8f, 0.35f, 1.0f, 1.0f, 0.5f, 0.45f, 0.35f, 0.5f};
/* Above, around the bridge hill, where a violin's radiation turns from one
 * semitone to the next: a little apart on each side. */
static const float k_high_ratio[TILES_BOWED_BODY_HIGH] = {0.7f, 1.05f, 1.45f};
#define HIGH_Q 12.0f
#define HIGH_GAIN 0.4f
#define HIGH_SPREAD 0.03f /* left this much lower, right higher */
/* The bridge hill: a violin's near 2.5 kHz (at A0 275 Hz), a cello's near
 * 2 kHz, then about 12 dB an octave down: a resonant low-pass. */
#define HILL_HZ 2500.0f
#define HILL_SCALE 0.25f  /* the hill moves this power of the body's size */
#define BRIDGE_Q 2.0f     /* ~6 dB of lift at the hill */

/* A band-pass at unity peak, scaled. */
static TILES_AUDIO_COLD void body_section(tiles_bowed_body_t *body, uint32_t k, float hz, float q, float gain) {
    float w = 6.2831853f * synth_clamp(hz, 20.0f, 0.45f * RATE) / RATE, alpha = sinf(w) / (2.0f * q), a0 = 1.0f + alpha;
    body->b[k] = gain * body->mix * alpha / a0;
    body->a1[k] = -2.0f * cosf(w) / a0;
    body->a2[k] = (1.0f - alpha) / a0;
}

static TILES_AUDIO_COLD void body_set(tiles_bowed_body_t *body, const tiles_bowed_params_t *b) {
    body->hz = b->body_hz;
    body->res = b->body_res;
    body->mix = b->body_mix;
    body->material = b->material;
    if (b->material != TILES_BOWED_STRING) {
        body_section(body, 0u, b->body_hz, 1.0f + 20.0f * b->body_res, 1.0f);
        body->low = 1u;
        body->high = 0u;
        body->bridge = false;
        return;
    }
    float hill = HILL_HZ * powf(b->body_hz / 275.0f, HILL_SCALE), sharp = 0.5f + b->body_res;
    for (uint32_t k = 0; k < TILES_BOWED_BODY_LOW; k++) {
        float hz = k_low_ratio[k] > 0.0f ? b->body_hz * k_low_ratio[k] : 0.5f * hill;
        body_section(body, k, hz, k_low_q[k] * sharp, k_low_gain[k]);
    }
    for (uint32_t k = 0; k < TILES_BOWED_BODY_HIGH; k++) {
        body_section(body, TILES_BOWED_BODY_LOW + k, hill * k_high_ratio[k] * (1.0f - HIGH_SPREAD), HIGH_Q * sharp, HIGH_GAIN);
        body_section(body, TILES_BOWED_BODY_LOW + TILES_BOWED_BODY_HIGH + k, hill * k_high_ratio[k] * (1.0f + HIGH_SPREAD),
                HIGH_Q * sharp, HIGH_GAIN);
    }
    body->low = TILES_BOWED_BODY_LOW;
    body->high = TILES_BOWED_BODY_HIGH;
    float w = 6.2831853f * synth_clamp(hill, 200.0f, 0.4f * RATE) / RATE, alpha = sinf(w) / (2.0f * BRIDGE_Q);
    float a0 = 1.0f + alpha;
    body->lb = 0.5f * (1.0f - cosf(w)) / a0;
    body->la1 = -2.0f * cosf(w) / a0;
    body->la2 = (1.0f - alpha) / a0;
    body->bridge = true;
}

/* Section k on x (whose last two inputs are x1, x2). */
static inline float tick(tiles_bowed_body_t *body, uint32_t k, float x, float x2) {
    float y = body->b[k] * (x - x2) - body->a1[k] * body->y1[k] - body->a2[k] * body->y2[k];
    body->y2[k] = body->y1[k];
    body->y1[k] = y;
    return y;
}

void TILES_AUDIO_HOT(tiles_bowed_body_render)(tiles_bowed_body_t *body, const tiles_bowed_params_t *b, float *l, float *r,
                                               uint32_t n) {
    if (b == NULL) {
        return;
    }
    if (body->hz != b->body_hz || body->res != b->body_res || body->mix != b->body_mix || body->material != b->material ||
        body->low == 0u) {
        body_set(body, b);
    }
    /* The bow drags one way: its push, heard at the bridge, carries DC (a
     * bar's up to 20 % of its level, a string's 5 %). A 10 Hz high-pass. */
    for (uint32_t c = 0; c < 2u; c++) {
        float *s = c == 0u ? l : r, x1 = body->dc_x[c], y1 = body->dc_y[c];
        for (uint32_t i = 0; i < n; i++) {
            float y = s[i] - x1 + BODY_DC_R * y1;
            x1 = s[i];
            y1 = y;
            s[i] = y;
        }
        body->dc_x[c] = x1;
        body->dc_y[c] = y1;
    }
    if (body->mix <= 0.0f) {
        return;
    }
    /* The peaks over a dry path that drops as the body takes over: its valleys. */
    float dry = 1.0f - 0.5f * synth_clamp(body->mix, 0.0f, 1.0f);
    uint32_t low = body->low, high = body->high;
    float x1 = body->x1, x2 = body->x2;
    for (uint32_t i = 0; i < n; i++) {
        float x = 0.5f * (l[i] + r[i]), shared = dry * x, side[2] = {0.0f, 0.0f};
        for (uint32_t k = 0; k < low; k++) {
            shared += tick(body, k, x, x2);
        }
        for (uint32_t k = 0; k < high; k++) {
            side[0] += tick(body, low + k, x, x2);
            side[1] += tick(body, low + high + k, x, x2);
        }
        x2 = x1;
        x1 = x;
        float out[2] = {shared + side[0], shared + side[1]};
        if (body->bridge) {
            for (uint32_t c = 0; c < 2u; c++) {
                float y = body->lb * (out[c] + 2.0f * body->lx[c][0] + body->lx[c][1]) - body->la1 * body->ly[c][0] -
                          body->la2 * body->ly[c][1];
                body->lx[c][1] = body->lx[c][0];
                body->lx[c][0] = out[c];
                body->ly[c][1] = body->ly[c][0];
                body->ly[c][0] = y;
                out[c] = y;
            }
        }
        l[i] = out[0];
        r[i] = out[1];
    }
    body->x1 = x1;
    body->x2 = x2;
}
