#include "synth_voice.h"

#include "audio_hot.h"

#include <string.h>

/* Pressure and slide arrive in steps; smoothed over ~8 ms (a step's share). */
#define INPUT_SMOOTH 0.2256f
/* Drift: a new target every ~0.7 s, approached slowly. */
#define DRIFT_SMOOTH 0.0006f
#define DRIFT_CHANCE 0.0002f
/* MIDI note 0 in cycles per sample: 440 Hz * 2^(-69/12) / 48 kHz. */
#define F_NOTE0 (440.0f * 0.018581361f / SYNTH_RATE)
/* Frame crossfade: Q24 ramp, read as Q14. */
#define FF_ONE 16777216.0f
/* Unison copies sum louder: keep a chord's level whatever the count. */
static const float k_unison_norm[SYNTH_UNISON_MAX + 1u] = {1.0f, 1.0f, 0.78f, 0.66f, 0.57f, 0.51f, 0.47f, 0.43f};

#define INLINE static inline __attribute__((always_inline))
/* Fully unrolled, a step's loops spill registers; by 2 is as fast. */
#define UNROLL _Pragma("GCC unroll 2")

/* Control steps a millisecond, and per second. */
#define STEP_MS ((float)SYNTH_CTRL * 1000.0f / SYNTH_RATE)
#define STEPS_PER_S (SYNTH_RATE / (float)SYNTH_CTRL)
/* A new drift target with this chance a step (one every ~0.7 s). */
#define DRIFT_STEP_CHANCE ((uint32_t)(DRIFT_CHANCE * (float)SYNTH_CTRL * 4294967296.0f))
/* Moves too small to hear wait until they add up: a tenth of a cent, and
 * as little of the cutoff. Working either out again costs as much as a few
 * unison copies, and a slow drift or LFO moves them every step. */
#define PITCH_MOVE 0.001f /* semitones */
#define CUTOFF_MOVE 0.001f /* octaves; and as much resonance */
/* A sounding note that moves to another mip level crossfades from the one
 * it left over this many control steps (16 samples): the levels differ by
 * a bright wave's top octave, a step heard as a pop (bubble's rise into
 * each note, ping's bend). */
#define XF_STEPS 2u
/* A held voice this quiet (-90 dB: a pluck that died away, a layer waiting
 * for pressure) makes no samples until it's heard again. */
#define SILENT 0.00003f
/* Never a pitch or cutoff: the first step works them out. */
#define UNSET (-1000.0f)
/* A voice's own cutoff and envelope times: +-0.03 octaves (2 %), +-3 %. */
#define VAR_OCT 0.03f
#define VAR_ENV 0.03f
/* What a sound's `loose` at 1 adds to them, and each oscillator's cents. */
#define LOOSE_OCT 0.25f
#define LOOSE_ENV 0.25f
#define LOOSE_CENTS 9.0f
/* A pulse's width stays off its silent ends; sync stays in the copies'
 * reach (a copy for every whole cycle of A in the note's). */
#define PULSE_MIN 0.03f
#define SYNC_MAX 7.0f
/* A supersaw (4+ copies), after Roland's (A. Szabo's measurements): the
 * copies' detune bunched toward the middle (spread^1.56: +-0.18, 0.53, 1
 * for seven, against his 0.18, 0.57, 1), the side copies at 0.8 of the
 * centre. No high-pass: the original's cleaned up its naive saws'
 * aliasing below the note, which band-limited tables don't have
 * (measured: a high-pass at the note cost 1-6 dB of body, nothing else). */
#define SSAW_CURVE 1.56f
#define SSAW_SIDE 0.8f

static float ms_coef(float ms) {
    if (ms <= 0.0f) {
        return 1.0f;
    }
    return 1.0f - expf(-STEP_MS / ms);
}

static uint32_t copies_of(const synth_patch_t *p) {
    return p->unison < 1u ? 1u : p->unison > SYNTH_UNISON_MAX ? SYNTH_UNISON_MAX : p->unison;
}

static uint32_t copies_with(const synth_patch_t *p, uint32_t cap) {
    uint32_t copies = copies_of(p);
    return cap != 0u && cap < copies ? cap : copies;
}

TILES_AUDIO_COLD void synth_voice_prepare(synth_ready_t *s, const synth_patch_t *patch, uint32_t copies_cap) {
    s->form = synth_patch_form(patch);
    uint32_t copies = s->form == SYNTH_FORM_SYNC ? 1u : copies_with(patch, copies_cap);
    s->copies = (uint8_t)copies;
    /* A supersaw's side copies quieter: the level kept by power. */
    float side = copies >= 4u ? SSAW_SIDE : 1.0f, power = 0.0f;
    for (uint32_t i = 0; i < copies; i++) {
        bool centre = (copies & 1u) != 0u && 2u * i + 1u == copies;
        power += centre ? 1.0f : side * side;
    }
    float norm_all = k_unison_norm[copies] * sqrtf((float)copies / power);
    for (uint32_t i = 0; i < SYNTH_UNISON_MAX; i++) {
        /* Up to 3: copies at -d, +d and 0 (the centre last: one copy
         * plays straight); more: a supersaw, bunched toward the middle. */
        float lin = copies >= 4u && i < copies ? -1.0f + 2.0f * (float)i / (float)(copies - 1u) : 0.0f;
        float spread = copies == 1u   ? 0.0f
                       : copies <= 3u ? (i == 0u ? -1.0f : i == 1u ? 1.0f : 0.0f)
                       : i < copies   ? (lin < 0.0f ? -1.0f : 1.0f) * powf(fabsf(lin), SSAW_CURVE)
                                      : 0.0f;
        s->ratio[i] = exp2f(spread * patch->detune_cents / 1200.0f);
        float pan = 0.5f + 0.5f * spread * patch->width;
        float norm = i >= copies ? 0.0f : spread == 0.0f || copies < 4u ? norm_all : norm_all * side;
        s->gain_l[i] = norm * sqrtf(1.0f - pan);
        s->gain_r[i] = norm * sqrtf(pan);
    }
    /* B's copies after A's: -d, +d, 0 like A's up to 3. */
    uint32_t bc = 0u;
    if (synth_patch_has_b(patch)) {
        bc = patch->b_unison < 1u ? 1u : patch->b_unison;
        bc = bc > SYNTH_B_UNISON_MAX ? SYNTH_B_UNISON_MAX : bc;
        bc = bc > SYNTH_UNISON_MAX - copies ? SYNTH_UNISON_MAX - copies : bc;
    }
    s->b_copies = (uint8_t)bc;
    float b_semis = patch->b_semis + patch->b_cents * 0.01f;
    for (uint32_t i = 0; i < bc; i++) {
        uint32_t u = copies + i;
        float spread = bc == 1u ? 0.0f : i == 0u ? -1.0f : i == 1u ? 1.0f : 0.0f;
        s->ratio[u] = exp2f((b_semis + spread * patch->b_detune_cents * 0.01f) / 12.0f);
        float pan = 0.5f + 0.5f * spread * patch->width;
        s->gain_l[u] = k_unison_norm[bc] * sqrtf(1.0f - pan);
        s->gain_r[u] = k_unison_norm[bc] * sqrtf(pan);
    }
    /* One copy each: the width sets A left and B right. */
    if (copies == 1u && bc == 1u && patch->width > 0.0f) {
        float pan = 0.5f - 0.35f * patch->width;
        s->gain_l[0] = s->gain_r[1] = sqrtf(1.0f - pan);
        s->gain_r[0] = s->gain_l[1] = sqrtf(pan);
    }
    s->wave_pos = synth_clamp(patch->wave, 0.0f, 1.0f) * (float)(TILES_WT_FRAMES - 1u);
    s->b_wave_pos = synth_clamp(patch->b_wave, 0.0f, 1.0f) * (float)(TILES_WT_FRAMES - 1u);
    s->route_dsts = 0u;
    for (uint32_t i = 0; synth_route_set(patch->routes, i); i++) {
        s->route_dsts |= patch->routes[i].dst < SYNTH_DST_COUNT ? (uint16_t)(1u << patch->routes[i].dst) : 0u;
    }
    s->lfo_used = patch->lfo_oct != 0.0f || patch->wave_lfo != 0.0f || patch->vibrato_cents != 0.0f ||
                  (s->form == SYNTH_FORM_PULSE && patch->pulse_lfo != 0);
    s->mod_used = patch->env_oct != 0.0f || patch->wave_env != 0.0f || patch->drive_env != 0.0f ||
                  patch->fold_env != 0.0f || patch->res_env != 0.0f ||
                  (s->form == SYNTH_FORM_PULSE && patch->pulse_env != 0) ||
                  (s->form == SYNTH_FORM_SYNC && patch->sync_env != 0);
    s->lfo2_used = patch->lfo2_oct != 0.0f || patch->lfo2_wave != 0.0f || patch->lfo2_cents != 0.0f ||
                   patch->lfo2_level != 0.0f || patch->pressure_gate != 0.0f;
    for (uint32_t i = 0; synth_route_set(patch->routes, i); i++) {
        uint8_t src = patch->routes[i].src;
        s->lfo_used |= src == SYNTH_SRC_LFO1;
        s->lfo2_used |= src == SYNTH_SRC_LFO2;
        s->mod_used |= src == SYNTH_SRC_MOD_ENV;
    }
    float rate = synth_lfo_rate(patch->lfo.rate);
    s->lfo_step = patch->lfo.synced ? 1.0f / (rate * STEPS_PER_S) : rate / STEPS_PER_S;
    s->lfo_delay_steps = (uint32_t)(patch->lfo.delay_ms / STEP_MS);
    float rate2 = synth_lfo_rate(patch->lfo2.rate);
    s->lfo2_step = patch->lfo2.synced ? 1.0f / (rate2 * STEPS_PER_S) : rate2 / STEPS_PER_S;
    s->glide_coef = ms_coef(patch->glide_ms);
    s->pitch_env_k = expf(-STEP_MS / (patch->pitch_env_ms > 1.0f ? patch->pitch_env_ms : 1.0f));
    s->patch = patch;
}

/* The decays' scale from the routes that are settled as a note starts. */
static __attribute__((noinline)) float ring_of(const synth_voice_t *v, const synth_input_t *in) {
    float oct = 0.0f;
    for (uint32_t i = 0; synth_route_set(v->patch->routes, i); i++) {
        const synth_route_t *rt = &v->patch->routes[i];
        if (rt->dst == SYNTH_DST_RING) {
            float src = rt->src == SYNTH_SRC_KEY        ? (in->note - 60.0f) * (1.0f / 12.0f)
                        : rt->src == SYNTH_SRC_VELOCITY ? in->velocity
                        : rt->src == SYNTH_SRC_RANDOM   ? v->random
                                                        : 0.0f;
            oct += src * (float)rt->amount * 0.001f;
        }
    }
    return synth_exp2(synth_clamp(oct, -5.0f, 3.0f));
}

void synth_voice_start(synth_voice_t *v, const synth_patch_t *patch, const synth_ready_t *ready, const synth_input_t *in,
                       uint32_t seed, bool legato) {
    /* A voice still sounding keeps its phases, filter and level: a retrigger
     * or a steal rises from where it is, without a click. */
    bool sounding = synth_voice_active(v) && v->patch == patch;
    legato = legato && sounding;
    v->patch = patch;
    synth_ready_t own;
    if (ready == NULL || ready->patch != patch || (!sounding && ready->form != SYNTH_FORM_SYNC && ready->copies != copies_with(patch, v->copies_cap))) {
        synth_voice_prepare(&own, patch, v->copies_cap);
        ready = &own;
    }
    if (!sounding) {
        v->rng = seed | 1u;
        v->copies = ready->copies;
        v->b_copies = ready->b_copies;
        v->form = ready->form;
        v->form_pos = UNSET;
        memcpy(v->ratio, ready->ratio, sizeof(v->ratio));
        memcpy(v->gain_l, ready->gain_l, sizeof(v->gain_l));
        memcpy(v->gain_r, ready->gain_r, sizeof(v->gain_r));
        for (uint32_t i = 0; i < SYNTH_UNISON_MAX; i++) {
            v->phase[i] = patch->phase_reset ? 0u : synth_rand(&v->rng);
        }
        v->b_wave_pos = ready->b_wave_pos;
        v->route_dsts = ready->route_dsts;
        v->random = v->route_dsts != 0u ? synth_rand_bipolar(&v->rng) : 0.0f;

        memset(&v->svf, 0, sizeof(v->svf));
        memset(&v->ladder, 0, sizeof(v->ladder));
        memset(v->right, 0, sizeof(v->right));
        memset(&v->hp, 0, sizeof(v->hp));
        memset(v->hp_right, 0, sizeof(v->hp_right));
        v->hp_oct = UNSET;
        memset(v->sat_x, 0, sizeof(v->sat_x));
        memset(v->fold_x, 0, sizeof(v->fold_x));
        v->semis = UNSET;
        v->oct = UNSET;
        v->rd[0].xf_left = 0u;
        v->rd[1].xf_left = 0u;
        v->lfo_used = ready->lfo_used;
        v->mod_used = ready->mod_used;
        v->lfo2_used = ready->lfo2_used;
        v->lfo_step = ready->lfo_step;
        v->lfo_delay_steps = ready->lfo_delay_steps;
        v->amp.value = 0.0f;
        v->mod.value = 0.0f;
        v->amp.stage = SYNTH_ENV_IDLE;
        v->mod.stage = SYNTH_ENV_IDLE;
        v->level = 0.0f;
        v->pressure_s = in->pressure;
        v->slide_s = in->slide;
        v->wave_pos = ready->wave_pos;
        v->drift = 0.0f;
        v->drift_target = 0.0f;
        v->lfo_phase = 0.0f;
        v->lfo_held = 0.0f;
        v->pitch = in->note;
        v->sub_phase = patch->phase_reset ? 0u : synth_rand(&v->rng);
        v->lfo2_step = ready->lfo2_step;
        v->lfo2_phase = 0.0f;
        v->lfo2_held = 0.0f;
        /* Its own cutoff (+-2 %) and envelope times (+-3 %): rich, not loose. */
        v->var_oct = synth_rand_bipolar(&v->rng) * VAR_OCT;
        v->var_env = 1.0f + synth_rand_bipolar(&v->rng) * VAR_ENV;
        if (patch->loose > 0) {
            const float loose = SYNTH_OF_SHARE(patch->loose);
            v->var_oct += synth_rand_bipolar(&v->rng) * loose * LOOSE_OCT;
            v->var_env += synth_rand_bipolar(&v->rng) * loose * LOOSE_ENV;
            /* A few cents: a straight line is within 0.02 of the power. */
            const float cents = loose * (LOOSE_CENTS * 0.693147f / 1200.0f);
            float a = 1.0f + synth_rand_bipolar(&v->rng) * cents, b = 1.0f + synth_rand_bipolar(&v->rng) * cents;
            for (uint32_t u = 0; u < (uint32_t)v->copies + v->b_copies; u++) {
                v->ratio[u] *= u < v->copies ? a : b;
            }
        }
        v->hand = 0.0f;
    }
    /* Glide on a legato step, or always in mono mode. */
    bool glide = legato || (sounding && patch->voice_mode == SYNTH_MONO);
    v->glide_coef = glide ? ready->glide_coef : 1.0f;
    if (!glide) {
        v->pitch = in->note;
    }
    v->oct_base = patch->velocity_oct * in->velocity;
    v->level_base = patch->level * (1.0f - patch->velocity_level + patch->velocity_level * in->velocity * in->velocity);
    synth_adsr_t amp = patch->amp, mod = patch->mod;
    float attack = v->var_env * synth_strike_attack(in->velocity);
    const float ring = v->var_env * ((v->route_dsts & (1u << SYNTH_DST_RING)) != 0u ? ring_of(v, in) : 1.0f);
    amp.attack_ms *= attack;
    amp.decay_ms *= ring;
    amp.release_ms *= v->var_env;
    mod.attack_ms *= attack;
    mod.decay_ms *= ring;
    mod.release_ms *= v->var_env;
    synth_env_start(&v->amp, &amp, !legato);
    synth_env_start(&v->mod, &mod, !legato);
    if (!legato) {
        v->elapsed_steps = 0;
        if (patch->lfo.retrigger) {
            v->lfo_phase = 0.0f;
        }
        if (patch->lfo2.retrigger) {
            v->lfo2_phase = 0.0f;
        }
        v->lfo_fade = patch->lfo.delay_ms > 0.0f ? 0.0f : 1.0f;
        v->strike = synth_strike_oct(in->velocity);
        v->pitch_env = patch->pitch_env_semis;
        v->pitch_env_k = ready->pitch_env_k;
    }
}

/* Pressure on a held note's envelope: over 0 it brings back what died
 * away, under 0 the note waits for it. */
INLINE float held_level(float amp, float hold, float pressure) {
    return hold > 0.0f ? amp + (1.0f - amp) * hold * pressure : amp * (1.0f + hold * (1.0f - pressure));
}

/* The envelope takes over from the level pressure was holding. */
TILES_AUDIO_COLD static void let_go(synth_voice_t *v) {
    if (v->patch != NULL && v->patch->pressure_hold != 0.0f && v->amp.stage != SYNTH_ENV_IDLE &&
        v->amp.stage != SYNTH_ENV_RELEASE) {
        v->amp.value = held_level(v->amp.value, v->patch->pressure_hold, v->pressure_s);
    }
}

TILES_AUDIO_COLD void synth_voice_release(synth_voice_t *v, float lift) {
    let_go(v);
    float tail = synth_lift_tail(lift);
    synth_env_release_scaled(&v->amp, tail);
    synth_env_release_scaled(&v->mod, tail);
}

/* What one control step hands its SYNTH_CTRL samples. */
typedef struct {
    const int16_t *table; /* the mip level, at the first of two frames */
    uint32_t fshift;      /* the mip level's */
    int32_t ff, ff_step;  /* the second frame's share, Q24 */
    float level_from, level_step;
    float mix;            /* B's share 0..1 */
    float form_from, form_to; /* A's pulse width or sync ratio across the step */
} ctrl_t;

/* An oscillator's mip level for its top frequency; a hop while it sounds
 * fades the level it left out. */
INLINE void read_level(const synth_voice_t *v, synth_wt_read_t *rd, float f_max) {
    uint32_t level = tiles_wt_level(f_max);
    uint32_t offset = tiles_wt_level_offset(level) * TILES_WT_FRAMES;
    if (offset != rd->table_offset && v->level > SILENT) {
        rd->xf_offset = rd->table_offset;
        rd->xf_fshift = rd->fshift;
        rd->xf_left = XF_STEPS;
    }
    rd->fshift = (uint8_t)(32u - tiles_wt_level_bits(level) - 14u);
    rd->table_offset = offset;
}

/* The frame pair holding the step's middle; the share ramps across it (a
 * step crossing a frame edge rounds at the edge). `wave` in frames. */
INLINE void frames(float *pos, float wave, const tiles_wt_bank_t *bank, const synth_wt_read_t *rd, ctrl_t *c) {
    float from = *pos;
    *pos = wave;
    int32_t fi = (int32_t)(0.5f * (from + wave));
    fi = fi > (int32_t)TILES_WT_FRAMES - 2 ? (int32_t)TILES_WT_FRAMES - 2 : fi;
    float a = synth_clamp(from - (float)fi, 0.0f, 1.0f);
    float b = synth_clamp(wave - (float)fi, 0.0f, 1.0f);
    c->ff = (int32_t)(a * FF_ONE);
    c->ff_step = (int32_t)((b - a) * (FF_ONE / (float)SYNTH_CTRL));
    c->table = &bank->data[rd->table_offset + (uint32_t)fi];
    c->fshift = rd->fshift;
}

/* The routes: each source times its amount onto its destination. */
static __attribute__((noinline)) void route(const synth_voice_t *v, const synth_input_t *in, float pressure,
                                            float slide, float lfo, float lfo2, float mod, float amp, float *md) {
    for (uint32_t d = 0; d < SYNTH_DST_COUNT; d++) {
        md[d] = 0.0f;
    }
    if (v->route_dsts == 0u) {
        return;
    }
    const float src[SYNTH_SRC_COUNT] = {
        [SYNTH_SRC_VELOCITY] = in->velocity, [SYNTH_SRC_PRESSURE] = pressure, [SYNTH_SRC_TILT] = slide,
        [SYNTH_SRC_BEND] = in->bend,         [SYNTH_SRC_LFO1] = lfo,          [SYNTH_SRC_LFO2] = lfo2,
        [SYNTH_SRC_MOD_ENV] = mod,           [SYNTH_SRC_AMP_ENV] = amp,       [SYNTH_SRC_MOTION] = in->motion,
        [SYNTH_SRC_RANDOM] = v->random,      [SYNTH_SRC_KEY] = (v->pitch - 60.0f) * (1.0f / 12.0f),
    };
    for (uint32_t i = 0; synth_route_set(v->patch->routes, i); i++) {
        const synth_route_t *rt = &v->patch->routes[i];
        if (rt->src < SYNTH_SRC_COUNT && rt->dst < SYNTH_DST_COUNT) {
            md[rt->dst] += src[rt->src] * (float)rt->amount * 0.001f;
        }
    }
}

/* Where the pulse's width or sync's ratio goes this step. */
static __attribute__((noinline)) void form_step(synth_voice_t *v, ctrl_t *c, float lfo, float mod, float pressure,
                                                float slide) {
    const synth_patch_t *p = v->patch;
    float to;
    if (v->form == SYNTH_FORM_PULSE) {
        to = SYNTH_OF_SHARE((float)p->pulse + (float)p->pulse_lfo * lfo + (float)p->pulse_env * mod);
        to = synth_clamp(to, PULSE_MIN, 1.0f - PULSE_MIN);
    } else {
        to = SYNTH_OF_STEPS((float)p->sync + (float)p->sync_env * mod + (float)p->sync_pressure * pressure +
                            (float)p->sync_slide * slide);
        to = synth_clamp(synth_exp2(to * (1.0f / 12.0f)), 1.0f, SYNC_MAX);
    }
    c->form_from = v->form_pos > 0.0f ? v->form_pos : to;
    c->form_to = to;
    v->form_pos = to;
}

/* Envelopes, LFO, pitch, wave position, filter and level for the next
 * SYNTH_CTRL samples. Pitch and cutoff are worked out again only when
 * they move; nothing here divides. */
INLINE void control(synth_voice_t *v, const synth_context_t *ctx, const synth_input_t *in,
                    const tiles_wt_bank_t *bank, uint32_t copies, ctrl_t *c, const tiles_wt_bank_t *bank_b,
                    ctrl_t *cb) {
    const synth_patch_t *p = v->patch;
    float pressure = v->pressure_s + (in->pressure - v->pressure_s) * INPUT_SMOOTH;
    float slide = v->slide_s + (in->slide - v->slide_s) * INPUT_SMOOTH;
    v->pressure_s = pressure;
    v->slide_s = slide;
    float amp = synth_env_step(&v->amp);
    if (p->pressure_hold != 0.0f && v->amp.stage != SYNTH_ENV_RELEASE) {
        amp = held_level(amp, p->pressure_hold, pressure);
    }
    float mod = v->mod_used ? synth_env_step(&v->mod) : 0.0f;

    float lfo = 0.0f;
    if (v->lfo_used) {
        float step = p->lfo.synced ? ctx->beats_per_second * v->lfo_step : v->lfo_step;
        v->lfo_phase += p->pressure_rate != 0.0f ? step * synth_press_rate(p->pressure_rate * pressure, p->lfo.synced) : step;
        if (v->lfo_phase >= 1.0f) {
            v->lfo_phase -= floorf(v->lfo_phase);
            v->lfo_held = synth_rand_bipolar(&v->rng);
        }
        if (v->lfo_fade < 1.0f && v->elapsed_steps >= v->lfo_delay_steps) {
            v->lfo_fade = synth_clamp(v->lfo_fade + STEP_MS * (1.0f / 40.0f), 0.0f, 1.0f); /* ~40 ms fade in */
        }
        lfo = synth_lfo_shape(p->lfo.shape, v->lfo_phase, v->lfo_held) * v->lfo_fade;
    }
    v->elapsed_steps++;
    float lfo2 = 0.0f;
    if (v->lfo2_used) {
        v->lfo2_phase += p->lfo2.synced ? ctx->beats_per_second * v->lfo2_step : v->lfo2_step;
        if (v->lfo2_phase >= 1.0f) {
            v->lfo2_phase -= floorf(v->lfo2_phase);
            v->lfo2_held = synth_rand_bipolar(&v->rng);
        }
        lfo2 = synth_lfo_shape(p->lfo2.shape, v->lfo2_phase, v->lfo2_held);
    }

    /* The routes (the companion app's), onto md[] by destination. */
    float md[SYNTH_DST_COUNT];
    route(v, in, pressure, slide, lfo, lfo2, mod, amp, md);

    /* Pitch: glide, pitch envelope, vibrato (wider with pressure, giving
     * way to the player's own), drift. */
    float moved = in->note - v->pitch;
    v->pitch += moved * v->glide_coef;
    float semis = v->pitch;
    if (p->vibrato_cents != 0.0f) {
        synth_hand_follow(&v->hand, moved, STEP_MS * 0.001f);
        semis += p->vibrato_cents * 0.01f * lfo * synth_vibrato_pressure(pressure) * synth_hand_yield(v->hand);
    }
    if (v->lfo2_used) {
        semis += p->lfo2_cents * 0.01f * lfo2;
    }
    semis += md[SYNTH_DST_PITCH];
    float b_off = 0.0f; /* of A's movement, what B doesn't take */
    if (v->pitch_env != 0.0f) {
        semis += v->pitch_env;
        b_off = p->pitch_env_a ? -v->pitch_env : 0.0f;
        v->pitch_env = __builtin_fabsf(v->pitch_env) > 0.001f ? v->pitch_env * v->pitch_env_k : 0.0f;
    }
    if (p->drift_cents > 0.0f) {
        if (synth_rand(&v->rng) < DRIFT_STEP_CHANCE) {
            v->drift_target = synth_rand_bipolar(&v->rng) * p->drift_cents * 0.01f;
        }
        v->drift += (v->drift_target - v->drift) * (DRIFT_SMOOTH * (float)SYNTH_CTRL);
        semis += v->drift;
        b_off -= p->loose > 0 ? 2.0f * v->drift : 0.0f; /* a loose sound's two wander apart */
    }
    if (__builtin_fabsf(semis - v->semis) > PITCH_MOVE) {
        v->semis = semis;
        float f = F_NOTE0 * synth_exp2(semis * (1.0f / 12.0f));
        float f_max = 0.0f, fb_max = 0.0f;
        for (uint32_t u = 0; u < copies; u++) {
            float fu = synth_clamp(f * v->ratio[u], 0.0f, 0.49f);
            v->inc[u] = (uint32_t)(fu * 4294967296.0f);
            f_max = fu > f_max ? fu : f_max;
        }
        float fb = b_off != 0.0f && v->b_copies != 0u ? F_NOTE0 * synth_exp2((semis + b_off) * (1.0f / 12.0f)) : f;
        for (uint32_t u = copies; u < copies + v->b_copies; u++) {
            float fu = synth_clamp(fb * v->ratio[u], 0.0f, 0.49f);
            v->inc[u] = (uint32_t)(fu * 4294967296.0f);
            fb_max = fu > fb_max ? fu : fb_max;
        }
        read_level(v, &v->rd[0], f_max); /* the top copy decides */
        if (v->b_copies != 0u) {
            read_level(v, &v->rd[1], fb_max);
        }
        if (p->sub > 0.0f) {
            float fs = synth_clamp(0.5f * f, 0.0f, 0.49f);
            uint32_t sub_level = tiles_wt_level(fs);
            v->sub_inc = (uint32_t)(fs * 4294967296.0f);
            v->sub_fshift = 32u - tiles_wt_level_bits(sub_level) - 14u;
            v->sub_offset = tiles_wt_level_offset(sub_level) * TILES_WT_FRAMES;
        }
    }

    /* A's pulse width, or how many of its cycles sync fits in the note's. */
    if (v->form != SYNTH_FORM_PLAIN) {
        form_step(v, c, lfo, mod, pressure, slide);
    }

    /* Wave position; B's from its own place, taking its share of A's moves. */
    float wave = p->wave + p->wave_pressure * pressure + p->wave_slide * slide + p->wave_env * mod + p->wave_lfo * lfo;
    if (v->lfo2_used) {
        wave += p->lfo2_wave * lfo2;
    }
    /* The morph (Macro 2, or the tilt on a layer) moves through the table. */
    wave += md[SYNTH_DST_WAVE] + 0.5f * (in->macro + md[SYNTH_DST_MORPH]);
    if (bank_b != NULL) {
        float bw = p->b_wave + p->b_follow * (wave - p->wave) + md[SYNTH_DST_WAVE_B];
        frames(&v->b_wave_pos, synth_clamp(bw, 0.0f, 1.0f) * (float)(TILES_WT_FRAMES - 1u), bank_b, &v->rd[1], cb);
    }
    frames(&v->wave_pos, synth_clamp(wave, 0.0f, 1.0f) * (float)(TILES_WT_FRAMES - 1u), bank, &v->rd[0], c);
    c->mix = v->b_copies != 0u ? synth_clamp(p->mix + p->mix_pressure * pressure + p->mix_slide * slide +
                                                 md[SYNTH_DST_MIX], 0.0f, 1.0f)
                               : 0.0f;

    /* Filter */
    float oct = v->var_oct + v->oct_base + v->strike + p->env_oct * mod + p->pressure_oct * pressure +
                p->slide_oct * slide + p->lfo_oct * lfo + p->key_track * (1.0f / 12.0f) * (semis - 60.0f);
    if (v->lfo2_used) {
        oct += p->lfo2_oct * lfo2;
    }
    oct += md[SYNTH_DST_CUTOFF];
    float res = p->resonance;
    if (p->res_env != 0.0f || p->pressure_res != 0.0f || md[SYNTH_DST_RESONANCE] != 0.0f) {
        res = synth_clamp(res + p->res_env * mod + p->pressure_res * pressure + md[SYNTH_DST_RESONANCE], 0.0f, 1.0f);
    }
    /* Faded out, the strike stops moving the cutoff (each move costs a set-up). */
    v->strike = __builtin_fabsf(v->strike) > 0.01f ? v->strike * (1.0f - STEP_MS / SYNTH_STRIKE_MS) : 0.0f;
    if (__builtin_fabsf(oct - v->oct) > CUTOFF_MOVE || __builtin_fabsf(res - v->res) > CUTOFF_MOVE) {
        v->oct = oct;
        v->res = res;
        float cutoff = synth_clamp(p->cutoff_hz * synth_exp2(synth_clamp(oct, -12.0f, 12.0f)), 20.0f, 20000.0f);
        if (p->filter == SYNTH_FILTER_LADDER24) {
            synth_ladder_set(&v->ladder, cutoff, res);
        } else {
            synth_svf_set(&v->svf, cutoff, res);
        }
    }
    if (p->hp_hz > 0.0f) {
        float hp_oct = p->hp_follow * oct;
        if (__builtin_fabsf(hp_oct - v->hp_oct) > CUTOFF_MOVE) {
            v->hp_oct = hp_oct;
            float hz = synth_clamp(p->hp_hz * synth_exp2(synth_clamp(hp_oct, -12.0f, 12.0f)), 20.0f, 20000.0f);
            synth_svf_set(&v->hp, hz, p->hp_resonance);
        }
    }
    v->drive_now =
        synth_clamp(p->drive + p->drive_env * mod + p->pressure_drive * pressure + md[SYNTH_DST_DRIVE], 0.0f, 8.0f);
    v->fold_now = synth_clamp(p->fold + p->fold_env * mod + p->pressure_fold * pressure + md[SYNTH_DST_FOLD], 0.0f, 1.0f);

    v->feel_now = md[SYNTH_DST_FEEL];

    /* Level: envelope, velocity, pressure. */
    float target = amp * v->level_base * (1.0f + p->pressure_level * pressure);
    if (md[SYNTH_DST_LEVEL] != 0.0f) {
        target *= synth_clamp(1.0f + md[SYNTH_DST_LEVEL], 0.0f, 4.0f);
    }
    if (v->lfo2_used) {
        float depth = p->pressure_gate != 0.0f ? synth_clamp(p->lfo2_level + p->pressure_gate * pressure, 0.0f, 1.0f)
                                               : p->lfo2_level;
        target *= 1.0f - depth * (0.5f - 0.5f * lfo2);
    }
    c->level_from = v->level;
    c->level_step = (target - v->level) * (1.0f / (float)SYNTH_CTRL);
    v->level = target;
}

/* The DSP extension's dual 16-bit multiply-add and high-word multiplies;
 * the same in C for the computer. */
#if defined(__ARM_FEATURE_DSP)
INLINE int32_t smuad(uint32_t a, uint32_t b) {
    int32_t r;
    __asm("smuad %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}
INLINE int32_t smmul(int32_t a, int32_t b) {
    int32_t r;
    __asm("smmul %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}
INLINE int32_t smmla(int32_t a, int32_t b, int32_t acc) {
    int32_t r;
    __asm("smmla %0, %1, %2, %3" : "=r"(r) : "r"(a), "r"(b), "r"(acc));
    return r;
}
#else
INLINE int32_t smuad(uint32_t a, uint32_t b) {
    return (int16_t)a * (int16_t)b + (int16_t)(a >> 16) * (int16_t)(b >> 16);
}
INLINE int32_t smmul(int32_t a, int32_t b) {
    return (int32_t)(((int64_t)a * b) >> 32);
}
INLINE int32_t smmla(int32_t a, int32_t b, int32_t acc) {
    return acc + smmul(a, b);
}
#endif

/* Both frames' samples at one table point (unaligned for odd frames: one
 * load still). */
INLINE uint32_t frame_pair(const int16_t *q) {
    uint32_t w;
    __builtin_memcpy(&w, q, sizeof(w));
    return w;
}

/* One copy's sample at phase ph: the frames crossfaded by SMUAD with
 * weights w, then a cubic B-spline through four table points (a single
 * copy, every level; the sub): its images fall as sinc^4 (the table holds
 * each harmonic over the spline's own droop, wavetable.c). Q14. y = c0 + c1 t + c2 t^2 + c3 t^3 by
 * Horner, each step one SMMLA: the coefficients are taken at 1/2, 1/4 and
 * 1/8 so the halving SMMUL does is the scale they need. */
INLINE int32_t read_copy3(const int16_t *t, uint32_t fs, uint32_t ph, uint32_t w) {
    uint32_t j = ph >> fs;
    const int16_t *q = t + (j >> 14) * TILES_WT_FRAMES;
    int32_t xm = smuad(frame_pair(q - TILES_WT_FRAMES), w);
    int32_t x0 = smuad(frame_pair(q), w);
    int32_t x1 = smuad(frame_pair(q + TILES_WT_FRAMES), w);
    int32_t x2 = smuad(frame_pair(q + 2u * TILES_WT_FRAMES), w);
    int32_t fr = (int32_t)((j & 0x3FFFu) << 17); /* t, Q31 */
    int32_t c3 = smmul(x2 - xm, 715827883) + ((x0 - x1) >> 1);                  /* (x2-xm)/6 + (x0-x1)/2 */
    int32_t c2h = (((xm >> 1) + (x1 >> 1)) - x0) >> 1;                         /* ((xm+x1)/2 - x0) / 2 */
    int32_t c1q = (x1 - xm) >> 3;                                              /* (x1-xm)/2 / 4 */
    int32_t c0e = smmla(x0, 357913941, smmul(xm + x1, 89478485));              /* (xm+4x0+x1)/6 / 8 */
    int32_t y = smmla(c3, fr, c2h);
    y = smmla(y, fr, c1q);
    y = smmla(y, fr, c0e);
    return (int32_t)((uint32_t)y << 3);
}

/* A quadratic B-spline through three points, for unison's copies at every
 * level: images fall as sinc^3 (the 8x copies' top harmonic's -51 dB; its
 * droop a little under the cubic's the tables hold: +0.9 dB at the top).
 * Half a table point ahead: the same for every copy. The linear read the
 * shorter copies had let images through at -55 dB (a saw, three copies at
 * C8; -43 the hard bank's), now -78 and -70; the cubic would cost ~20 %
 * more for ~-80 at C3-C4, where this keeps -67. */
INLINE int32_t read_copy2(const int16_t *t, uint32_t fs, uint32_t ph, uint32_t w) {
    uint32_t j = ph >> fs;
    const int16_t *q = t + (j >> 14) * TILES_WT_FRAMES;
    int32_t x0 = smuad(frame_pair(q), w);
    int32_t x1 = smuad(frame_pair(q + TILES_WT_FRAMES), w);
    int32_t x2 = smuad(frame_pair(q + 2u * TILES_WT_FRAMES), w);
    int32_t fr = (int32_t)((j & 0x3FFFu) << 17); /* t, Q31 */
    int32_t c2 = ((x0 >> 1) + (x2 >> 1)) - x1;                  /* (x0+x2)/2 - x1 */
    int32_t y = smmla(c2, fr, (x1 - x0) >> 1);                  /* (c2 t + c1) / 2 */
    y = smmla(y, fr, ((x0 >> 1) + (x1 >> 1)) >> 2);             /* (y t + c0) / 4 */
    return (int32_t)((uint32_t)y << 2);
}

INLINE int32_t read_wide(const int16_t *t, uint32_t fs, uint32_t ph, uint32_t w, const bool spline) {
    (void)spline;
    return read_copy2(t, fs, ph, w);
}

INLINE int32_t read_copies(const int16_t *t, uint32_t fs, uint32_t ph, uint32_t w, const bool spline,
                           const uint32_t copies) {
    return copies == 1u ? read_copy3(t, fs, ph, w) : read_wide(t, fs, ph, w, spline);
}

/* Every copy's step in one loop, sums in registers, into al (and ar).
 * Spread copies are summed at Q31 gains (Q14 samples times gain / 2);
 * copies not spread share one gain, applied later: Q14 samples summed. */
INLINE void osc(synth_voice_t *v, const ctrl_t *c, const int32_t *gl, const int32_t *gr, const uint32_t base,
                const uint32_t copies, const bool gained, const bool stereo, const bool accumulate, int32_t *al,
                int32_t *ar, const bool cubic) {
    const int16_t *t = c->table;
    const uint32_t fs = c->fshift;
    uint32_t p0 = v->phase[base], p1 = copies > 1u ? v->phase[base + 1u] : 0u,
             p2 = copies > 2u ? v->phase[base + 2u] : 0u;
    const uint32_t i0 = v->inc[base], i1 = copies > 1u ? v->inc[base + 1u] : 0u,
                   i2 = copies > 2u ? v->inc[base + 2u] : 0u;
    gl += base;
    gr += base;
    int32_t ffa = c->ff;
    const int32_t ffs = c->ff_step;
    UNROLL
    for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
        /* The second frame's share Q14 in the top half, the first's below. */
        uint32_t w = 16384u + (uint32_t)(ffa >> 10) * 65535u;
        int32_t x = read_copies(t, fs, p0, w, cubic, copies);
        int32_t sl = gained ? smmul(x, gl[0]) : x;
        int32_t sr = stereo ? smmul(x, gr[0]) : 0;
        if (copies > 1u) {
            x = read_copies(t, fs, p1, w, cubic, copies);
            sl = gained ? smmla(x, gl[1], sl) : sl + x;
            sr = stereo ? smmla(x, gr[1], sr) : 0;
        }
        if (copies > 2u) {
            x = read_copies(t, fs, p2, w, cubic, copies);
            sl = gained ? smmla(x, gl[2], sl) : sl + x;
            sr = stereo ? smmla(x, gr[2], sr) : 0;
        }
        al[s] = accumulate ? al[s] + sl : sl;
        if (stereo) {
            ar[s] = accumulate ? ar[s] + sr : sr;
        }
        p0 += i0;
        p1 += i1;
        p2 += i2;
        ffa += ffs;
    }
    v->phase[base] = p0;
    if (copies > 1u) {
        v->phase[base + 1u] = p1;
    }
    if (copies > 2u) {
        v->phase[base + 2u] = p2;
    }
}

/* 4-7 copies (a supersaw): three at a time, then one at a time, each added
 * in through its gains; the frame weights worked out once a step. One loop
 * for every count: specialised like the 1-3 copy loops, eleven copies of
 * it cost ~4 KB of RAM. Integer sums: the grouping doesn't change a bit. */
INLINE void osc_wide_body(synth_voice_t *v, const ctrl_t *c, const int32_t *gl, const int32_t *gr, uint32_t base,
                          uint32_t copies, bool stereo, bool acc, int32_t *al, int32_t *ar, const bool cubic) {
    const int16_t *t = c->table;
    const uint32_t fs = c->fshift;
    uint32_t wt[SYNTH_CTRL];
    int32_t ffa = c->ff;
    for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
        if (!acc) {
            al[s] = 0;
            ar[s] = 0;
        }
        wt[s] = 16384u + (uint32_t)(ffa >> 10) * 65535u;
        ffa += c->ff_step;
    }
    const uint32_t end = base + copies;
    uint32_t u = base;
    for (; u + 3u <= end; u += 3u) {
        uint32_t p0 = v->phase[u], p1 = v->phase[u + 1u], p2 = v->phase[u + 2u];
        const uint32_t i0 = v->inc[u], i1 = v->inc[u + 1u], i2 = v->inc[u + 2u];
        const int32_t l0 = gl[u], l1 = gl[u + 1u], l2 = gl[u + 2u];
        const int32_t r0 = gr[u], r1 = gr[u + 1u], r2 = gr[u + 2u];
        for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
            const uint32_t w = wt[s];
            int32_t x0 = read_wide(t, fs, p0, w, cubic), x1 = read_wide(t, fs, p1, w, cubic), x2 = read_wide(t, fs, p2, w, cubic);
            al[s] = smmla(x2, l2, smmla(x1, l1, smmla(x0, l0, al[s])));
            if (stereo) {
                ar[s] = smmla(x2, r2, smmla(x1, r1, smmla(x0, r0, ar[s])));
            }
            p0 += i0;
            p1 += i1;
            p2 += i2;
        }
        v->phase[u] = p0;
        v->phase[u + 1u] = p1;
        v->phase[u + 2u] = p2;
    }
    for (; u < end; u++) {
        uint32_t ph = v->phase[u];
        const uint32_t inc = v->inc[u];
        const int32_t g_l = gl[u], g_r = gr[u];
        UNROLL
        for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
            int32_t x = read_wide(t, fs, ph, wt[s], cubic);
            al[s] = smmla(x, g_l, al[s]);
            if (stereo) {
                ar[s] = smmla(x, g_r, ar[s]);
            }
            ph += inc;
        }
        v->phase[u] = ph;
    }
}

/* Copies base.. through their gains (A's supersaw; either oscillator of a
 * sound with B, read quadratically), added in with `acc`. */
static __attribute__((noinline)) void osc_wide3(synth_voice_t *v, const ctrl_t *c, const int32_t *gl,
                                                const int32_t *gr, uint32_t base, uint32_t copies, bool stereo,
                                                bool acc, int32_t *al, int32_t *ar) {
    osc_wide_body(v, c, gl, gr, base, copies, stereo, acc, al, ar, true);
}

/* One copy through its gains, read with the cubic (an oscillator of a
 * sound with B), added in with `acc`. */
static __attribute__((noinline)) void osc_one(synth_voice_t *v, const ctrl_t *c, int32_t g_l, int32_t g_r,
                                              uint32_t u, bool stereo, bool acc, int32_t *al, int32_t *ar) {
    const int16_t *t = c->table;
    const uint32_t fs = c->fshift, inc = v->inc[u];
    uint32_t ph = v->phase[u];
    int32_t ffa = c->ff;
    UNROLL
    for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
        int32_t x = read_copy3(t, fs, ph, 16384u + (uint32_t)(ffa >> 10) * 65535u);
        al[s] = acc ? smmla(x, g_l, al[s]) : smmul(x, g_l);
        if (stereo) {
            ar[s] = acc ? smmla(x, g_r, ar[s]) : smmul(x, g_r);
        }
        ph += inc;
        ffa += c->ff_step;
    }
    v->phase[u] = ph;
}

/* Turns (0..1) as a phase; one whole turn is none. */
INLINE uint32_t turns(float t) {
    return (uint32_t)(int64_t)(t * 4294967296.0f);
}

/* One read of A's wave, its gain ramping from g0 to g1 (of g_l, g_r),
 * added in: the building block of a form. Both sides always: a mono
 * voice's right is dropped, for half the code in RAM. */
static __attribute__((noinline)) void osc_ramp(const ctrl_t *c, uint32_t ph, uint32_t inc, float g0, float g1,
                                               int32_t g_l, int32_t g_r, int32_t *al, int32_t *ar) {
    const int16_t *t = c->table;
    const uint32_t fs = c->fshift;
    int32_t ffa = c->ff;
    int32_t gl = (int32_t)(g0 * (float)g_l), gr = (int32_t)(g0 * (float)g_r);
    const float k = (g1 - g0) * (1.0f / (float)SYNTH_CTRL);
    const int32_t sl = (int32_t)(k * (float)g_l), sr = (int32_t)(k * (float)g_r);
    for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
        int32_t x = read_copy3(t, fs, ph, 16384u + (uint32_t)(ffa >> 10) * 65535u);
        al[s] = smmla(x, gl, al[s]);
        ar[s] = smmla(x, gr, ar[s]);
        gl += sl;
        gr += sr;
        ph += inc;
        ffa += c->ff_step;
    }
}

/* A's form in band-limited reads at the note's own pitch, so neither
 * aliases. A pulse is a saw less the same saw `width` later. A hard-synced
 * saw of ratio r falls by 1 at every k/r of the note's cycle, and by what
 * is left of r where the cycle ends: a saw shifted to each fall, weighted
 * by its height. Both are continuous in r. */
static __attribute__((noinline)) void osc_form(synth_voice_t *v, const ctrl_t *c, const int32_t *gl,
                                               const int32_t *gr, uint32_t copies, int32_t *al, int32_t *ar) {
    memset(al, 0, SYNTH_CTRL * sizeof(int32_t));
    memset(ar, 0, SYNTH_CTRL * sizeof(int32_t));
    const float from = c->form_from, to = c->form_to;
    if (v->form == SYNTH_FORM_PULSE) {
        const uint32_t w0 = turns(from);
        const uint32_t ws = (uint32_t)((int32_t)(turns(to) - w0) / (int32_t)SYNTH_CTRL);
        for (uint32_t u = 0; u < copies; u++) {
            osc_ramp(c, v->phase[u], v->inc[u], 1.0f, 1.0f, gl[u], gr[u], al, ar);
            osc_ramp(c, v->phase[u] + w0, v->inc[u] + ws, -1.0f, -1.0f, gl[u], gr[u], al, ar);
            v->phase[u] += v->inc[u] * SYNTH_CTRL;
        }
        return;
    }
    const float inv0 = 1.0f / from, inv1 = 1.0f / to;
    for (float k = 1.0f; k < from + 1.0f || k < to + 1.0f; k += 1.0f) {
        const uint32_t o0 = turns(synth_clamp(k * inv0, 0.0f, 1.0f));
        const int32_t move = (int32_t)(turns(synth_clamp(k * inv1, 0.0f, 1.0f)) - o0);
        osc_ramp(c, v->phase[0] - o0, v->inc[0] - (uint32_t)(move / (int32_t)SYNTH_CTRL),
                 synth_clamp(from - k + 1.0f, 0.0f, 1.0f), synth_clamp(to - k + 1.0f, 0.0f, 1.0f), gl[0], gr[0], al, ar);
    }
    v->phase[0] += v->inc[0] * SYNTH_CTRL;
}

/* A's one copy and B's in one loop, each through its gains (the mix in
 * them): the common sound with B, at the cost of a second read. */
static __attribute__((noinline)) void osc_two(synth_voice_t *v, const ctrl_t *ca, const ctrl_t *cb, int32_t gal,
                                              int32_t gar, int32_t gbl, int32_t gbr, bool stereo, int32_t *al,
                                              int32_t *ar) {
    const int16_t *ta = ca->table, *tb = cb->table;
    const uint32_t fa = ca->fshift, fb = cb->fshift, ia = v->inc[0], ib = v->inc[1];
    uint32_t pa = v->phase[0], pb = v->phase[1];
    int32_t ffa = ca->ff, ffb = cb->ff;
    for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
        int32_t xa = read_copy3(ta, fa, pa, 16384u + (uint32_t)(ffa >> 10) * 65535u);
        int32_t xb = read_copy3(tb, fb, pb, 16384u + (uint32_t)(ffb >> 10) * 65535u);
        al[s] = smmla(xb, gbl, smmul(xa, gal));
        if (stereo) {
            ar[s] = smmla(xb, gbr, smmul(xa, gar));
        }
        pa += ia;
        pb += ib;
        ffa += ca->ff_step;
        ffb += cb->ff_step;
    }
    v->phase[0] = pa;
    v->phase[1] = pb;
}

/* The sub (a CLASSIC frame an octave down, its own mip level) and white
 * noise into the filter's input, after the drive: a clean low end. */
INLINE void extras(synth_voice_t *v, const synth_context_t *ctx, const synth_patch_t *p, bool stereo, float *bl,
                   float *br) {
    const tiles_wt_bank_t *classic = ctx->banks[TILES_WT_BANK_CLASSIC];
    if (p->sub > 0.0f && classic != NULL) {
        const int16_t *t = &classic->data[v->sub_offset + (p->sub_shape == SYNTH_SUB_SQUARE ? 4u : 0u)];
        const float k = classic->gain * 0.70710678f * (1.0f / 16384.0f) * p->sub;
        uint32_t ph = v->sub_phase;
        UNROLL
        for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
            float x = (float)read_copy3(t, v->sub_fshift, ph, 16384u) * k;
            bl[s] += x;
            br[s] += stereo ? x : 0.0f;
            ph += v->sub_inc;
        }
        v->sub_phase = ph;
    }
    if (p->noise > 0.0f) {
        const float k = 0.70710678f * p->noise;
        UNROLL
        for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
            bl[s] += synth_rand_bipolar(&v->rng) * k;
            if (stereo) {
                br[s] += synth_rand_bipolar(&v->rng) * k;
            }
        }
    }
}

/* To float, through the drive and folder when the sound has them, both
 * anti-aliased (synth_dsp.h): unshaped they'd fold their harmonics back
 * from past 24 kHz (up to +39 dB off the note's harmonics, measured on
 * the computer, 2026-11-23). */
INLINE void to_float(synth_voice_t *v, uint32_t ch, const int32_t *acc, float *buf, float scale, bool shaped,
                     bool folds, const synth_fold_t *fold) {
    if (!shaped) {
        UNROLL
        for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
            buf[s] = (float)acc[s] * scale;
        }
        return;
    }
    float sx = v->sat_x[ch], fx = v->fold_x[ch];
    if (folds) { /* even at 0 while its envelope moves it: its last input stays current */
        for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
            buf[s] = synth_fold_adaa(fold, synth_sat_adaa((float)acc[s] * scale, &sx), &fx);
        }
    } else {
        for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
            buf[s] = synth_sat_adaa((float)acc[s] * scale, &sx);
        }
    }
    v->sat_x[ch] = sx;
    v->fold_x[ch] = fx;
}

/* The high-pass before the filter, in place. */
INLINE void hp_run(synth_svf_t *f, float *right, bool stereo, float *bl, float *br) {
    const float a1 = f->a1, a2 = f->a2, a3 = f->a3, k = f->k;
    float l1 = f->ic[0], l2 = f->ic[1], r1 = right[0], r2 = right[1];
    UNROLL
    for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
        bl[s] = synth_svf_step(a1, a2, a3, k, &l1, &l2, bl[s], SYNTH_SVF_HP);
        if (stereo) {
            br[s] = synth_svf_step(a1, a2, a3, k, &r1, &r2, br[s], SYNTH_SVF_HP);
        }
    }
    f->ic[0] = l1;
    f->ic[1] = l2;
    right[0] = r1;
    right[1] = r2;
}

/* The filters run with coefficients and state in registers and add their
 * output into l and r at the step's level ramp: one channel copied to both
 * (copies not spread), or two side by side in one loop, whose independent
 * sums keep the FPU from waiting on each result. */
INLINE void svf_run(const synth_svf_t *f, float *sl, float *sr, const float *bl, const float *br, bool stereo,
                    float *l, float *r, float lvl, float step, int mode) {
    const float a1 = f->a1, a2 = f->a2, a3 = f->a3, k = f->k;
    float l1 = sl[0], l2 = sl[1], r1 = sr[0], r2 = sr[1];
    UNROLL
    for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
        float yl = synth_svf_step_an(a1, a2, a3, k, &l1, &l2, bl[s], mode) * lvl;
        float yr = stereo ? synth_svf_step_an(a1, a2, a3, k, &r1, &r2, br[s], mode) * lvl : yl;
        l[s] += yl;
        r[s] += yr;
        lvl += step;
    }
    sl[0] = l1;
    sl[1] = l2;
    if (stereo) {
        sr[0] = r1;
        sr[1] = r2;
    }
}

INLINE void svf_body_run(const synth_svf_t *f, float *sl, float *sr, const float *bl, const float *br, bool stereo,
                         float *l, float *r, float lvl, float step, float body) {
    const float a1 = f->a1, a2 = f->a2, a3 = f->a3;
    float l1 = sl[0], l2 = sl[1], r1 = sr[0], r2 = sr[1];
    UNROLL
    for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
        float yl = synth_svf_step_body(a1, a2, a3, &l1, &l2, bl[s], body) * lvl;
        float yr = stereo ? synth_svf_step_body(a1, a2, a3, &r1, &r2, br[s], body) * lvl : yl;
        l[s] += yl;
        r[s] += yr;
        lvl += step;
    }
    sl[0] = l1;
    sl[1] = l2;
    if (stereo) {
        sr[0] = r1;
        sr[1] = r2;
    }
}

INLINE void ladder_run(const synth_ladder_t *f, float *sl, float *sr, const float *bl, const float *br, bool stereo,
                       float *l, float *r, float lvl, float step) {
    const float G = f->G, b = f->beta, k = f->k, comp = f->comp, G4comp = f->G4comp, inv = f->inv;
    float stl[4] = {sl[0], sl[1], sl[2], sl[3]};
    float str[4] = {sr[0], sr[1], sr[2], sr[3]};
    UNROLL
    for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
        float yl = synth_ladder_step(G, b, k, comp, G4comp, inv, stl, bl[s]) * lvl;
        float yr = stereo ? synth_ladder_step(G, b, k, comp, G4comp, inv, str, br[s]) * lvl : yl;
        l[s] += yl;
        r[s] += yr;
        lvl += step;
    }
    for (uint32_t i = 0; i < 4u; i++) {
        sl[i] = stl[i];
        if (stereo) {
            sr[i] = str[i];
        }
    }
}

INLINE void filter(synth_voice_t *v, int kind, bool stereo, const float *bl, const float *br, float *l, float *r,
                   const ctrl_t *c) {
    switch (kind) {
    case SYNTH_FILTER_LADDER24:
        ladder_run(&v->ladder, v->ladder.s, v->right, bl, br, stereo, l, r, c->level_from, c->level_step);
        break;
    case SYNTH_FILTER_BP12:
        if (v->patch->body > 0.0f) {
            svf_body_run(&v->svf, v->svf.ic, v->right, bl, br, stereo, l, r, c->level_from, c->level_step,
                         v->patch->body);
        } else {
            svf_run(&v->svf, v->svf.ic, v->right, bl, br, stereo, l, r, c->level_from, c->level_step, SYNTH_SVF_BP);
        }
        break;
    case SYNTH_FILTER_HP12:
        svf_run(&v->svf, v->svf.ic, v->right, bl, br, stereo, l, r, c->level_from, c->level_step, SYNTH_SVF_HP);
        break;
    default:
        svf_run(&v->svf, v->svf.ic, v->right, bl, br, stereo, l, r, c->level_from, c->level_step, SYNTH_SVF_LP);
        break;
    }
}

/* The copies' step for their count and spread, the read fixed for the
 * whole switch (cubic for the 4x copies). */
INLINE void osc_any(synth_voice_t *v, const ctrl_t *c, const int32_t *gl, const int32_t *gr, uint32_t copies,
                    bool stereo, int32_t *al, int32_t *ar, const bool cubic) {
    switch (copies * 2u + (stereo ? 1u : 0u)) {
    case 4u:
        osc(v, c, gl, gr, 0u, 2u, false, false, false, al, ar, cubic);
        break;
    case 5u:
        osc(v, c, gl, gr, 0u, 2u, true, true, false, al, ar, cubic);
        break;
    case 6u:
        osc(v, c, gl, gr, 0u, 3u, false, false, false, al, ar, cubic);
        break;
    case 7u:
        osc(v, c, gl, gr, 0u, 3u, true, true, false, al, ar, cubic);
        break;
    case 2u:
    case 3u: /* one copy: the cubic read whatever the copy (the caller's) */
        break;
    default:
        osc_wide3(v, c, gl, gr, 0u, copies, stereo, false, al, ar);
        break;
    }
}

/* One control step of the copies (noinline: called twice while a level
 * hop crossfades, one copy of the loops in RAM). */
static __attribute__((noinline)) void osc_step(synth_voice_t *v, const ctrl_t *c, const int32_t *gl, const int32_t *gr,
                                               uint32_t copies, bool stereo, int32_t *al, int32_t *ar) {
    if (copies == 1u) {
        osc(v, c, gl, gr, 0u, 1u, false, false, false, al, ar, true);
    } else {
        osc_any(v, c, gl, gr, copies, stereo, al, ar, true);
    }
}

/* One oscillator's step: A alone (its own loops), or either one of a
 * sound with B (always through the gains); a level hop fades in under
 * the level it left, from the same phases. */
static __attribute__((noinline)) void osc_part(synth_voice_t *v, const ctrl_t *c, synth_wt_read_t *rd,
                                               const int32_t *gl, const int32_t *gr, uint32_t base, uint32_t copies,
                                               bool stereo, bool mixed, int32_t *al, int32_t *ar) {
    const bool fading = rd->xf_left != 0u;
    int32_t xl[SYNTH_CTRL], xr[SYNTH_CTRL];
    uint32_t keep[SYNTH_UNISON_MAX];
    for (uint32_t pass = fading ? 0u : 1u; pass < 2u; pass++) {
        ctrl_t o = *c;
        int32_t *ol = al, *orr = ar;
        if (pass == 0u) {
            memcpy(keep, v->phase, sizeof(keep));
            o.table = c->table - rd->table_offset + rd->xf_offset;
            o.fshift = rd->xf_fshift;
            ol = xl;
            orr = xr;
        } else if (fading) {
            memcpy(v->phase, keep, sizeof(keep));
        }
        if (base == 0u && v->form != SYNTH_FORM_PLAIN) {
            osc_form(v, &o, gl, gr, copies, ol, orr);
        } else if (!mixed) {
            osc_step(v, &o, gl, gr, copies, stereo, ol, orr);
        } else if (copies == 1u) {
            osc_one(v, &o, gl[base], gr[base], base, stereo, false, ol, orr);
        } else {
            osc_wide3(v, &o, gl, gr, base, copies, stereo, false, ol, orr);
        }
    }
    if (fading) {
        uint32_t done = (XF_STEPS - rd->xf_left) * SYNTH_CTRL;
        for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
            int64_t w = (int64_t)(done + s + 1u) * 32768 / (XF_STEPS * SYNTH_CTRL);
            al[s] = xl[s] + (int32_t)(((int64_t)(al[s] - xl[s]) * w) >> 15);
            ar[s] = stereo ? xr[s] + (int32_t)(((int64_t)(ar[s] - xr[s]) * w) >> 15) : ar[s];
        }
        rd->xf_left--;
    }
}

/* A and B into al, ar at their scales ka, kb (B's at the gained one), by
 * Q31 weights (the high-word multiplies halve: the scale out doubles); A
 * mono (`a_mono`) goes to both sides. Returns the scale out. */
INLINE float mix_in(int32_t *al, int32_t *ar, const int32_t *bl, const int32_t *br, float ka, float kb, bool stereo,
                    bool a_mono) {
    float k = ka > kb ? ka : kb;
    float inv = 2147483000.0f / k;
    int32_t wa = (int32_t)(ka * inv), wb = (int32_t)(kb * inv);
    for (uint32_t s = 0; s < SYNTH_CTRL; s++) {
        if (stereo) {
            ar[s] = smmla(br[s], wb, smmul(a_mono ? al[s] : ar[s], wa));
        }
        al[s] = smmla(bl[s], wb, smmul(al[s], wa));
    }
    return k * (1.0f / 4096.0f);
}

void TILES_AUDIO_HOT(synth_voice_render)(synth_voice_t *v, const synth_context_t *ctx, const synth_input_t *in,
                                         float *restrict l, float *restrict r, uint32_t n) {
    const synth_patch_t *p = v->patch;
    const tiles_wt_bank_t *bank = ctx->banks[p->bank < TILES_WT_BANK_IDS ? p->bank : 0u];
    if (bank == NULL) {
        v->amp.stage = SYNTH_ENV_IDLE; /* its bank isn't in RAM (yet): the voice ends */
        return;
    }
    const uint32_t copies = v->copies != 0u ? v->copies : copies_of(p);
    /* B's bank not in RAM yet: A plays at its share until it is. */
    const uint32_t bc = v->b_copies;
    const bool mixed = bc != 0u;
    const tiles_wt_bank_t *bank_b = mixed ? ctx->banks[p->b_bank < TILES_WT_BANK_IDS ? p->b_bank : 0u] : NULL;
    /* A runs its own loops, B through the gains; spread copies of either,
     * or one copy each set apart, make the voice stereo. */
    const bool a_apart = copies == 1u && bc == 1u && p->width > 0.0f;
    const bool a_stereo = (copies > 1u || a_apart) && p->width > 0.0f;
    const bool stereo = a_stereo || (bc > 1u && p->width > 0.0f);
    /* Over 3 copies always through their gains: summed bare, 7 Q14
     * samples would overflow. */
    const bool gained = a_stereo || copies > 3u || v->form != SYNTH_FORM_PLAIN;
    const bool folds = p->fold > 0.0f || p->fold_env != 0.0f || p->pressure_fold != 0.0f ||
                       (v->route_dsts & (1u << SYNTH_DST_FOLD)) != 0u;
    const bool shaped = folds || p->drive > 0.0f || p->drive_env != 0.0f || p->pressure_drive != 0.0f ||
                        (v->route_dsts & (1u << SYNTH_DST_DRIVE)) != 0u;
    const bool extra = p->sub > 0.0f || p->noise > 0.0f;
    const bool hp = p->hp_hz > 0.0f;
    /* Q14 samples (at half the Q31 gains when gained) in, the bank's scale
     * (and the drive, set each step) out. */
    float unit = gained ? bank->gain * (1.0f / 8192.0f) : bank->gain * v->gain_l[0] * (1.0f / 16384.0f);
    const float a_scale = unit * 8192.0f; /* A's scale against B's gained one */
    const int kind = p->filter;
    int32_t gl[SYNTH_UNISON_MAX], gr[SYNTH_UNISON_MAX];
    for (uint32_t u = 0; u < copies + bc; u++) {
        gl[u] = (int32_t)(synth_clamp(v->gain_l[u], 0.0f, 0.9999f) * 2147483648.0f);
        gr[u] = (int32_t)(synth_clamp(v->gain_r[u], 0.0f, 0.9999f) * 2147483648.0f);
    }
    int32_t al[SYNTH_CTRL], ar[SYNTH_CTRL];
    float bl[SYNTH_CTRL], br[SYNTH_CTRL];

    for (uint32_t base = 0; base < n; base += SYNTH_CTRL) {
        ctrl_t c, cb;
        control(v, ctx, in, bank, copies, &c, bank_b, &cb);
        if (l == NULL || (c.level_from < SILENT && v->level < SILENT)) {
            for (uint32_t u = 0; u < copies + bc; u++) {
                v->phase[u] += v->inc[u] * SYNTH_CTRL;
            }
            v->sub_phase += v->sub_inc * SYNTH_CTRL;
            continue;
        }
        /* B's share m, each by power: 1 - m^2 and 1 - (1 - m)^2. */
        const float m = c.mix;
        const bool fused = mixed && bank_b != NULL && v->rd[0].xf_left == 0u && v->rd[1].xf_left == 0u;
        if (fused) {
            /* Both through their gains, the mix folded into them (Q31: the
             * louder side at full). */
            float ka = bank->gain * (1.0f - m * m), kb = bank_b->gain * (1.0f - (1.0f - m) * (1.0f - m));
            float k = ka > kb ? ka : kb, inv = 2147483000.0f / k; /* rounded up it still fits 31 bits */
            int32_t wa = (int32_t)(ka * inv), wb = (int32_t)(kb * inv);
            int32_t sl[SYNTH_UNISON_MAX], sr[SYNTH_UNISON_MAX];
            for (uint32_t u = 0; u < copies + bc; u++) {
                int32_t w = u < copies ? wa : wb;
                sl[u] = smmul(gl[u], w) << 1;
                sr[u] = smmul(gr[u], w) << 1;
            }
            if (copies == 1u && bc == 1u && v->form == SYNTH_FORM_PLAIN) {
                osc_two(v, &c, &cb, sl[0], sr[0], sl[1], sr[1], stereo, al, ar);
            } else {
                if (v->form != SYNTH_FORM_PLAIN) {
                    osc_form(v, &c, sl, sr, copies, al, ar);
                } else if (copies == 1u) {
                    osc_one(v, &c, sl[0], sr[0], 0u, stereo, false, al, ar);
                } else {
                    osc_wide3(v, &c, sl, sr, 0u, copies, stereo, false, al, ar);
                }
                if (bc == 1u) {
                    osc_one(v, &cb, sl[copies], sr[copies], copies, stereo, true, al, ar);
                } else {
                    osc_wide3(v, &cb, sl, sr, copies, bc, stereo, true, al, ar);
                }
            }
            unit = k * (1.0f / 8192.0f);
        } else {
            osc_part(v, &c, &v->rd[0], gl, gr, 0u, copies, a_stereo, a_apart, al, ar);
            if (mixed) {
                /* A level hop fading, or B's bank still being built. */
                float ka = a_scale * (1.0f - m * m);
                if (bank_b != NULL) {
                    int32_t xl[SYNTH_CTRL], xr[SYNTH_CTRL];
                    osc_part(v, &cb, &v->rd[1], gl, gr, copies, bc, stereo, true, xl, xr);
                    unit = mix_in(al, ar, xl, xr, ka, bank_b->gain * (1.0f - (1.0f - m) * (1.0f - m)), stereo,
                                  !a_stereo);
                } else {
                    unit = ka * (1.0f / 8192.0f);
                    if (stereo && !a_stereo) {
                        memcpy(ar, al, sizeof(ar));
                    }
                }
            }
        }
        const float scale = shaped ? unit * (1.0f + v->drive_now) : unit;
        const synth_fold_t fold = synth_fold_for(folds ? v->fold_now : 0.0f);
        to_float(v, 0u, al, bl, scale, shaped, folds, &fold);
        if (stereo) {
            to_float(v, 1u, ar, br, scale, shaped, folds, &fold);
        }
        if (extra) {
            extras(v, ctx, p, stereo, bl, br);
        }
        if (hp) {
            hp_run(&v->hp, v->hp_right, stereo, bl, br);
        }
        if (stereo) {
            filter(v, kind, true, bl, br, &l[base], &r[base], &c);
        } else {
            filter(v, kind, false, bl, br, &l[base], &r[base], &c);
        }
    }
}
