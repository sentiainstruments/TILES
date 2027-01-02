#pragma once

/* The wavetable engine's voice: up to 3 unison copies reading a band-
 * limited wavetable, drive and wavefold, a state-variable or ladder
 * filter, two envelopes, an LFO, glide. Pressure opens the filter and
 * sweeps the wavetable, slide (CC74) moves the timbre, bend is pitch
 * (docs/architecture/synth-engines.md). Plain C, tested on the computer
 * (test/test_synth.c). */

#include "fm_voice.h"
#include "fx.h"
#include "synth_dsp.h"
#include "wavetable.h"

#include <stdbool.h>
#include <stdint.h>

#define SYNTH_UNISON_MAX 7u

enum { SYNTH_FILTER_LP12 = 0, SYNTH_FILTER_BP12, SYNTH_FILTER_HP12, SYNTH_FILTER_LADDER24 };
enum { SYNTH_POLY = 0, SYNTH_MONO, SYNTH_LEGATO };
enum {
    SYNTH_ENGINE_WAVETABLE = 0,
    SYNTH_ENGINE_FM,
    SYNTH_ENGINE_GRAIN,
    SYNTH_ENGINE_BOWED,
    SYNTH_ENGINE_BUBBLE,
    SYNTH_ENGINE_PIANO,
};
/* The sub's wave: CLASSIC frames 0 and 4. */
enum { SYNTH_SUB_SINE = 0, SYNTH_SUB_SQUARE };

struct tiles_grain_params; /* grain_voice.h */
struct tiles_bowed_params; /* bowed_voice.h */
struct tiles_bubble_params; /* bubble_voice.h */

/* The routing (edited in the companion app, played here): a source times
 * `amount` (thousandths of the destination's unit) added to a destination,
 * every control step. The wavetable engine takes every pair; the other
 * engines the sources without an LFO or envelope, onto pitch, level, morph,
 * the layer's balance and the feel (audio_engine.c). They fill from the first: an
 * empty one ends them. */
enum {
    SYNTH_SRC_NONE = 0,
    SYNTH_SRC_VELOCITY, /* 0..1 */
    SYNTH_SRC_PRESSURE, /* 0..1, after the strike */
    SYNTH_SRC_TILT,     /* 0..1: the tilt that isn't bend (slide, CC74) */
    SYNTH_SRC_BEND,     /* -1..1: an octave down or up */
    SYNTH_SRC_LFO1,     /* -1..1 */
    SYNTH_SRC_LFO2,
    SYNTH_SRC_MOD_ENV,  /* 0..1 */
    SYNTH_SRC_AMP_ENV,
    SYNTH_SRC_MOTION,   /* 0..1: the track's motion (a physics mode's, CC 1) */
    SYNTH_SRC_RANDOM,   /* -1..1, drawn at each note */
    SYNTH_SRC_KEY,      /* octaves from middle C */
    SYNTH_SRC_COUNT,
};
enum {
    SYNTH_DST_NONE = 0,
    SYNTH_DST_PITCH,     /* semitones */
    SYNTH_DST_LEVEL,     /* x (1 + this), from silence to louder */
    SYNTH_DST_MORPH,     /* the engine's morph (its macro: wave place, FM brightness, grain place, bow place, bubble size) */
    SYNTH_DST_LAYER,     /* the note's balance between the sound and its layer */
    SYNTH_DST_CUTOFF,    /* octaves */
    SYNTH_DST_RESONANCE, /* 0..1 */
    SYNTH_DST_WAVE,      /* A's place, table widths */
    SYNTH_DST_WAVE_B,    /* B's place */
    SYNTH_DST_MIX,       /* B's share */
    SYNTH_DST_DRIVE,     /* 0..8 */
    SYNTH_DST_FOLD,      /* 0..1 */
    SYNTH_DST_RING,      /* octaves on both envelopes' decays, as the note starts (velocity, random and key only) */
    SYNTH_DST_FEEL,      /* the motor under the pad, 0..1 (feel.h) */
    SYNTH_DST_COUNT,
};
#define SYNTH_ROUTES 16u
typedef struct {
    uint8_t src, dst;
    int16_t amount;
} synth_route_t;

static inline bool synth_route_set(const synth_route_t *routes, uint32_t i) {
    return i < SYNTH_ROUTES && routes[i].src != SYNTH_SRC_NONE;
}

/* LFO rate: free in Hz, or synced to the tempo as beats per cycle. */
typedef struct {
    uint8_t shape;
    bool synced;
    float rate; /* Hz, or beats per cycle when synced (0.25 = a 1/16 note) */
    bool retrigger;
    float delay_ms; /* fades in after this (vibrato) */
} synth_lfo_cfg_t;

/* A sound. An FM one (engine SYNTH_ENGINE_FM) plays its DX7 voice and
 * uses only voice_mode, glide, the levels and fx from here; a granular one
 * (SYNTH_ENGINE_GRAIN) adds its grain settings and reads `wave` as the
 * grains' place (grain_voice.h); a bowed one (SYNTH_ENGINE_BOWED) plays its
 * bowed settings with the level, velocity, glide and fx from here; the
 * recorded piano (SYNTH_ENGINE_PIANO) reads `wave` as the velocity its loud
 * recordings begin at (1: never) and plays the levels, the amp's attack and
 * release, what moves the cutoff, pressure_hold and fx from here. */
typedef struct synth_patch {
    const char *name;
    uint8_t engine;
    const tiles_fm_patch_t *fm;
    const struct tiles_grain_params *grain;
    const struct tiles_bowed_params *bowed; /* SYNTH_ENGINE_BOWED: the bow and the string (bowed_voice.h) */
    uint8_t bank;
    /* Wavetable position 0..1 and what moves it (in table widths). */
    float wave, wave_pressure, wave_slide, wave_env, wave_lfo;
    uint8_t unison;     /* 1..7 */
    float detune_cents; /* outer copies, +- */
    float width;        /* their stereo spread 0..1 */
    bool phase_reset;   /* every note starts in phase (plucks, basses) */
    float drive;        /* 0 = clean; up to ~4 */
    float fold;         /* 0..1 */
    uint8_t filter;
    float cutoff_hz, resonance;
    float key_track;    /* 0..1: cutoff follows the note */
    float env_oct;      /* filter envelope, octaves */
    float velocity_oct; /* velocity opens it */
    float pressure_oct; /* pressure opens it */
    float slide_oct;
    float lfo_oct;
    synth_adsr_t amp, mod;
    synth_lfo_cfg_t lfo;
    float vibrato_cents; /* LFO to pitch */
    float pitch_env_semis, pitch_env_ms; /* a dive at the start (hoover, kick-like basses) */
    uint8_t voice_mode;
    float glide_ms;
    float level;
    float velocity_level; /* 0..1: how much velocity sets the level */
    float pressure_level; /* 0..1: pressure adds this much level */
    float drift_cents;    /* slow random pitch wander, 0 = tight */
    tiles_fx_amounts_t fx; /* its effects: sends, inserts, pump */
    /* The wavetable voice's extras: white noise and a sub an octave down
     * into the filter (0..1 against the wave), not driven; a second LFO
     * to cutoff (octaves), wave, pitch (cents) and level (0..1 tremolo). */
    float noise;
    float sub;
    uint8_t sub_shape;
    synth_lfo_cfg_t lfo2;
    float lfo2_oct, lfo2_wave, lfo2_cents, lfo2_level;
    /* The mod envelope on the drive (adds up to this, 0..8), the fold and
     * the resonance (0..1); a 12 dB high-pass before the filter (hp_hz 0:
     * none), hp_follow its share of the filter's movement (0: fixed). */
    float drive_env, fold_env, res_env;
    float hp_hz, hp_resonance, hp_follow;
    float body; /* the band-pass only: its low-pass mixed in, 0..1 */
    /* Macro 1, the rest of what pressure moves (with level, cutoff and
     * wave above): added at full pressure to the resonance, the drive
     * and the fold. Granular sounds take the resonance. */
    float pressure_res, pressure_drive, pressure_fold;
    /* More jobs for pressure: the LFO's rate (octaves; a synced one steps
     * through the note values), a chop at LFO 2's rate (0..1), the held
     * note's level (over 0: what died away comes back, 1 in full; under 0:
     * it waits for pressure, -1 silent without), and the track's reverb
     * and delay sends (x 1 + this). */
    float pressure_rate, pressure_gate, pressure_hold, pressure_space;
    /* A second wavetable sound under every note of a poly one: 0 none,
     * 1-96 a preset slot's, then TILES's own (presets.h). `under` is its
     * RAM copy, set when the sound is loaded. */
    uint8_t layer;
    const struct synth_patch *under;
    /* Oscillator B: a second wavetable mixed with the first (A) before the
     * shaping and the filter. `mix` 0 plays A alone (B costs nothing), 1 B
     * alone; pressure and slide move it. B takes `b_follow` of A's wave
     * movement (1 the same, -1 the opposite), shares A's width and phase
     * reset, and has up to SYNTH_B_UNISON_MAX copies of the voice's 7.
     * With one copy each, the width sets A left and B right. */
    uint8_t b_bank;
    uint8_t b_unison;
    float mix, mix_pressure, mix_slide;
    float b_wave, b_follow;
    float b_semis, b_cents; /* B's pitch against the note */
    float b_detune_cents;   /* its outer copies, +- */
    /* A hybrid: a note's balance between this sound and its layer (any
     * engine), layer_balance + layer_pressure x pressure, -1..1: under 0
     * the layer fades, over 0 this sound does (both whole at 0). The tilt
     * that isn't bend moves the layer's morph by layer_tilt. */
    float layer_balance, layer_pressure, layer_tilt;
    const struct tiles_bubble_params *bubble; /* SYNTH_ENGINE_BUBBLE: its bubbles (bubble_voice.h) */
    synth_route_t routes[SYNTH_ROUTES];
    uint8_t tag; /* its group in the sound list (presets.h, TILES_TAG_*) */
    /* The rest in bytes (a sound is kept in RAM up to 16 times), written
     * with SYNTH_SHARE (0..1) and SYNTH_STEPS (semitones).
     * A's form, made of shifted reads of its wave (meant for a saw, frame
     * 3 of CLASSIC): a pulse `pulse` wide (a share, 0 off), its width
     * moved by LFO 1 and the mod envelope; or hard sync, A running `sync`
     * semitones above the note (0 off) and restarting with its every
     * cycle, the distance moved by the mod envelope, pressure and slide.
     * Sync wins, and plays one copy. */
    int8_t pulse, pulse_lfo, pulse_env;
    int8_t sync, sync_env, sync_pressure, sync_slide;
    /* A share, 0 tight: how far each note's oscillators, cutoff and
     * envelope times stray from the sound's, as an analog polysynth's
     * voices do. */
    int8_t loose;
    bool pitch_env_a; /* the pitch envelope moves A only (a brass's blip) */
    uint8_t feel[3];  /* how the pad under the finger feels it (feel.h): 0 as its kind does, else 1 + 200ths */
} synth_patch_t;

/* A patch's bytes, and back (constants, so they round). */
#define SYNTH_SHARE(x) ((int8_t)((x) * 127.0f + ((x) < 0.0f ? -0.5f : 0.5f)))
#define SYNTH_STEPS(x) ((int8_t)((x) * 4.0f + ((x) < 0.0f ? -0.5f : 0.5f)))
#define SYNTH_OF_SHARE(b) ((float)(b) * (1.0f / 127.0f))
#define SYNTH_OF_STEPS(b) ((float)(b) * 0.25f)

enum { SYNTH_FORM_PLAIN = 0, SYNTH_FORM_PULSE, SYNTH_FORM_SYNC };
static inline uint8_t synth_patch_form(const synth_patch_t *p) {
    return p->sync > 0 ? SYNTH_FORM_SYNC : p->pulse > 0 ? SYNTH_FORM_PULSE : SYNTH_FORM_PLAIN;
}

#define SYNTH_B_UNISON_MAX 3u

/* B plays (its mix can rise above 0). */
static inline bool synth_patch_has_b(const synth_patch_t *p) {
    return p->mix > 0.0f || p->mix_pressure > 0.0f || p->mix_slide > 0.0f;
}

/* Per-note inputs, updated by the engine from MIDI. */
typedef struct {
    float note;      /* MIDI note + bend, semitones */
    float velocity;  /* 0..1 */
    float pressure;  /* 0..1: after the strike (synth_press_t) */
    float slide;     /* 0..1 (CC74) */
    float macro;     /* the engine's morph, -1..1 (0: as made): Macro 2, the tilt for a layer */
    float bend;      /* -1..1 of the range */
    float motion;    /* 0..1: the track's (CC 1) */
} synth_input_t;

/* Where an oscillator reads its bank: the mip level for the pitch, and
 * the level it left, faded out over a few steps (a hop without a step). */
typedef struct {
    uint32_t table_offset;
    uint32_t xf_offset;
    uint8_t fshift; /* phase >> fshift = table index << 14 | fraction */
    uint8_t xf_fshift, xf_left;
} synth_wt_read_t;

typedef struct {
    const synth_patch_t *patch;
    /* A's copies first, then B's. */
    uint32_t phase[SYNTH_UNISON_MAX];
    uint32_t inc[SYNTH_UNISON_MAX]; /* at `semis` */
    float ratio[SYNTH_UNISON_MAX];
    float gain_l[SYNTH_UNISON_MAX], gain_r[SYNTH_UNISON_MAX];
    synth_wt_read_t rd[2];  /* A, B */
    uint8_t b_copies;       /* 0: no B */
    uint8_t form;           /* A's (SYNTH_FORM_*) */
    float form_pos;         /* its pulse width, or sync's ratio, last control step */
    float b_wave_pos;       /* B's last frame position */
    float semis;            /* the pitch the increments are for */
    synth_env_t amp, mod;
    synth_svf_t svf;        /* coefficients, and the left channel's state */
    synth_ladder_t ladder;  /* the same */
    float right[4];         /* the right channel's filter state (copies spread) */
    synth_svf_t hp;         /* the high-pass, and its left channel's state */
    float hp_right[2];
    float oct, res;         /* the cutoff octaves and resonance the coefficients are for */
    float hp_oct;
    float oct_base;         /* velocity's share, fixed for the note */
    float level_base;       /* level and velocity, fixed for the note */
    bool lfo_used, mod_used, lfo2_used;
    float lfo_phase, lfo_held, lfo_fade, lfo_step;
    uint32_t lfo_delay_steps, elapsed_steps;
    float pitch_env, pitch_env_k; /* semitones now, decay per step */
    float pitch;            /* the note glided so far */
    float glide_coef;
    float pressure_s, slide_s; /* smoothed */
    float level;            /* last control step's output level */
    float wave_pos;         /* last control step's frame position */
    float drift, drift_target;
    float var_oct, var_env; /* its own cutoff offset and envelope-time scale, drawn at a new note */
    uint32_t rng;
    uint32_t sub_phase, sub_inc;
    uint32_t sub_offset, sub_fshift; /* its mip level for the pitch */
    uint8_t copies_cap;     /* set before a start: at most this many copies (0: the sound's) */
    uint8_t copies;         /* the copies it plays */
    float lfo2_phase, lfo2_held, lfo2_step;
    /* The drive's and folder's last input, per channel (synth_sat_adaa()). */
    float sat_x[2], fold_x[2];
    float drive_now, fold_now; /* the shapers' amounts this step */
    float feel_now;            /* the routes' feel */
    uint16_t route_dsts;    /* a bit for each destination its sound's routes reach */
    float random;           /* -1..1 for the routes, drawn at its start */
    float strike;           /* the strike's brightness left, octaves (synth_strike_oct()) */
    float hand;             /* the player's own vibrato (synth_hand_follow()) */
} synth_voice_t;

/* The engine's shared state the voices read. */
typedef struct {
    const tiles_wt_bank_t *banks[TILES_WT_BANK_IDS]; /* by number: factory, then user (wavetable.h) */
    float beats_per_second;
    float unpack; /* the most a granular voice may unpack of a packed recording, samples a sample; 0: all it asks */
} synth_context_t;

/* What every note of a sound starts with, worked out once: the slow part
 * (powers and exponentials), done when the sound is picked. */
typedef struct {
    const synth_patch_t *patch;
    uint8_t copies, b_copies, form;
    bool lfo_used, mod_used, lfo2_used;
    uint16_t route_dsts;
    float ratio[SYNTH_UNISON_MAX], gain_l[SYNTH_UNISON_MAX], gain_r[SYNTH_UNISON_MAX];
    float wave_pos, b_wave_pos, lfo_step, lfo2_step, glide_coef, pitch_env_k;
    uint32_t lfo_delay_steps;
} synth_ready_t;

/* copies_cap as the voice's (0: all of the sound's). */
void synth_voice_prepare(synth_ready_t *s, const synth_patch_t *patch, uint32_t copies_cap);
/* ready: the sound's, or NULL (or another's): worked out here. */
void synth_voice_start(synth_voice_t *v, const synth_patch_t *patch, const synth_ready_t *ready, const synth_input_t *in,
                       uint32_t seed, bool legato);
/* lift: 0..1, or SYNTH_LIFT_NONE. */
void synth_voice_release(synth_voice_t *v, float lift);

static inline bool synth_voice_active(const synth_voice_t *v) {
    return v->amp.stage != SYNTH_ENV_IDLE;
}

/* The level of the amp envelope now (what the stealing order compares). */
static inline float synth_voice_level(const synth_voice_t *v) {
    return v->amp.value;
}

/* Adds n (a multiple of SYNTH_CTRL) frames into l and r; l NULL: it goes on
 * (envelopes, pitch, phases) with nothing rendered. */
void synth_voice_render(synth_voice_t *v, const synth_context_t *ctx, const synth_input_t *in, float *l, float *r,
                        uint32_t n);
