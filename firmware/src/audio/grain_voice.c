#include "grain_voice.h"

#include "audio_hot.h"

#include <string.h>

/* Our own code after the published technique: C. Roads, Microsound
 * (2001), asynchronous granular synthesis; the window a smoothstep on a
 * triangle (a Hann-like bell whose peak can move forward). */

#define INLINE static inline __attribute__((always_inline))
/* Loops kept rolled: unrolled, each grain's code copied eight times cost
 * ~7 KB of RAM (core 1 runs from RAM) for little speed. */
#define ROLLED _Pragma("GCC unroll 1")
#define UNROLL _Pragma("GCC unroll 2")
/* Once a note, a grain or 16 samples: small rather than fast (RAM). */
#if defined(__clang__)
#define SMALL __attribute__((noinline))
#else
#define SMALL __attribute__((noinline, optimize("Os")))
#endif

/* As the wavetable voice: inputs smoothed over ~8 ms (a control step's
 * share; the voice may take two at once), note 0 in cycles a sample. */
#define INPUT_SMOOTH 0.2256f
#define INPUT_SMOOTH2 (1.0f - (1.0f - INPUT_SMOOTH) * (1.0f - INPUT_SMOOTH))
#define F_NOTE0 (440.0f * 0.018581361f / SYNTH_RATE)
#define STEP_MS ((float)SYNTH_CTRL * 1000.0f / SYNTH_RATE)
#define STEPS_PER_S (SYNTH_RATE / (float)SYNTH_CTRL)
#define UNSET (-1000.0f)
/* Shorter grains click; longer ones outgrow the cloud's 8. */
#define SIZE_MIN_MS 5.0f
#define SIZE_MAX_MS 1000.0f
#define DENSITY_MIN 0.5f
#define DENSITY_MAX 400.0f
/* The tape: grains need room to move, and read at most 3 octaves up. */
#define TAPE_MIN_FRAMES 1024u
#define TAPE_STEP_MAX 8.0f
#define TAPE_ROOM (8u * 2u * SYNTH_CTRL + 2u + TILES_TAPE_SPARE) /* the most two control steps cross */
#define UNPACK_BACK 4.0f
#define UNPACK_OUT (1.0f / 8.0f) /* a thinned grain's way out, of its window a control step: 1.3 ms at most */
#define LEVEL_UNSET 0xFFu

static float ms_coef(float ms) {
    return ms <= 0.0f ? 1.0f : 1.0f - expf(-STEP_MS / ms);
}

INLINE float rand01(uint32_t *rng) {
    return (float)(synth_rand(rng) >> 8) * (1.0f / 16777216.0f);
}

/* 0..1 and back, for the wave's place (a sweep turns at the last frame). */
INLINE float fold01(float x) {
    x -= 2.0f * floorf(x * 0.5f);
    return x > 1.0f ? 2.0f - x : x;
}

INLINE float wrap01(float x) {
    return x - floorf(x);
}

INLINE float smooth(float u) {
    return u * u * (3.0f - 2.0f * u);
}

/* Grains mix in integers, into one buffer of left/right pairs: a grain's
 * two gains (window x side, Q14) packed in one register, left below,
 * right above, stepped together by SADD16; SMLABB/SMLABT add a 14-bit
 * sample times each. Eight grains at full scale stay under 2^30. A float
 * mix cost ~30 cycles a grain-sample on the board, this ~20. */
#define GAIN_ONE 16384.0f
#define MIX_TO_FLOAT (1.0f / 4096.0f)
#if defined(__ARM_FEATURE_DSP)
INLINE int32_t smlabb(int32_t a, int32_t b, int32_t acc) {
    int32_t r;
    __asm("smlabb %0, %1, %2, %3" : "=r"(r) : "r"(a), "r"(b), "r"(acc));
    return r;
}
INLINE int32_t smlabt(int32_t a, int32_t b, int32_t acc) {
    int32_t r;
    __asm("smlabt %0, %1, %2, %3" : "=r"(r) : "r"(a), "r"(b), "r"(acc));
    return r;
}
INLINE uint32_t sadd16(uint32_t a, uint32_t b) {
    uint32_t r;
    __asm("sadd16 %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}
#else
INLINE int32_t smlabb(int32_t a, int32_t b, int32_t acc) {
    return acc + (int32_t)(int16_t)a * (int32_t)(int16_t)b;
}
INLINE int32_t smlabt(int32_t a, int32_t b, int32_t acc) {
    return acc + (int32_t)(int16_t)a * (int32_t)(int16_t)((uint32_t)b >> 16);
}
INLINE uint32_t sadd16(uint32_t a, uint32_t b) {
    uint32_t lo = (uint16_t)((int16_t)a + (int16_t)b);
    uint32_t hi = (uint16_t)((int16_t)(a >> 16) + (int16_t)(b >> 16));
    return lo | hi << 16;
}
#endif

INLINE uint32_t pack(int32_t lo, int32_t hi) {
    return (uint16_t)(int16_t)lo | (uint32_t)(uint16_t)(int16_t)hi << 16;
}

SMALL void tiles_grain_voice_start(tiles_grain_voice_t *v, const synth_patch_t *patch, const synth_input_t *in,
                                   uint32_t seed, bool sounding, bool legato) {
    legato = legato && sounding;
    if (!sounding) {
        memset(v, 0, sizeof(*v));
        v->rng = seed | 1u;
        v->oct = UNSET;
        v->res = UNSET;
        v->semis = UNSET;
        v->pressure_s = in->pressure;
        v->slide_s = in->slide;
        v->pitch = in->note;
        v->norm = 1.0f;
    }
    bool glide = legato || (sounding && patch->voice_mode == SYNTH_MONO);
    v->glide_coef = glide ? ms_coef(patch->glide_ms) : 1.0f;
    if (!glide) {
        v->pitch = in->note;
    }
    synth_adsr_t amp = patch->amp, mod = patch->mod;
    amp.attack_ms *= synth_strike_attack(in->velocity);
    mod.attack_ms *= synth_strike_attack(in->velocity);
    synth_env_start(&v->amp, &amp, !legato);
    synth_env_start(&v->mod, &mod, !legato);
    if (!legato) {
        v->strike = synth_strike_oct(in->velocity);
        if (patch->lfo.retrigger) {
            v->lfo_phase = 0.0f;
        }
    }
}

TILES_AUDIO_COLD void tiles_grain_voice_release(tiles_grain_voice_t *v, float lift) {
    float tail = synth_lift_tail(lift);
    synth_env_release_scaled(&v->amp, tail);
    synth_env_release_scaled(&v->mod, tail);
}

uint32_t tiles_grain_voice_grains(const tiles_grain_voice_t *v) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < TILES_GRAIN_MAX; i++) {
        n += v->g[i].on ? 1u : 0u;
    }
    return n;
}

float tiles_grain_overlap(const tiles_grain_params_t *g) {
    return synth_clamp(g->density * g->size_ms * 0.001f, 1.0f, (float)TILES_GRAIN_MAX);
}

/* The sound's settings where the inputs have them now, for new grains. */
typedef struct {
    float place;   /* 0..1 */
    float size;    /* samples */
    float spray;   /* 0..1 */
    float scatter; /* cents */
} shape_t;

/* What a grain of a packed recording unpacks a sample: as its pitch, and
 * one going backwards starts over in each block. While the engine is
 * behind, ctx->unpack is the most a voice's grains may: its cloud thins. */
INLINE float unpacks(float ratio, float rate) {
    return synth_clamp(__builtin_fabsf(ratio) * rate, 0.0f, TAPE_STEP_MAX) + (ratio < 0.0f ? UNPACK_BACK : 0.0f);
}

/* What its grains unpack now, those on their way out left out. */
static SMALL float unpacking(const tiles_grain_voice_t *v, const tiles_grain_t **quietest) {
    float all = 0.0f, u = 2.0f;
    for (uint32_t i = 0; i < TILES_GRAIN_MAX; i++) {
        const tiles_grain_t *g = &v->g[i];
        if (g->on && g->slope > -UNPACK_OUT) {
            all += unpacks(g->ratio, v->rate);
            if (g->u < u) {
                u = g->u;
                *quietest = g;
            }
        }
    }
    return all;
}

/* Its quietest grains out, quickly, until the rest fit (one always does). */
static SMALL void thin(tiles_grain_voice_t *v, float most) {
    const tiles_grain_t *q = NULL;
    while (unpacking(v, &q) > most && q != NULL) {
        v->g[q - v->g].slope = -UNPACK_OUT;
        q = NULL;
    }
}

/* A new grain in a free slot (none free: skipped). */
INLINE void spawn(tiles_grain_voice_t *v, const synth_patch_t *p, const tiles_grain_params_t *gp, bool tape,
                  float unpack, uint32_t frames, const shape_t *c) {
    tiles_grain_t *g = NULL;
    for (uint32_t i = 0; i < TILES_GRAIN_MAX; i++) {
        if (!v->g[i].on) {
            g = &v->g[i];
            break;
        }
    }
    if (g == NULL || (tape && frames < TAPE_MIN_FRAMES)) {
        return;
    }
    float ratio = c->scatter != 0.0f ? synth_exp2(c->scatter * (1.0f / 1200.0f) * synth_rand_bipolar(&v->rng)) : 1.0f;
    float pick = rand01(&v->rng);
    if (pick < gp->octave_up) {
        ratio *= 2.0f;
    } else if ((pick -= gp->octave_up) < gp->octave_down) {
        ratio *= 0.5f;
    } else if ((pick -= gp->octave_down) < gp->fifth) {
        ratio *= 1.5f;
    }
    bool back = rand01(&v->rng) < gp->reverse;
    const tiles_grain_t *q;
    if (unpack > 0.0f && unpacking(v, &q) + unpacks(back ? -ratio : ratio, v->rate) > unpack) {
        return;
    }
    float len = c->size;
    if (tape) {
        float step = synth_clamp(ratio * v->rate, 0.0f, TAPE_STEP_MAX);
        float room = (float)(frames - 2u);
        float span = len * step;
        if (span > room) {
            len = room / step;
            span = room;
        }
        float start = wrap01(c->place + 0.5f * c->spray * synth_rand_bipolar(&v->rng)) * room;
        if (!back && start + span > room) {
            start = room - span;
        } else if (back && start < span) {
            start = span;
        }
        g->at = (uint32_t)start;
        g->phase = (uint32_t)((start - (float)g->at) * 65536.0f);
        g->reader.next = TILES_TAPE_NOWHERE;
    } else {
        float fp = fold01(c->place + c->spray * synth_rand_bipolar(&v->rng)) * (float)(TILES_WT_FRAMES - 1u);
        uint32_t fi = (uint32_t)fp;
        if (fi < TILES_WT_FRAMES - 1u && rand01(&v->rng) < fp - (float)fi) {
            fi++; /* between two frames: either, by nearness */
        }
        g->frame = (uint8_t)fi;
        g->phase = p->phase_reset ? 0u : synth_rand(&v->rng);
    }
    g->level = LEVEL_UNSET;
    g->ratio = back ? -ratio : ratio;
    float pan = 0.5f + 0.5f * synth_clamp(gp->spread, 0.0f, 1.0f) * synth_rand_bipolar(&v->rng);
    g->gl = (int16_t)(sqrtf(synth_clamp(1.0f - pan, 0.0f, 1.0f)) * 32767.0f);
    g->gr = (int16_t)(sqrtf(synth_clamp(pan, 0.0f, 1.0f)) * 32767.0f);
    float rise = 0.5f - 0.45f * synth_clamp(gp->skew, 0.0f, 1.0f);
    g->u = 0.0f;
    g->slope = (float)SYNTH_CTRL / (rise * (len > 64.0f ? len : 64.0f));
    g->on = 1u;
}

/* Grains due: the sound's settings worked out for them (not every step:
 * only new grains read them), at most two this step (6,000 a second is
 * past the cloud's 8 anyway), the next one placed, the cloud's scale set
 * to the overlap. */
static SMALL void grains_due(tiles_grain_voice_t *v, const synth_patch_t *p, const tiles_grain_params_t *gp,
                             bool tape, float unpack, uint32_t frames, float pressure, float slide, float mod, float lfo,
                             float morph) {
    shape_t c;
    /* The morph moves the grains' place, as it moves a wavetable's. */
    float place = p->wave + p->wave_pressure * pressure + p->wave_slide * slide + p->wave_env * mod +
                  p->wave_lfo * lfo + 0.5f * morph + v->scan_pos;
    c.place = tape ? wrap01(place) : fold01(place);
    float size_ms = synth_clamp(gp->size_ms * synth_exp2(gp->size_pressure * pressure), SIZE_MIN_MS, SIZE_MAX_MS);
    float density = synth_clamp(gp->density * synth_exp2(gp->density_pressure * pressure), DENSITY_MIN, DENSITY_MAX);
    c.size = size_ms * (SYNTH_RATE / 1000.0f);
    c.spray = synth_clamp(gp->spray + gp->spray_pressure * pressure + gp->spray_slide * slide, 0.0f, 1.0f);
    c.scatter = gp->scatter_cents + gp->scatter_slide * slide;
    float gap = SYNTH_RATE / density;
    for (uint32_t k = 0; k < 2u && v->next <= 0.0f; k++) {
        spawn(v, p, gp, tape, unpack, frames, &c);
        v->next += gap * (1.0f + 0.9f * synth_clamp(gp->jitter, 0.0f, 1.0f) * synth_rand_bipolar(&v->rng));
    }
    if (v->next < 0.0f) {
        v->next = 0.0f;
    }
    /* Unrelated grains add up by power: the cloud keeps its level as the
     * overlap grows. */
    float most = (float)TILES_GRAIN_MAX;
    if (unpack > 0.0f) {
        float each = unpacks(1.0f, v->rate) + gp->reverse * UNPACK_BACK;
        most = synth_clamp(unpack / each, 1.0f, most);
    }
    v->norm = 1.0f / sqrtf(synth_clamp(density * size_ms * 0.001f, 1.0f, most));
}

/* What one control step hands its grains and filter. */
typedef struct {
    bool repitch; /* the voice's pitch moved: each grain's level again */
    float level_from, level_step;
} ctrl_t;

/* Envelopes, LFO, pitch (worked out again only when it moves), the scan,
 * grains due, the filter (again only when its cutoff moves) and the level
 * for the next `steps` control steps (1 or 2) at once: the envelopes step
 * each, the rest is worked out once. */
static SMALL void control(tiles_grain_voice_t *v, const synth_patch_t *p,
                                               const tiles_grain_params_t *gp, const synth_context_t *ctx,
                                               const synth_input_t *in, bool tape, float unpack, uint32_t frames,
                                               uint32_t steps,
                                               ctrl_t *c) {
    const float k = steps == 2u ? INPUT_SMOOTH2 : INPUT_SMOOTH;
    const float len = (float)(steps * SYNTH_CTRL);
    float pressure = v->pressure_s + (in->pressure - v->pressure_s) * k;
    float slide = v->slide_s + (in->slide - v->slide_s) * k;
    v->pressure_s = pressure;
    v->slide_s = slide;
    float amp = synth_env_step(&v->amp);
    bool mod_used = p->env_oct != 0.0f || p->wave_env != 0.0f;
    float mod = mod_used ? synth_env_step(&v->mod) : 0.0f;
    if (steps == 2u) {
        amp = synth_env_step(&v->amp);
        mod = mod_used ? synth_env_step(&v->mod) : 0.0f;
    }
    float lfo = 0.0f;
    if (p->lfo_oct != 0.0f || p->wave_lfo != 0.0f || p->vibrato_cents != 0.0f) {
        float rate = p->lfo.rate > 0.0f ? p->lfo.rate : 1.0f;
        float per_step = p->lfo.synced ? ctx->beats_per_second / (rate * STEPS_PER_S) : rate * (1.0f / STEPS_PER_S);
        v->lfo_phase += per_step * (float)steps;
        if (v->lfo_phase >= 1.0f) {
            v->lfo_phase -= floorf(v->lfo_phase);
            v->lfo_held = synth_rand_bipolar(&v->rng);
        }
        lfo = synth_lfo_shape(p->lfo.shape, v->lfo_phase, v->lfo_held);
    }

    float moved = in->note - v->pitch;
    v->pitch += (in->note - v->pitch) * v->glide_coef;
    if (steps == 2u) {
        v->pitch += (in->note - v->pitch) * v->glide_coef;
    }
    float semis = v->pitch;
    if (p->vibrato_cents != 0.0f) {
        synth_hand_follow(&v->hand, moved, len * (1.0f / SYNTH_RATE));
        semis += p->vibrato_cents * 0.01f * lfo * synth_vibrato_pressure(pressure) * synth_hand_yield(v->hand);
    }
    c->repitch = semis != v->semis;
    if (c->repitch) {
        v->semis = semis;
        v->rate = tape ? synth_exp2((semis - (float)gp->root) * (1.0f / 12.0f))
                       : F_NOTE0 * synth_exp2(semis * (1.0f / 12.0f));
    }
    if (unpack > 0.0f) {
        thin(v, unpack);
    }
    if (gp->scan != 0.0f) {
        /* Tape: x1 crosses it at its own speed; wave: sweeps a second. */
        float moved = tape ? gp->scan * len / (float)(frames > 0u ? frames : 1u) : gp->scan * (len / SYNTH_RATE);
        v->scan_pos = wrap01(v->scan_pos + moved);
    }
    v->next -= len;
    if (v->next <= 0.0f) {
        grains_due(v, p, gp, tape, unpack, frames, pressure, slide, mod, lfo, in->macro);
    }

    float oct = p->velocity_oct * in->velocity + v->strike + p->env_oct * mod + p->pressure_oct * pressure +
                p->slide_oct * slide + p->lfo_oct * lfo + p->key_track * (1.0f / 12.0f) * (semis - 60.0f);
    float res = p->pressure_res != 0.0f ? synth_clamp(p->resonance + p->pressure_res * pressure, 0.0f, 1.0f)
                                        : p->resonance;
    v->strike = __builtin_fabsf(v->strike) > 0.01f ? v->strike * (1.0f - len * (1000.0f / SYNTH_RATE) / SYNTH_STRIKE_MS)
                                                   : 0.0f;
    if (oct != v->oct || res != v->res) {
        v->oct = oct;
        v->res = res;
        float cutoff = synth_clamp(p->cutoff_hz * synth_exp2(synth_clamp(oct, -12.0f, 12.0f)), 20.0f, 20000.0f);
        synth_svf_set(&v->svf, cutoff, res);
    }

    float vel = 1.0f - p->velocity_level + p->velocity_level * in->velocity * in->velocity;
    float target = amp * p->level * vel * (1.0f + p->pressure_level * pressure) * v->norm;
    c->level_from = v->level;
    c->level_step = (target - v->level) / len;
    v->level = target;
}

/* The window over `steps` control steps: its value at both ends, and
 * whether the grain ends with them. */
INLINE bool window_step(tiles_grain_t *g, float fall_ratio, float steps, float *w0, float *w1) {
    float u0 = g->u, u1 = u0 + g->slope * steps;
    bool ends = false;
    if (g->slope > 0.0f) {
        if (u1 >= 1.0f) {
            u1 = 1.0f;
            g->slope = -g->slope * fall_ratio;
        }
    } else if (u1 <= 0.0f) {
        u1 = 0.0f;
        ends = true;
    }
    g->u = u1;
    *w0 = smooth(u0);
    *w1 = smooth(u1);
    return ends;
}

/* One wave grain's step into bl/br: its frame at its mip level (found
 * again only when the pitch moves), linear between table points (the 4x
 * copies: a cubic B-spline). */
INLINE void wave_grain(tiles_grain_t *g, const tiles_wt_bank_t *bank, float f, bool repitch, uint32_t len,
                       uint32_t w, uint32_t dw, int32_t *mix) {
    float fg = synth_clamp(f * __builtin_fabsf(g->ratio), 0.0f, 0.49f);
    if (repitch || g->level == LEVEL_UNSET) {
        uint32_t level = tiles_wt_level(fg);
        g->level = (uint8_t)level;
        g->fshift = (uint8_t)(32u - tiles_wt_level_bits(level) - 14u);
        g->src = &bank->data[tiles_wt_level_offset(level) * TILES_WT_FRAMES + g->frame];
    }
    uint32_t inc = (uint32_t)(fg * 4294967296.0f);
    inc = g->ratio < 0.0f ? 0u - inc : inc;
    const int16_t *src = g->src;
    const uint32_t fs = g->fshift;
    uint32_t ph = g->phase;
    if (g->level < TILES_WT_CUBIC_LEVELS) {
        /* the 4x copies: a cubic B-spline, as the wavetable voice reads them */
        for (uint32_t s = 0; s < len; s++) {
            uint32_t j = ph >> fs;
            const int16_t *q = src + (j >> 14) * TILES_WT_FRAMES;
            int32_t xm = q[-(int32_t)TILES_WT_FRAMES], x0 = q[0], x1 = q[TILES_WT_FRAMES], x2 = q[2u * TILES_WT_FRAMES];
            int32_t fr = (int32_t)(j & 0x3FFFu); /* Q14 */
            int32_t c0 = ((xm + 4 * x0 + x1) * 10923) >> 16; /* x 1/6 */
            int32_t c1 = (x1 - xm) >> 1;
            int32_t c2 = (xm + x1 - 2 * x0) >> 1;
            int32_t c3 = (((x2 - xm + 3 * (x0 - x1)) >> 1) * 10923) >> 15;
            int32_t y = ((c3 * fr) >> 14) + c2;
            y = ((y * fr) >> 14) + c1;
            y = ((y * fr) >> 14) + c0;
            int32_t x = y >> 2;
            int32_t *m = &mix[2u * s];
            m[0] = smlabb(x, (int32_t)w, m[0]);
            m[1] = smlabt(x, (int32_t)w, m[1]);
            w = sadd16(w, dw);
            ph += inc;
        }
        g->phase = ph;
        return;
    }
    UNROLL
    for (uint32_t s = 0; s < len; s++) {
        uint32_t j = ph >> fs;
        const int16_t *q = src + (j >> 14) * TILES_WT_FRAMES;
        int32_t x0 = q[0];
        int32_t x = (x0 + (((q[TILES_WT_FRAMES] - x0) * (int32_t)(j & 0x3FFFu)) >> 14)) >> 2;
        int32_t *m = &mix[2u * s];
        m[0] = smlabb(x, (int32_t)w, m[0]);
        m[1] = smlabt(x, (int32_t)w, m[1]);
        w = sadd16(w, dw);
        ph += inc;
    }
    g->phase = ph;
}

/* One tape grain's step: a grain about to leave the tape turns back
 * (a bend can push it past where it was placed). */
INLINE bool tape_grain(tiles_grain_t *g, const tiles_tape_t *t, uint32_t frames, float tape_step, float step_max, uint32_t len,
                       uint32_t w, uint32_t dw, int32_t *mix) {
    int32_t inc = (int32_t)(synth_clamp(g->ratio * tape_step, -step_max, step_max) * 65536.0f);
    const int32_t at = (int32_t)g->at, last = (int32_t)frames - 2;
    if (at < 0 || at > last) {
        return false; /* a shorter recording took its place */
    }
    int32_t end = at + (((int32_t)g->phase + (int32_t)len * inc) >> 16);
    if (end < 0 || end > last) {
        g->ratio = -g->ratio;
        inc = -inc;
        end = at + (((int32_t)g->phase + (int32_t)len * inc) >> 16);
        if (end < 0 || end > last) {
            return false;
        }
    }
    int32_t far = at + (((int32_t)g->phase + (int32_t)(len - 1u) * inc) >> 16);
    const int32_t from = far < at ? far : at;
    far = far < at ? at : far;
    int16_t room[TAPE_ROOM] __attribute__((aligned(4)));
    const int16_t *x = tiles_tape_read(t, &g->reader, (uint32_t)from, (uint32_t)(far - from) + 2u, room);
    uint32_t ph = ((uint32_t)(at - from) << 16) + g->phase;
    UNROLL
    for (uint32_t s = 0; s < len; s++) {
        const int16_t *q = &x[ph >> 16];
        int32_t y = (q[0] + (((q[1] - q[0]) * (int32_t)((ph & 0xFFFFu) >> 1)) >> 15)) >> 2;
        int32_t *m = &mix[2u * s];
        m[0] = smlabb(y, (int32_t)w, m[0]);
        m[1] = smlabt(y, (int32_t)w, m[1]);
        w = sadd16(w, dw);
        ph += (uint32_t)inc;
    }
    g->at = (uint32_t)end;
    g->phase = ph & 0xFFFFu;
    return true;
}

/* Both channels (the grains' integer mix, to float by `in_scale`) through
 * the filter, at the level's ramp, into l and r. */
INLINE void filter_run(tiles_grain_voice_t *v, int kind, const int32_t *mix, float in_scale, uint32_t len, float *l,
                       float *r, const ctrl_t *c) {
    const float a1 = v->svf.a1, a2 = v->svf.a2, a3 = v->svf.a3, k = v->svf.k;
    float l1 = v->svf.ic[0], l2 = v->svf.ic[1], r1 = v->right[0], r2 = v->right[1];
    float lvl = c->level_from;
    const float step = c->level_step;
    UNROLL
    for (uint32_t s = 0; s < len; s++) {
        l[s] += synth_svf_step_an(a1, a2, a3, k, &l1, &l2, (float)mix[2u * s] * in_scale, kind) * lvl;
        r[s] += synth_svf_step_an(a1, a2, a3, k, &r1, &r2, (float)mix[2u * s + 1u] * in_scale, kind) * lvl;
        lvl += step;
    }
    v->svf.ic[0] = l1;
    v->svf.ic[1] = l2;
    v->right[0] = r1;
    v->right[1] = r2;
}

void TILES_AUDIO_HOT(tiles_grain_voice_render)(tiles_grain_voice_t *v, const synth_patch_t *p,
                                               const synth_context_t *ctx, const synth_input_t *in,
                                               float *restrict l, float *restrict r, uint32_t n) {
    const tiles_grain_params_t *gp = p->grain;
    const bool tape = gp != NULL && gp->source == TILES_GRAIN_SRC_TAPE;
    const tiles_wt_bank_t *bank = ctx->banks[p->bank < TILES_WT_BANK_IDS ? p->bank : 0u];
    const tiles_tape_t *t = tape ? tiles_tape_find(gp->slot) : NULL;
    const uint32_t frames = t != NULL ? t->frames : 0u;
    const float unpack = t != NULL && t->channels == 0u ? ctx->unpack : 0.0f;
    /* One grain at 8x is more than some moments have: down to 4x at the least. */
    const float step_max = unpack > 0.0f ? synth_clamp(unpack * (1.0f / 3.0f), 0.5f * TAPE_STEP_MAX, TAPE_STEP_MAX) : TAPE_STEP_MAX;
    if (gp == NULL || (!tape && bank == NULL)) {
        v->amp.stage = SYNTH_ENV_IDLE; /* nothing to play: the voice ends */
        return;
    }
    /* The mix to float: the source's int16 scale; Q15 sides to Q14 gains. */
    const float in_scale = (!tape ? bank->gain : t != NULL ? t->gain * (1.0f / 32768.0f) : 0.0f) * MIX_TO_FLOAT;
    const float side_q14 = GAIN_ONE / 32767.0f;
    const float rise = 0.5f - 0.45f * synth_clamp(gp->skew, 0.0f, 1.0f);
    const float fall_ratio = rise / (1.0f - rise);
    const int kind = p->filter == SYNTH_FILTER_BP12 ? SYNTH_SVF_BP : p->filter == SYNTH_FILTER_HP12 ? SYNTH_SVF_HP
                                                                                                   : SYNTH_SVF_LP;
    /* Two control steps at a time (16 samples): the work done once a step,
     * the voice's and each grain's, then counts half as much. The
     * envelopes still step at the control rate. */
    int32_t mix[2u * 2u * SYNTH_CTRL];
    for (uint32_t base = 0; base < n;) {
        const uint32_t steps = n - base >= 2u * SYNTH_CTRL ? 2u : 1u;
        const uint32_t len = steps * SYNTH_CTRL;
        ctrl_t c;
        control(v, p, gp, ctx, in, tape, unpack, frames, steps, &c);
        const bool repitch = c.repitch;
        memset(mix, 0, 2u * len * sizeof(int32_t));
        bool any = false;
        ROLLED
        for (uint32_t i = 0; i < TILES_GRAIN_MAX; i++) {
            tiles_grain_t *g = &v->g[i];
            if (!g->on) {
                continue;
            }
            if (tape && frames < TAPE_MIN_FRAMES) {
                g->on = 0u; /* the recording went */
                continue;
            }
            any = true;
            float w0, w1;
            bool ends = window_step(g, fall_ratio, (float)steps, &w0, &w1);
            if (l == NULL) { /* unheard: it moves on */
                float by = synth_clamp(g->ratio * v->rate, tape ? -TAPE_STEP_MAX : -0.49f, tape ? TAPE_STEP_MAX : 0.49f);
                if (tape) {
                    int32_t to = (int32_t)g->phase + (int32_t)(by * 65536.0f) * (int32_t)len;
                    g->at += (uint32_t)(to >> 16);
                    g->phase = (uint32_t)to & 0xFFFFu;
                } else {
                    g->phase += (uint32_t)((int32_t)(by * 2147483648.0f) * 2) * len;
                    g->level = LEVEL_UNSET;
                }
                g->on = ends ? 0u : g->on;
                continue;
            }
            float sl = (float)g->gl * side_q14, sr = (float)g->gr * side_q14;
            float dw = (w1 - w0) * (steps == 2u ? 1.0f / (2.0f * SYNTH_CTRL) : 1.0f / (float)SYNTH_CTRL);
            uint32_t w = pack((int32_t)(w0 * sl + 0.5f), (int32_t)(w0 * sr + 0.5f));
            uint32_t dwp = pack((int32_t)__builtin_roundf(dw * sl), (int32_t)__builtin_roundf(dw * sr));
            bool ok = true;
            if (tape) {
                ok = tape_grain(g, t, frames, v->rate, step_max, len, w, dwp, mix);
            } else {
                wave_grain(g, bank, v->rate, repitch, len, w, dwp, mix);
            }
            if (ends || !ok) {
                g->on = 0u;
            }
        }
        /* Between grains, once the filter has rung out, nothing to add. */
        if (l != NULL && (any || __builtin_fabsf(v->svf.ic[0]) + __builtin_fabsf(v->svf.ic[1]) + __builtin_fabsf(v->right[0]) +
                           __builtin_fabsf(v->right[1]) > 1e-7f)) {
            filter_run(v, kind, mix, in_scale, len, &l[base], &r[base], &c);
        }
        base += len;
    }
}
