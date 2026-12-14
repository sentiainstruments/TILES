#include "presets.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

/* ---- the record (README.md, "Preset record") ---- */

#define MARK0 'T'
#define MARK1 'P'
#define VERSION 1u
#define OFF_NAME 4u
#define OFF_BYTES 14u   /* bank, unison, filter, voice mode */
#define OFF_FLAGS 18u   /* phase reset, LFO synced, LFO retrigger */
#define OFF_SHAPE 19u
#define OFF_COMMON 20u  /* 42 floats */
#define OFF_GRAIN 188u  /* 3 bytes, the layer, 17 floats */
#define OFF_LAYER 191u
#define OFF_FM 260u     /* the DX7 voice, a pad byte, 2 floats; a bowed sound's block instead (OFF_BOWED) */
#define OFF_BOWED OFF_FM /* material, modes, 2 pad bytes, 16 floats */
#define OFF_EXTRA 424u  /* sub shape, LFO 2 shape and flags, a pad byte; 7 floats */
#define OFF_SHAPING 456u /* 9 floats: envelope to drive, fold, resonance; the high-pass; body; holds */
#define OFF_PRESSURE 492u /* 3 floats: Macro 1's resonance, drive, fold */
#define OFF_JOBS 504u /* 4 signed bytes: pressure to the LFO's rate, the chop, the hold, the space */
#define RECORD_END 508u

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
_Static_assert(OFF_BOWED + 4u + 4u * N_BOWED <= OFF_FM + TILES_DX7_VOICE_BYTES, "a bowed block fits the DX7 voice's bytes");
#define P(f, lo, hi) {(uint16_t)offsetof(synth_patch_t, f), lo, hi}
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
#undef P
#define N_SHAPING (sizeof(k_shaping) / sizeof(k_shaping[0]))
#define N_PRESSURE (sizeof(k_pressure) / sizeof(k_pressure[0]))
#define N_EXTRA (sizeof(k_extra) / sizeof(k_extra[0]))
#define N_COMMON (sizeof(k_common) / sizeof(k_common[0]))
#define N_GRAIN (sizeof(k_grain) / sizeof(k_grain[0]))
_Static_assert(OFF_COMMON + 4u * N_COMMON == OFF_GRAIN, "the common floats end where the grain block starts");
_Static_assert(OFF_GRAIN + 4u + 4u * N_GRAIN == OFF_FM, "the grain block ends where the FM block starts");
_Static_assert(OFF_FM + TILES_DX7_VOICE_BYTES + 1u + 8u == OFF_EXTRA, "the FM block's end");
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

void tiles_sound_fix(tiles_sound_t *s) {
    s->patch.name = s->name;
    s->patch.fm = s->patch.engine == SYNTH_ENGINE_FM ? &s->fm : NULL;
    s->patch.grain = s->patch.engine == SYNTH_ENGINE_GRAIN ? &s->grain : NULL;
    s->patch.bowed = s->patch.engine == SYNTH_ENGINE_BOWED ? &s->bowed : NULL;
    s->patch.under = s->patch.engine == SYNTH_ENGINE_WAVETABLE && s->patch.under != NULL ? &s->under : NULL;
}

/* A layer takes part in poly wavetable sounds, and is one itself. */
static bool takes_layer(const synth_patch_t *p) {
    return p->layer != 0u && p->engine == SYNTH_ENGINE_WAVETABLE && p->voice_mode == SYNTH_POLY;
}

static void set_under(tiles_sound_t *s, const synth_patch_t *layer) {
    if (layer->engine != SYNTH_ENGINE_WAVETABLE) {
        return;
    }
    if (layer != &s->under) {
        s->under = *layer;
    }
    s->under.name = NULL;
    s->under.layer = 0u;
    s->under.under = NULL;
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
    if (p->name != NULL) {
        strncpy(s->name, p->name, TILES_PRESET_NAME_MAX);
    }
    tiles_sound_fix(s);
}

/* A sound in parts (a factory patch points at its grain, FM or bowed
 * settings; NULL: zeros). */
static void encode_parts(const synth_patch_t *p, const tiles_grain_params_t *grain, const tiles_fm_patch_t *fm,
                         const tiles_bowed_params_t *bowed, const char *name, uint8_t out[TILES_PRESET_RECORD_BYTES]) {
    static const tiles_grain_params_t k_no_grain;
    static const tiles_fm_patch_t k_no_fm;
    grain = grain != NULL ? grain : &k_no_grain;
    fm = fm != NULL ? fm : &k_no_fm;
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
    out[OFF_GRAIN + 0u] = grain->source;
    out[OFF_GRAIN + 1u] = grain->slot;
    out[OFF_GRAIN + 2u] = grain->root;
    out[OFF_LAYER] = p->layer;
    for (uint32_t i = 0; i < N_GRAIN; i++) {
        put_f32(&out[OFF_GRAIN + 4u + 4u * i], *(const float *)((const uint8_t *)grain + k_grain[i].at));
    }
    if (p->engine == SYNTH_ENGINE_BOWED && bowed != NULL) {
        out[OFF_BOWED + 0u] = bowed->material;
        out[OFF_BOWED + 1u] = bowed->modes;
        for (uint32_t i = 0; i < N_BOWED; i++) {
            put_f32(&out[OFF_BOWED + 4u + 4u * i], *(const float *)((const uint8_t *)bowed + k_bowed[i].at));
        }
    } else {
        memcpy(&out[OFF_FM], fm->dx7, TILES_DX7_VOICE_BYTES);
        put_f32(&out[OFF_FM + TILES_DX7_VOICE_BYTES + 1u], fm->pressure_db);
        put_f32(&out[OFF_FM + TILES_DX7_VOICE_BYTES + 5u], fm->slide_db);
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
        float v = roundf(*(const float *)((const uint8_t *)p + k_jobs[i].at) / k_jobs[i].unit);
        out[OFF_JOBS + i] = (uint8_t)(int8_t)(v < -127.0f ? -127.0f : v > 127.0f ? 127.0f : v);
    }
}

void tiles_preset_encode(const tiles_sound_t *s, uint8_t out[TILES_PRESET_RECORD_BYTES]) {
    bool parts = s->patch.under == NULL; /* else the layer sits in their place */
    encode_parts(&s->patch, parts ? &s->grain : NULL, parts ? &s->fm : NULL, parts ? &s->bowed : NULL, s->name, out);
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
        p->layer = in[OFF_LAYER];
        p->sub_shape = in[OFF_EXTRA];
        p->lfo2.shape = in[OFF_EXTRA + 1u];
        p->lfo2.synced = (in[OFF_EXTRA + 2u] & 2u) != 0u;
        p->lfo2.retrigger = (in[OFF_EXTRA + 2u] & 4u) != 0u;
        for (uint32_t i = 0; i < 4u; i++) {
            float v = (float)(int8_t)in[OFF_JOBS + i] * k_jobs[i].unit;
            *(float *)((uint8_t *)p + k_jobs[i].at) = v < k_jobs[i].lo ? k_jobs[i].lo : v;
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

bool tiles_preset_decode(const uint8_t in[TILES_PRESET_RECORD_BYTES], tiles_sound_t *out) {
    if (in[0] != MARK0 || in[1] != MARK1 || in[2] != VERSION || in[3] > SYNTH_ENGINE_BOWED) {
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
    if (name_len == 0u || !tiles_wt_bank_id_valid(b[0]) || b[1] > SYNTH_UNISON_MAX || b[2] > SYNTH_FILTER_LADDER24 ||
        b[3] > SYNTH_LEGATO || in[OFF_SHAPE] > SYNTH_LFO_RANDOM || in[OFF_GRAIN] > TILES_GRAIN_SRC_TAPE ||
        in[OFF_GRAIN + 1u] > 7u || in[OFF_GRAIN + 2u] > 127u || in[OFF_EXTRA] > SYNTH_SUB_SQUARE ||
        in[OFF_EXTRA + 1u] > SYNTH_LFO_RANDOM ||
        in[OFF_LAYER] >= TILES_PRESET_LAYER_FIRST + TILES_PRESET_FACTORY_LAYERS) {
        return false;
    }
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
        memcpy(out->name, &in[OFF_NAME], name_len);
        out->grain.source = in[OFF_GRAIN];
        out->grain.slot = in[OFF_GRAIN + 1u];
        out->grain.root = in[OFF_GRAIN + 2u];
        memcpy(out->fm.dx7, &in[OFF_FM], TILES_DX7_VOICE_BYTES);
    }
    if (!take_patch(in, out != NULL ? &out->patch : NULL)) {
        return false;
    }
    uint8_t *grain = out != NULL ? (uint8_t *)&out->grain : NULL;
    for (uint32_t i = 0; i < N_GRAIN; i++) {
        if (!take_f32(&in[OFF_GRAIN + 4u + 4u * i], &k_grain[i], grain)) {
            return false;
        }
    }
    if (in[3] == SYNTH_ENGINE_BOWED) {
        if (in[OFF_BOWED] >= TILES_BOWED_MATERIALS || in[OFF_BOWED + 1u] < 1u ||
            in[OFF_BOWED + 1u] > TILES_BOWED_MODES) {
            return false;
        }
        uint8_t *bw = out != NULL ? (uint8_t *)&out->bowed : NULL;
        for (uint32_t i = 0; i < N_BOWED; i++) {
            if (!take_f32(&in[OFF_BOWED + 4u + 4u * i], &k_bowed[i], bw)) {
                return false;
            }
        }
        if (out != NULL) {
            out->bowed.material = in[OFF_BOWED];
            out->bowed.modes = in[OFF_BOWED + 1u];
        }
    }
    static const field_t k_fm_db = {0u, 0.0f, 24.0f};
    float db[2] = {get_f32(&in[OFF_FM + TILES_DX7_VOICE_BYTES + 1u]), get_f32(&in[OFF_FM + TILES_DX7_VOICE_BYTES + 5u])};
    if (!isfinite(db[0]) || !isfinite(db[1])) {
        return false;
    }
    if (out != NULL) {
        out->fm.pressure_db = db[0] < k_fm_db.lo ? k_fm_db.lo : db[0] > k_fm_db.hi ? k_fm_db.hi : db[0];
        out->fm.slide_db = db[1] < k_fm_db.lo ? k_fm_db.lo : db[1] > k_fm_db.hi ? k_fm_db.hi : db[1];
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

/* The sound's layer, copied in beside it (an empty or other engine's
 * slot: none). */
static void load_layer(tiles_sound_t *s) {
    if (!takes_layer(&s->patch)) {
        return;
    }
    uint8_t id = s->patch.layer;
    if (id >= TILES_PRESET_LAYER_FIRST) {
        set_under(s, &g_factory_layers[id - TILES_PRESET_LAYER_FIRST]);
        return;
    }
    uint8_t slot = (uint8_t)(id - 1u);
    if (stored(slot) && read_record(slot)) {
        memset(&s->under, 0, sizeof(s->under));
        if (take_patch(s_record, &s->under)) {
            set_under(s, &s->under);
        }
    } else if (g_factory_presets[slot].name != NULL) {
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
        encode_parts(p, p->grain, p->fm, p->bowed, p->name, out);
        return true;
    }
    return false;
}

void tiles_preset_name(uint8_t slot, char name[TILES_PRESET_NAME_MAX + 1u]) {
    memset(name, 0, TILES_PRESET_NAME_MAX + 1u);
    if (slot >= TILES_PRESET_SLOTS) {
        return;
    }
    if (stored(slot) && read_record(slot) && tiles_preset_decode(s_record, NULL)) {
        memcpy(name, &s_record[OFF_NAME], TILES_PRESET_NAME_MAX);
    } else if (slot < TILES_PRESET_FACTORY_SLOTS && g_factory_presets[slot].name != NULL) {
        strncpy(name, g_factory_presets[slot].name, TILES_PRESET_NAME_MAX);
    }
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
