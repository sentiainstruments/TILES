#include "presets.h"

#include "feel.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

/* ---- the record (README.md, "Preset record") ---- */

#define MARK0 'T'
#define MARK1 'P'
#define VERSION 2u /* version 1 records are read too */
#define OFF_NAME 4u
#define OFF_BYTES 14u   /* bank, unison, filter, voice mode */
#define OFF_FLAGS 18u   /* phase reset, LFO synced, LFO retrigger */
#define OFF_SHAPE 19u
#define OFF_COMMON 20u  /* 42 floats */
#define OFF_GRAIN 188u  /* 3 bytes, a pad (version 1: the layer), 17 floats */
#define OFF_LAYER_V1 191u
/* The engine's own block: version 2 at 188 (its 164 bytes: the grain block,
 * the DX7 voice with a pad byte and 2 floats, a bowed sound's, B's, the
 * bubbles'), version 1 at 260 (the grain block at 188 either way). */
#define OFF_ENGINE 188u
#define OFF_FM_V1 260u
#define ENGINE_BYTES 164u
/* Version 2's own: tag, layer, the resonator send, the feel's strike; the
 * layer's balance, pressure and tilt (signed bytes), the feel's follow; the 8 routes (source,
 * destination, amount as a little-endian int16); A's form (12 bytes, 2 of
 * them pads); then 8 routes more, 22 bits each (get_route()). */
#define OFF_V2 352u
#define OFF_ROUTES 360u
#define ROUTES_WIDE 8u /* at OFF_ROUTES; the rest at OFF_ROUTES_MORE */
#define OFF_FORM 392u /* 8 signed bytes (k_form), the chorus's kind (127 clear), flags (1: the pitch envelope moves A only), 2 pads */
#define OFF_ROUTES_MORE 402u
#define ROUTE_BITS 22u
#define OFF_EXTRA 424u  /* sub shape, LFO 2 shape and flags, the feel's edge; 7 floats */
#define OFF_SHAPING 456u /* 9 floats: envelope to drive, fold, resonance; the high-pass; body; holds */
#define OFF_PRESSURE 492u /* 3 floats: Macro 1's resonance, drive, fold */
#define OFF_JOBS 504u /* 4 signed bytes: pressure to the LFO's rate, the chop, the hold, the space */
#define RECORD_END 508u
/* The feel (feel.h), 0 in a record from before it: as the sound's kind does. */
static const uint16_t k_feel[3] = {OFF_V2 + 3u, OFF_V2 + 7u, OFF_EXTRA + 3u};

/* The engine block's place in a record of this version. */
static uint32_t engine_at(const uint8_t *in) {
    return in[2] == 1u ? OFF_FM_V1 : OFF_ENGINE;
}

/* A float field: where it sits, and the range a record may give it (out
 * of range: clamped, so a record can't make a sound that harms ears or
 * the engine). */
typedef struct {
    uint16_t at;
    float lo, hi;
} field_t;

#define P(f, lo, hi) {(uint16_t)offsetof(synth_patch_t, f), lo, hi}
static const field_t k_common[] = {
    P(wave, -1.0f, 2.0f),           P(wave_pressure, -2.0f, 2.0f), P(wave_slide, -2.0f, 2.0f),
    P(wave_env, -2.0f, 2.0f),       P(wave_lfo, -2.0f, 2.0f),      P(detune_cents, 0.0f, 100.0f),
    P(width, 0.0f, 1.0f),           P(drive, 0.0f, 8.0f),          P(fold, 0.0f, 1.0f),
    P(cutoff_hz, 0.0f, 20000.0f),  P(resonance, 0.0f, 1.0f),      P(key_track, -1.0f, 2.0f),
    P(env_oct, -8.0f, 8.0f),        P(velocity_oct, -8.0f, 8.0f),  P(pressure_oct, -8.0f, 8.0f),
    P(slide_oct, -8.0f, 8.0f),      P(lfo_oct, -8.0f, 8.0f),       P(amp.attack_ms, 0.0f, 60000.0f),
    P(amp.decay_ms, 0.0f, 60000.0f), P(amp.sustain, 0.0f, 1.0f),   P(amp.release_ms, 0.0f, 60000.0f),
    P(mod.attack_ms, 0.0f, 60000.0f), P(mod.decay_ms, 0.0f, 60000.0f), P(mod.sustain, 0.0f, 1.0f),
    P(mod.release_ms, 0.0f, 60000.0f), P(lfo.rate, 0.0f, 64.0f),   P(lfo.delay_ms, 0.0f, 10000.0f),
    P(vibrato_cents, 0.0f, 1200.0f), P(pitch_env_semis, -48.0f, 48.0f), P(pitch_env_ms, 0.0f, 10000.0f),
    P(glide_ms, 0.0f, 10000.0f),    P(level, 0.0f, 4.0f),          P(velocity_level, 0.0f, 1.0f),
    P(pressure_level, 0.0f, 2.0f),  P(drift_cents, 0.0f, 100.0f),  P(fx.reverb, 0.0f, 1.0f),
    P(fx.delay, 0.0f, 1.0f),        P(fx.chorus, 0.0f, 1.0f),      P(fx.drive, 0.0f, 1.0f),
    P(fx.dark, 0.0f, 1.0f),         P(fx.crush, 0.0f, 1.0f),       P(fx.pump, 0.0f, 1.0f),
};
#undef P
#define G(f, lo, hi) {(uint16_t)offsetof(tiles_grain_params_t, f), lo, hi}
static const field_t k_grain[] = {
    G(size_ms, 0.0f, 2000.0f),     G(density, 0.0f, 1000.0f),     G(jitter, 0.0f, 1.0f),
    G(spray, 0.0f, 1.0f),          G(scan, -8.0f, 8.0f),          G(scatter_cents, 0.0f, 2400.0f),
    G(octave_up, 0.0f, 1.0f),      G(octave_down, 0.0f, 1.0f),    G(fifth, 0.0f, 1.0f),
    G(reverse, 0.0f, 1.0f),        G(spread, 0.0f, 1.0f),         G(skew, 0.0f, 1.0f),
    G(size_pressure, -4.0f, 4.0f), G(density_pressure, -4.0f, 4.0f), G(spray_pressure, -1.0f, 1.0f),
    G(spray_slide, -1.0f, 1.0f),   G(scatter_slide, -2400.0f, 2400.0f),
};
#undef G
#define B(f, lo, hi) {(uint16_t)offsetof(tiles_bowed_params_t, f), lo, hi}
static const field_t k_bowed[] = {
    B(stiffness, 0.0f, 0.01f),    B(position, 0.03f, 0.5f),      B(position_slide, -0.5f, 0.5f),
    B(position_pressure, -0.5f, 0.5f),
    B(decay_s, 0.05f, 30.0f),     B(brightness, 0.0f, 1.0f),     B(force, 0.0f, 1.0f),
    B(force_pressure, -1.0f, 1.0f), B(speed, 0.0f, 1.0f),        B(speed_pressure, -1.0f, 1.0f),
    B(noise, 0.0f, 1.0f),         B(body_hz, 20.0f, 12000.0f),   B(body_res, 0.0f, 1.0f),
    B(body_mix, 0.0f, 2.0f),      B(pulse, 0.0f, 1.0f),          B(pulse_pressure, 0.0f, 16.0f),
    B(pulse_slide, 0.0f, 16.0f),  B(attack_ms, 0.0f, 10000.0f),
    B(release_ms, 0.0f, 20000.0f), B(force_slide, -1.0f, 1.0f), /* last: 0 in a record from before it */
};
#undef B
#define N_BOWED (sizeof(k_bowed) / sizeof(k_bowed[0]))
_Static_assert(4u + 4u * N_BOWED <= ENGINE_BYTES, "a bowed block fits the engine's bytes");
#define U(f, lo, hi) {(uint16_t)offsetof(tiles_bubble_params_t, f), lo, hi}
static const field_t k_bubble[] = {
    U(rate, 0.0f, 200.0f),        U(rate_pressure, 0.0f, 400.0f), U(size, 0.0f, 1.0f),
    U(size_spread, 0.0f, 1.0f),   U(size_velocity, -1.0f, 1.0f),  U(rise, -2.0f, 4.0f),
    U(decay_ms, 5.0f, 5000.0f),   U(pitch_spread, 0.0f, 24.0f),   U(scale_lock, 0.0f, 1.0f),
    U(spread, 0.0f, 1.0f),        U(tone, 0.0f, 1.0f),            U(burst, 1.0f, 6.0f),
    /* 0 in a record from before them: a plain bubble, coming freely. */
    U(settle, 0.0f, 1.0f),        U(settle_ms, 0.0f, 500.0f),     U(shine, 0.0f, 1.0f),
    U(ratio, 0.0f, 16.0f),        U(shine_life, 0.0f, 1.0f),      U(shine_rest, 0.0f, 1.0f),
    U(reach, 0.0f, 4.0f),         U(climb, -1.0f, 1.0f),          U(stride, 0.0f, 7.0f),
    U(from, -2.0f, 4.0f),         U(grid, 0.0f, 16.0f),           U(hits, 0.0f, 16.0f),
    U(hits_pressure, -16.0f, 16.0f), U(weave, 0.0f, 8.0f),        U(loose_ms, 0.0f, 100.0f),
};
#undef U
#define N_BUBBLE (sizeof(k_bubble) / sizeof(k_bubble[0]))
_Static_assert(4u + 4u * N_BUBBLE <= ENGINE_BYTES, "a bubble block fits the engine's bytes");
#define P(f, lo, hi) {(uint16_t)offsetof(synth_patch_t, f), lo, hi}
static const field_t k_osc_b[] = {
    P(mix, 0.0f, 1.0f),     P(mix_pressure, -1.0f, 1.0f), P(mix_slide, -1.0f, 1.0f), P(b_wave, -1.0f, 2.0f),
    P(b_follow, -2.0f, 2.0f), P(b_semis, -48.0f, 48.0f),  P(b_cents, -100.0f, 100.0f), P(b_detune_cents, 0.0f, 100.0f),
};
static const field_t k_extra[] = {
    P(noise, 0.0f, 1.0f),        P(sub, 0.0f, 1.0f),           P(lfo2.rate, 0.0f, 64.0f), P(lfo2_oct, -8.0f, 8.0f),
    P(lfo2_wave, -2.0f, 2.0f),   P(lfo2_cents, -1200.0f, 1200.0f), P(lfo2_level, 0.0f, 1.0f),
};
static const field_t k_shaping[] = {
    P(drive_env, -8.0f, 8.0f), P(fold_env, -1.0f, 1.0f), P(res_env, -1.0f, 1.0f),
    P(hp_hz, 0.0f, 20000.0f),  P(hp_resonance, 0.0f, 1.0f), P(hp_follow, -2.0f, 2.0f),
    P(body, 0.0f, 1.0f),        P(amp.hold_ms, 0.0f, 1000.0f), P(mod.hold_ms, 0.0f, 1000.0f),
};
/* Zeros in a record from before them: pressure moves none of these. */
static const field_t k_pressure[] = {
    P(pressure_res, -1.0f, 1.0f), P(pressure_drive, -8.0f, 8.0f), P(pressure_fold, -1.0f, 1.0f),
};
/* Whole bytes: 0 in a record from before them too. */
typedef struct {
    uint16_t at;
    float unit; /* what 1 stands for */
    float lo;
} byte_field_t;
static const byte_field_t k_jobs[4] = {
    {(uint16_t)offsetof(synth_patch_t, pressure_rate), 1.0f / 16.0f, -8.0f},
    {(uint16_t)offsetof(synth_patch_t, pressure_gate), 1.0f / 127.0f, 0.0f},
    {(uint16_t)offsetof(synth_patch_t, pressure_hold), 1.0f / 127.0f, -1.0f},
    {(uint16_t)offsetof(synth_patch_t, pressure_space), 1.0f / 32.0f, -1.0f},
};
/* Bytes in the patch too, 0 at least where `floor0`. */
#define F(f, floor0) {(uint16_t)offsetof(synth_patch_t, f), floor0}
static const struct {
    uint16_t at;
    bool floor0;
} k_form[8] = {F(pulse, true),     F(pulse_lfo, false),     F(pulse_env, false),  F(sync, true),
               F(sync_env, false), F(sync_pressure, false), F(sync_slide, false), F(loose, true)};
#undef F
#define N_FORM 8u
#undef P
#define N_SHAPING (sizeof(k_shaping) / sizeof(k_shaping[0]))
#define N_PRESSURE (sizeof(k_pressure) / sizeof(k_pressure[0]))
#define N_EXTRA (sizeof(k_extra) / sizeof(k_extra[0]))
#define N_COMMON (sizeof(k_common) / sizeof(k_common[0]))
#define N_GRAIN (sizeof(k_grain) / sizeof(k_grain[0]))
#define N_OSC_B (sizeof(k_osc_b) / sizeof(k_osc_b[0]))
_Static_assert(4u + 4u * N_OSC_B <= ENGINE_BYTES, "B's block fits the engine's bytes");
_Static_assert(TILES_DX7_VOICE_BYTES + 1u + 8u == ENGINE_BYTES, "the DX7 voice fills the engine's bytes");
_Static_assert(OFF_ENGINE + ENGINE_BYTES == OFF_V2 && OFF_ROUTES + 4u * ROUTES_WIDE == OFF_FORM && OFF_FORM + 10u == OFF_ROUTES_MORE &&
                   8u * OFF_ROUTES_MORE + ROUTE_BITS * (SYNTH_ROUTES - ROUTES_WIDE) <= 8u * OFF_EXTRA,
               "version 2's own bytes");
_Static_assert(SYNTH_SRC_COUNT <= 16u && SYNTH_DST_COUNT <= 16u, "a packed route's 4 bits each");
_Static_assert(OFF_COMMON + 4u * N_COMMON == OFF_GRAIN, "the common floats end where the grain block starts");
_Static_assert(OFF_GRAIN + 4u + 4u * N_GRAIN == OFF_FM_V1, "version 1: the grain block ends where the FM block starts");
_Static_assert(OFF_FM_V1 + ENGINE_BYTES == OFF_EXTRA, "version 1: the FM block's end");
_Static_assert(OFF_EXTRA + 4u + 4u * N_EXTRA == OFF_SHAPING, "the extras' end");
_Static_assert(OFF_SHAPING + 4u * N_SHAPING == OFF_PRESSURE, "the shaping block's end");
_Static_assert(OFF_PRESSURE + 4u * N_PRESSURE == OFF_JOBS, "the pressure block's end");
_Static_assert(RECORD_END == TILES_PRESET_RECORD_BYTES, "a record fills its slot");

static void put_f32(uint8_t *p, float v) {
    uint32_t u;
    memcpy(&u, &v, 4);
    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    p[2] = (uint8_t)(u >> 16);
    p[3] = (uint8_t)(u >> 24);
}

static float get_f32(const uint8_t *p) {
    uint32_t u = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    float v;
    memcpy(&v, &u, 4);
    return v;
}

/* Route `i` of a version 2 record: the first 8 in 4 bytes, the rest in 22
 * bits (source 4, destination 4, the amount in fours 14; low bits first). */
static void put_route(uint8_t *rec, uint32_t i, synth_route_t r) {
    if (i < ROUTES_WIDE) {
        uint8_t *b = &rec[OFF_ROUTES + 4u * i];
        b[0] = r.src;
        b[1] = r.dst;
        b[2] = (uint8_t)((uint16_t)r.amount & 0xFFu);
        b[3] = (uint8_t)((uint16_t)r.amount >> 8);
        return;
    }
    int32_t fours = (r.amount + (r.amount < 0 ? -2 : 2)) / 4;
    fours = fours > 8191 ? 8191 : fours;
    uint32_t v = (uint32_t)r.src | (uint32_t)r.dst << 4 | ((uint32_t)fours & 0x3FFFu) << 8;
    uint32_t at = 8u * OFF_ROUTES_MORE + ROUTE_BITS * (i - ROUTES_WIDE);
    for (uint32_t b = 0; b < ROUTE_BITS; b++, at++) {
        rec[at >> 3] |= (uint8_t)(((v >> b) & 1u) << (at & 7u));
    }
}

static synth_route_t get_route(const uint8_t *rec, uint32_t i) {
    if (i < ROUTES_WIDE) {
        const uint8_t *b = &rec[OFF_ROUTES + 4u * i];
        return (synth_route_t){b[0], b[1], (int16_t)((uint16_t)b[2] | (uint16_t)b[3] << 8)};
    }
    uint32_t v = 0u, at = 8u * OFF_ROUTES_MORE + ROUTE_BITS * (i - ROUTES_WIDE);
    for (uint32_t b = 0; b < ROUTE_BITS; b++, at++) {
        v |= ((uint32_t)rec[at >> 3] >> (at & 7u) & 1u) << b;
    }
    int32_t fours = (int32_t)(v >> 8);
    fours -= fours > 8191 ? 16384 : 0;
    return (synth_route_t){(uint8_t)(v & 15u), (uint8_t)(v >> 4 & 15u), (int16_t)(4 * fours)};
}

/* A patch's engine settings at `prm`. */
static void point_params(synth_patch_t *p, tiles_engine_params_t *prm) {
    p->fm = p->engine == SYNTH_ENGINE_FM ? &prm->fm : NULL;
    p->grain = p->engine == SYNTH_ENGINE_GRAIN ? &prm->grain : NULL;
    p->bowed = p->engine == SYNTH_ENGINE_BOWED ? &prm->bowed : NULL;
    p->bubble = p->engine == SYNTH_ENGINE_BUBBLE ? &prm->bubble : NULL;
}

void tiles_sound_fix(tiles_sound_t *s) {
    s->patch.name = s->name;
    point_params(&s->patch, &s->params);
    s->patch.under = s->patch.under != NULL ? &s->under : NULL;
    if (s->patch.under != NULL) {
        point_params(&s->under, &s->under_params);
    }
}

/* Any sound takes a layer, of any engine (a hybrid: two engines a note). */
static bool takes_layer(const synth_patch_t *p) {
    return p->layer != 0u;
}

/* `layer` (and the engine settings it points at) as the sound's second
 * one; a layer of its own isn't taken. */
static void set_under(tiles_sound_t *s, const synth_patch_t *layer) {
    if (layer != &s->under) {
        s->under = *layer;
        memset(&s->under_params, 0, sizeof(s->under_params));
        if (layer->fm != NULL) {
            s->under_params.fm = *layer->fm;
        } else if (layer->grain != NULL) {
            s->under_params.grain = *layer->grain;
        } else if (layer->bowed != NULL) {
            s->under_params.bowed = *layer->bowed;
        } else if (layer->bubble != NULL) {
            s->under_params.bubble = *layer->bubble;
        }
    }
    s->under.name = NULL;
    s->under.layer = 0u;
    s->under.under = NULL;
    point_params(&s->under, &s->under_params);
    s->patch.under = &s->under;
}

void tiles_sound_from_patch(tiles_sound_t *s, const synth_patch_t *p) {
    memset(s, 0, sizeof(*s));
    s->patch = *p;
    s->patch.under = NULL;
    if (p->fm != NULL) {
        s->fm = *p->fm;
    }
    if (p->grain != NULL) {
        s->grain = *p->grain;
    }
    if (p->bowed != NULL) {
        s->bowed = *p->bowed;
    }
    if (p->bubble != NULL) {
        s->bubble = *p->bubble;
    }
    if (p->name != NULL) {
        strncpy(s->name, p->name, TILES_PRESET_NAME_MAX);
    }
    tiles_sound_fix(s);
}

static int8_t to_s8(float v, float unit) {
    float q = roundf(v / unit);
    return (int8_t)(q < -127.0f ? -127.0f : q > 127.0f ? 127.0f : q);
}

/* A sound in parts: its patch, and its engine's own settings (NULL: zeros). */
static void encode_parts(const synth_patch_t *p, const void *own, const char *name,
                         uint8_t out[TILES_PRESET_RECORD_BYTES]) {
    memset(out, 0, TILES_PRESET_RECORD_BYTES);
    out[0] = MARK0;
    out[1] = MARK1;
    out[2] = VERSION;
    out[3] = p->engine;
    if (name != NULL) {
        memcpy(&out[OFF_NAME], name, strnlen(name, TILES_PRESET_NAME_MAX));
    }
    out[OFF_BYTES + 0u] = p->bank;
    out[OFF_BYTES + 1u] = p->unison;
    out[OFF_BYTES + 2u] = p->filter;
    out[OFF_BYTES + 3u] = p->voice_mode;
    out[OFF_FLAGS] = (uint8_t)((p->phase_reset ? 1u : 0u) | (p->lfo.synced ? 2u : 0u) | (p->lfo.retrigger ? 4u : 0u));
    out[OFF_SHAPE] = p->lfo.shape;
    for (uint32_t i = 0; i < N_COMMON; i++) {
        put_f32(&out[OFF_COMMON + 4u * i], *(const float *)((const uint8_t *)p + k_common[i].at));
    }
    uint8_t *e = &out[OFF_ENGINE];
    if (p->engine == SYNTH_ENGINE_GRAIN && own != NULL) {
        const tiles_grain_params_t *grain = own;
        e[0] = grain->source;
        e[1] = grain->slot;
        e[2] = grain->root;
        for (uint32_t i = 0; i < N_GRAIN; i++) {
            put_f32(&e[4u + 4u * i], *(const float *)((const uint8_t *)grain + k_grain[i].at));
        }
    } else if (p->engine == SYNTH_ENGINE_BOWED && own != NULL) {
        const tiles_bowed_params_t *bowed = own;
        e[0] = bowed->material;
        e[1] = bowed->modes;
        for (uint32_t i = 0; i < N_BOWED; i++) {
            put_f32(&e[4u + 4u * i], *(const float *)((const uint8_t *)bowed + k_bowed[i].at));
        }
    } else if (p->engine == SYNTH_ENGINE_BUBBLE && own != NULL) {
        for (uint32_t i = 0; i < N_BUBBLE; i++) {
            put_f32(&e[4u + 4u * i], *(const float *)((const uint8_t *)own + k_bubble[i].at));
        }
    } else if (p->engine == SYNTH_ENGINE_FM && own != NULL) {
        const tiles_fm_patch_t *fm = own;
        memcpy(e, fm->dx7, TILES_DX7_VOICE_BYTES);
        put_f32(&e[TILES_DX7_VOICE_BYTES + 1u], fm->pressure_db);
        put_f32(&e[TILES_DX7_VOICE_BYTES + 5u], fm->slide_db);
    } else if (p->engine == SYNTH_ENGINE_WAVETABLE) {
        e[0] = p->b_bank;
        e[1] = p->b_unison;
        for (uint32_t i = 0; i < N_OSC_B; i++) {
            put_f32(&e[4u + 4u * i], *(const float *)((const uint8_t *)p + k_osc_b[i].at));
        }
    }
    uint8_t *v2 = &out[OFF_V2];
    v2[0] = p->tag;
    v2[1] = p->layer;
    v2[2] = (uint8_t)roundf(synth_clamp(p->fx.resonator, 0.0f, 1.0f) * 255.0f);
    v2[4] = (uint8_t)to_s8(p->layer_balance, 1.0f / 127.0f);
    v2[5] = (uint8_t)to_s8(p->layer_pressure, 2.0f / 127.0f);
    v2[6] = (uint8_t)to_s8(p->layer_tilt, 2.0f / 127.0f);
    for (uint32_t i = 0; i < SYNTH_ROUTES; i++) {
        put_route(out, i, p->routes[i]);
    }
    for (uint32_t i = 0; i < 3u; i++) {
        out[k_feel[i]] = p->feel[i];
    }
    out[OFF_EXTRA + 0u] = p->sub_shape;
    out[OFF_EXTRA + 1u] = p->lfo2.shape;
    out[OFF_EXTRA + 2u] = (uint8_t)((p->lfo2.synced ? 2u : 0u) | (p->lfo2.retrigger ? 4u : 0u));
    for (uint32_t i = 0; i < N_EXTRA; i++) {
        put_f32(&out[OFF_EXTRA + 4u + 4u * i], *(const float *)((const uint8_t *)p + k_extra[i].at));
    }
    for (uint32_t i = 0; i < N_SHAPING; i++) {
        put_f32(&out[OFF_SHAPING + 4u * i], *(const float *)((const uint8_t *)p + k_shaping[i].at));
    }
    for (uint32_t i = 0; i < N_PRESSURE; i++) {
        put_f32(&out[OFF_PRESSURE + 4u * i], *(const float *)((const uint8_t *)p + k_pressure[i].at));
    }
    for (uint32_t i = 0; i < 4u; i++) {
        out[OFF_JOBS + i] = (uint8_t)to_s8(*(const float *)((const uint8_t *)p + k_jobs[i].at), k_jobs[i].unit);
    }
    for (uint32_t i = 0; i < N_FORM; i++) {
        out[OFF_FORM + i] = *((const uint8_t *)p + k_form[i].at);
    }
    out[OFF_FORM + N_FORM] = (uint8_t)to_s8(synth_clamp(p->fx.clear, 0.0f, 1.0f), 1.0f / 127.0f);
    out[OFF_FORM + N_FORM + 1u] = p->pitch_env_a ? 1u : 0u;
}

void tiles_preset_encode(const tiles_sound_t *s, uint8_t out[TILES_PRESET_RECORD_BYTES]) {
    encode_parts(&s->patch, s->patch.engine == SYNTH_ENGINE_WAVETABLE ? NULL : &s->params, s->name, out);
}

/* A float from the record into `dst` (NULL: only checked), clamped. */
static bool take_f32(const uint8_t *p, const field_t *f, uint8_t *base) {
    float v = get_f32(p);
    if (!isfinite(v)) {
        return false;
    }
    if (base != NULL) {
        *(float *)(base + f->at) = v < f->lo ? f->lo : v > f->hi ? f->hi : v;
    }
    return true;
}

/* A record's patch (no grain, FM or bowed block): its bytes checked
 * before, its floats here. NULL: only checked. */
static bool take_patch(const uint8_t *in, synth_patch_t *p) {
    if (p != NULL) {
        const uint8_t *b = &in[OFF_BYTES];
        p->engine = in[3];
        p->bank = b[0];
        p->unison = b[1]; /* 0 plays as 1 */
        p->filter = b[2];
        p->voice_mode = b[3];
        p->phase_reset = (in[OFF_FLAGS] & 1u) != 0u;
        p->lfo.synced = (in[OFF_FLAGS] & 2u) != 0u;
        p->lfo.retrigger = (in[OFF_FLAGS] & 4u) != 0u;
        p->lfo.shape = in[OFF_SHAPE];
        if (in[2] == 1u) {
            p->layer = in[OFF_LAYER_V1];
            p->layer_tilt = 1.0f; /* the tilt moves the layer, as version 2 makes it by default */
        } else {
            const uint8_t *v2 = &in[OFF_V2];
            p->tag = v2[0];
            p->layer = v2[1];
            p->fx.resonator = (float)v2[2] * (1.0f / 255.0f);
            p->layer_balance = (float)(int8_t)v2[4] * (1.0f / 127.0f);
            p->layer_pressure = (float)(int8_t)v2[5] * (2.0f / 127.0f);
            p->layer_tilt = (float)(int8_t)v2[6] * (2.0f / 127.0f);
            memset(p->routes, 0, sizeof(p->routes));
            for (uint32_t i = 0, n = 0; i < SYNTH_ROUTES; i++) { /* no gaps left */
                synth_route_t r = get_route(in, i);
                if (r.src != SYNTH_SRC_NONE && r.src < SYNTH_SRC_COUNT && r.dst != SYNTH_DST_NONE && r.dst < SYNTH_DST_COUNT) {
                    p->routes[n++] = r;
                }
            }
        }
        p->sub_shape = in[OFF_EXTRA];
        p->lfo2.shape = in[OFF_EXTRA + 1u];
        p->lfo2.synced = (in[OFF_EXTRA + 2u] & 2u) != 0u;
        p->lfo2.retrigger = (in[OFF_EXTRA + 2u] & 4u) != 0u;
        for (uint32_t i = 0; i < 4u; i++) {
            float v = (float)(int8_t)in[OFF_JOBS + i] * k_jobs[i].unit;
            *(float *)((uint8_t *)p + k_jobs[i].at) = v < k_jobs[i].lo ? k_jobs[i].lo : v;
        }
        if (in[2] != 1u) { /* version 1's grain and FM blocks lie here */
            for (uint32_t i = 0; i < N_FORM; i++) {
                int8_t v = (int8_t)in[OFF_FORM + i];
                *((int8_t *)p + k_form[i].at) = k_form[i].floor0 && v < 0 ? 0 : v;
            }
            float clear = (float)(int8_t)in[OFF_FORM + N_FORM] * (1.0f / 127.0f);
            p->fx.clear = clear < 0.0f ? 0.0f : clear;
            p->pitch_env_a = (in[OFF_FORM + N_FORM + 1u] & 1u) != 0u;
            for (uint32_t i = 0; i < 3u; i++) {
                p->feel[i] = in[k_feel[i]] < TILES_FEEL_BYTE_MAX ? in[k_feel[i]] : TILES_FEEL_BYTE_MAX;
            }
        }
    }
    static const struct {
        uint16_t at;
        uint16_t count;
        const field_t *fields;
    } k_groups[] = {{OFF_COMMON, N_COMMON, k_common},
                    {OFF_EXTRA + 4u, N_EXTRA, k_extra},
                    {OFF_SHAPING, N_SHAPING, k_shaping},
                    {OFF_PRESSURE, N_PRESSURE, k_pressure}};
    for (uint32_t g = 0; g < sizeof(k_groups) / sizeof(k_groups[0]); g++) {
        for (uint32_t i = 0; i < k_groups[g].count; i++) {
            if (!take_f32(&in[k_groups[g].at + 4u * i], &k_groups[g].fields[i], (uint8_t *)p)) {
                return false;
            }
        }
    }
    return true;
}

/* A wavetable record's oscillator B (where an FM sound keeps its DX7 voice)
 * into `p` (NULL: only checked). */
static bool take_osc_b(const uint8_t *in, synth_patch_t *p) {
    if (in[3] != SYNTH_ENGINE_WAVETABLE) {
        return true;
    }
    const uint8_t *e = &in[engine_at(in)];
    if (!tiles_wt_bank_id_valid(e[0]) || e[1] > SYNTH_B_UNISON_MAX) {
        return false;
    }
    for (uint32_t i = 0; i < N_OSC_B; i++) {
        if (!take_f32(&e[4u + 4u * i], &k_osc_b[i], (uint8_t *)p)) {
            return false;
        }
    }
    if (p != NULL) {
        p->b_bank = e[0];
        p->b_unison = e[1];
    }
    return true;
}

/* A record's engine block (grain, DX7 voice, bowed or bubbles) into `prm`,
 * its own engine's only. Version 1 checks every block (each had its own
 * bytes); version 2 the engine's own (they share them). NULL: only checked. */
static bool take_params(const uint8_t *in, tiles_engine_params_t *prm) {
    const uint8_t engine = in[3];
    const bool v1 = in[2] == 1u;
    const uint8_t *e = &in[engine_at(in)];
    if (v1 || engine == SYNTH_ENGINE_GRAIN) {
        if (in[OFF_GRAIN] > TILES_GRAIN_SRC_TAPE || in[OFF_GRAIN + 1u] > 7u || in[OFF_GRAIN + 2u] > 127u) {
            return false;
        }
        uint8_t *grain = prm != NULL && engine == SYNTH_ENGINE_GRAIN ? (uint8_t *)&prm->grain : NULL;
        for (uint32_t i = 0; i < N_GRAIN; i++) {
            if (!take_f32(&in[OFF_GRAIN + 4u + 4u * i], &k_grain[i], grain)) {
                return false;
            }
        }
        if (grain != NULL) {
            prm->grain.source = in[OFF_GRAIN];
            prm->grain.slot = in[OFF_GRAIN + 1u];
            prm->grain.root = in[OFF_GRAIN + 2u];
        }
    }
    if (engine == SYNTH_ENGINE_BOWED) {
        if (e[0] >= TILES_BOWED_MATERIALS || e[1] < 1u || e[1] > TILES_BOWED_MODES) {
            return false;
        }
        uint8_t *bw = prm != NULL ? (uint8_t *)&prm->bowed : NULL;
        for (uint32_t i = 0; i < N_BOWED; i++) {
            if (!take_f32(&e[4u + 4u * i], &k_bowed[i], bw)) {
                return false;
            }
        }
        if (prm != NULL) {
            prm->bowed.material = e[0];
            prm->bowed.modes = e[1];
        }
    }
    if (engine == SYNTH_ENGINE_BUBBLE) {
        uint8_t *bb = prm != NULL ? (uint8_t *)&prm->bubble : NULL;
        for (uint32_t i = 0; i < N_BUBBLE; i++) {
            if (!take_f32(&e[4u + 4u * i], &k_bubble[i], bb)) {
                return false;
            }
        }
    }
    if (v1 || engine == SYNTH_ENGINE_FM) {
        static const field_t k_fm_db = {0u, 0.0f, 24.0f};
        float db[2] = {get_f32(&e[TILES_DX7_VOICE_BYTES + 1u]), get_f32(&e[TILES_DX7_VOICE_BYTES + 5u])};
        if (!isfinite(db[0]) || !isfinite(db[1])) {
            return false;
        }
        if (prm != NULL && engine == SYNTH_ENGINE_FM) {
            memcpy(prm->fm.dx7, e, TILES_DX7_VOICE_BYTES);
            prm->fm.pressure_db = db[0] < k_fm_db.lo ? k_fm_db.lo : db[0] > k_fm_db.hi ? k_fm_db.hi : db[0];
            prm->fm.slide_db = db[1] < k_fm_db.lo ? k_fm_db.lo : db[1] > k_fm_db.hi ? k_fm_db.hi : db[1];
        }
    }
    return true;
}

/* A layer number TILES can play (presets.h). */
static bool layer_valid(uint8_t id) {
    return id < TILES_PRESET_LAYER_FIRST + TILES_PRESET_FACTORY_LAYERS ||
           (id >= TILES_PRESET_LAYER_MORE && id < TILES_PRESET_LAYER_END);
}

bool tiles_preset_decode(const uint8_t in[TILES_PRESET_RECORD_BYTES], tiles_sound_t *out) {
    if (in[0] != MARK0 || in[1] != MARK1 || (in[2] != 1u && in[2] != VERSION) ||
        in[3] > (in[2] == 1u ? SYNTH_ENGINE_BOWED : SYNTH_ENGINE_PIANO)) {
        return false;
    }
    uint32_t name_len = 0;
    while (name_len < TILES_PRESET_NAME_MAX && in[OFF_NAME + name_len] != 0u) {
        uint8_t c = in[OFF_NAME + name_len];
        if (c < 0x20u || c > 0x7Eu) {
            return false;
        }
        name_len++;
    }
    const uint8_t *b = &in[OFF_BYTES];
    uint8_t layer = in[2] == 1u ? in[OFF_LAYER_V1] : in[OFF_V2 + 1u];
    if (name_len == 0u || !tiles_wt_bank_id_valid(b[0]) || b[1] > SYNTH_UNISON_MAX || b[2] > SYNTH_FILTER_LADDER24 ||
        b[3] > SYNTH_LEGATO || in[OFF_SHAPE] > SYNTH_LFO_RANDOM || in[OFF_EXTRA] > SYNTH_SUB_SQUARE ||
        in[OFF_EXTRA + 1u] > SYNTH_LFO_RANDOM || !layer_valid(layer)) {
        return false;
    }
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
        memcpy(out->name, &in[OFF_NAME], name_len);
    }
    synth_patch_t *p = out != NULL ? &out->patch : NULL;
    if (!take_patch(in, p) || !take_osc_b(in, p) || !take_params(in, out != NULL ? &out->params : NULL)) {
        return false;
    }
    if (out != NULL) {
        tiles_sound_fix(out);
    }
    return true;
}

/* ---- the store ---- */

static tiles_kv_t s_kv[TILES_PRESET_GROUPS];
static uint8_t s_stored[TILES_PRESET_SLOTS / 8u]; /* a bit a slot holding a record */
static uint8_t s_record[TILES_PRESET_RECORD_BYTES];

static bool stored(uint8_t slot) {
    return (s_stored[slot / 8u] >> (slot % 8u) & 1u) != 0u;
}

static void mark(uint8_t slot, bool on) {
    s_stored[slot / 8u] = (uint8_t)(on ? s_stored[slot / 8u] | 1u << (slot % 8u) : s_stored[slot / 8u] & ~(1u << (slot % 8u)));
}

/* Slot's record from flash into s_record. */
static bool read_record(uint8_t slot) {
    tiles_kv_t *kv = &s_kv[slot / TILES_PRESET_GROUP_SLOTS];
    tiles_kv_info_t info = tiles_kv_get_info(kv);
    if (kv->ops == NULL || info.newest < 0) {
        return false;
    }
    uint32_t at = TILES_KV_HEADER_SIZE + (uint32_t)(slot % TILES_PRESET_GROUP_SLOTS) * TILES_PRESET_RECORD_BYTES;
    return kv->ops->read((uint8_t)info.newest, at, s_record, TILES_PRESET_RECORD_BYTES);
}

void tiles_presets_init(const tiles_kv_ops_t *const ops[TILES_PRESET_GROUPS]) {
    memset(s_stored, 0, sizeof(s_stored));
    for (uint32_t g = 0; g < TILES_PRESET_GROUPS; g++) {
        tiles_kv_init(&s_kv[g], ops != NULL ? ops[g] : NULL);
        for (uint32_t k = 0; k < TILES_PRESET_GROUP_SLOTS; k++) {
            uint8_t slot = (uint8_t)(g * TILES_PRESET_GROUP_SLOTS + k);
            mark(slot, read_record(slot) && tiles_preset_decode(s_record, NULL));
        }
    }
}

bool tiles_preset_stored(uint8_t slot) {
    return slot < TILES_PRESET_SLOTS && stored(slot);
}

/* The sound's layer, copied in beside it with its engine settings (an
 * empty slot: none). */
static void load_layer(tiles_sound_t *s) {
    if (!takes_layer(&s->patch)) {
        return;
    }
    uint8_t id = s->patch.layer;
    if (id >= TILES_PRESET_LAYER_FIRST && id < TILES_PRESET_LAYER_MORE) {
        set_under(s, &g_factory_layers[id - TILES_PRESET_LAYER_FIRST]);
        return;
    }
    uint8_t slot = (uint8_t)(id < TILES_PRESET_LAYER_MORE ? id - 1u : id - TILES_PRESET_LAYER_MORE + 96u);
    if (stored(slot) && read_record(slot)) {
        memset(&s->under, 0, sizeof(s->under));
        memset(&s->under_params, 0, sizeof(s->under_params));
        if (take_patch(s_record, &s->under) && take_osc_b(s_record, &s->under) &&
            take_params(s_record, &s->under_params)) {
            set_under(s, &s->under);
        }
    } else if (slot < TILES_PRESET_FACTORY_SLOTS && g_factory_presets[slot].name != NULL) {
        set_under(s, &g_factory_presets[slot]);
    }
}

bool tiles_preset_get(uint8_t slot, tiles_sound_t *out) {
    if (slot >= TILES_PRESET_SLOTS) {
        return false;
    }
    if (stored(slot) && read_record(slot) && tiles_preset_decode(s_record, out)) {
        load_layer(out);
        return true;
    }
    if (slot < TILES_PRESET_FACTORY_SLOTS && g_factory_presets[slot].name != NULL) {
        tiles_sound_from_patch(out, &g_factory_presets[slot]);
        load_layer(out);
        return true;
    }
    return false;
}

bool tiles_preset_record(uint8_t slot, uint8_t out[TILES_PRESET_RECORD_BYTES]) {
    if (slot >= TILES_PRESET_SLOTS) {
        return false;
    }
    if (stored(slot) && read_record(slot) && tiles_preset_decode(s_record, NULL)) {
        memcpy(out, s_record, TILES_PRESET_RECORD_BYTES);
        return true;
    }
    if (slot < TILES_PRESET_FACTORY_SLOTS && g_factory_presets[slot].name != NULL) {
        const synth_patch_t *p = &g_factory_presets[slot];
        const void *own = p->grain != NULL ? (const void *)p->grain : p->fm != NULL ? (const void *)p->fm
                          : p->bowed != NULL ? (const void *)p->bowed : (const void *)p->bubble;
        encode_parts(p, own, p->name, out);
        return true;
    }
    return false;
}

uint8_t tiles_preset_name(uint8_t slot, char name[TILES_PRESET_NAME_MAX + 1u]) {
    memset(name, 0, TILES_PRESET_NAME_MAX + 1u);
    if (slot >= TILES_PRESET_SLOTS) {
        return TILES_TAG_NONE;
    }
    if (stored(slot) && read_record(slot) && tiles_preset_decode(s_record, NULL)) {
        memcpy(name, &s_record[OFF_NAME], TILES_PRESET_NAME_MAX);
        return s_record[2] >= 2u ? s_record[OFF_V2] : TILES_TAG_NONE;
    }
    if (slot < TILES_PRESET_FACTORY_SLOTS && g_factory_presets[slot].name != NULL) {
        strncpy(name, g_factory_presets[slot].name, TILES_PRESET_NAME_MAX);
        return g_factory_presets[slot].tag;
    }
    return TILES_TAG_NONE;
}

/* The slot's group rebuilt in `staging` with `record` (NULL: cleared) in
 * its place, written to the group's other sector. */
static tiles_preset_result_t write_slot(uint8_t slot, const uint8_t *record, uint8_t *staging) {
    if (slot >= TILES_PRESET_SLOTS) {
        return TILES_PRESET_ERR_SLOT;
    }
    tiles_kv_t *kv = &s_kv[slot / TILES_PRESET_GROUP_SLOTS];
    if (kv->ops == NULL) {
        return TILES_PRESET_ERR_NO_STORAGE;
    }
    const uint16_t len = (uint16_t)(TILES_PRESET_GROUP_SLOTS * TILES_PRESET_RECORD_BYTES);
    uint16_t got = 0, version = 0;
    if (!tiles_kv_read(kv, staging, len, &got, &version) || got != len) {
        memset(staging, 0, len);
    }
    uint8_t *at = &staging[(slot % TILES_PRESET_GROUP_SLOTS) * TILES_PRESET_RECORD_BYTES];
    if (record != NULL) {
        memcpy(at, record, TILES_PRESET_RECORD_BYTES);
    } else {
        memset(at, 0, TILES_PRESET_RECORD_BYTES);
    }
    if (tiles_kv_write(kv, staging, len, 1u) != TILES_KV_OK) {
        return TILES_PRESET_ERR_FLASH;
    }
    mark(slot, record != NULL);
    return TILES_PRESET_OK;
}

tiles_preset_result_t tiles_preset_put(uint8_t slot, const uint8_t record[TILES_PRESET_RECORD_BYTES],
                                       uint8_t *staging) {
    if (!tiles_preset_decode(record, NULL)) {
        return TILES_PRESET_ERR_RECORD;
    }
    return write_slot(slot, record, staging);
}

tiles_preset_result_t tiles_preset_clear(uint8_t slot, uint8_t *staging) {
    return write_slot(slot, NULL, staging);
}

/* How each group of sounds is felt; an engine's own for the rest. */
tiles_feel_t tiles_feel_of(const synth_patch_t *p) {
    static const tiles_feel_t k_group[TILES_TAG_FACTORY_COUNT] = {
        [TILES_TAG_NONE] = {0.9f, 0.7f, 0.5f},     [TILES_TAG_BASS] = {1.0f, 0.9f, 0.7f},
        [TILES_TAG_KEYS] = {0.9f, 0.8f, 0.3f},     [TILES_TAG_PLUCK] = {0.8f, 1.0f, 0.6f},
        [TILES_TAG_LEAD] = {0.9f, 0.7f, 0.5f},     [TILES_TAG_STRINGS] = {0.3f, 0.9f, 0.2f},
        [TILES_TAG_PAD] = {0.25f, 0.9f, 0.3f},     [TILES_TAG_TEXTURE] = {0.4f, 1.0f, 0.9f},
        [TILES_TAG_BUBBLES] = {0.5f, 1.0f, 1.0f},
    };
    static const tiles_feel_t k_engine[] = {
        [SYNTH_ENGINE_WAVETABLE] = {0.9f, 0.7f, 0.5f}, [SYNTH_ENGINE_FM] = {0.9f, 0.8f, 0.4f},
        [SYNTH_ENGINE_GRAIN] = {0.4f, 1.0f, 0.9f},     [SYNTH_ENGINE_BOWED] = {0.3f, 0.9f, 0.2f},
        [SYNTH_ENGINE_BUBBLE] = {0.5f, 1.0f, 1.0f},    [SYNTH_ENGINE_PIANO] = {0.9f, 0.8f, 0.3f},
    };
    if (p == NULL) {
        return k_group[TILES_TAG_NONE];
    }
    bool grouped = p->tag != TILES_TAG_NONE && p->tag < TILES_TAG_FACTORY_COUNT;
    tiles_feel_t f = grouped ? k_group[p->tag] : k_engine[p->engine <= SYNTH_ENGINE_PIANO ? p->engine : 0u];
    float *const at[3] = {&f.strike, &f.follow, &f.edge};
    for (uint32_t i = 0; i < 3u; i++) {
        if (p->feel[i] != TILES_FEEL_AS_MADE) {
            *at[i] = (float)(p->feel[i] - 1u) * (1.0f / 200.0f);
        }
    }
    return f;
}

const char *tiles_preset_result_name(tiles_preset_result_t r) {
    switch (r) {
    case TILES_PRESET_OK:
        return "ok";
    case TILES_PRESET_ERR_NO_STORAGE:
        return "no-storage";
    case TILES_PRESET_ERR_SLOT:
        return "slot";
    case TILES_PRESET_ERR_RECORD:
        return "record";
    default:
        return "flash";
    }
}
