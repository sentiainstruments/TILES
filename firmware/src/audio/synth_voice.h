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
enum { SYNTH_ENGINE_WAVETABLE = 0, SYNTH_ENGINE_FM, SYNTH_ENGINE_GRAIN, SYNTH_ENGINE_BOWED };
/* The sub's wave: CLASSIC frames 0 and 4. */
enum { SYNTH_SUB_SINE = 0, SYNTH_SUB_SQUARE };

struct tiles_grain_params; /* grain_voice.h */
struct tiles_bowed_params; /* bowed_voice.h */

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
 * bowed settings with the level, velocity, glide and fx from here. */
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
} synth_patch_t;

/* Per-note inputs, updated by the engine from MIDI. */
typedef struct {
    float note;      /* MIDI note + bend, semitones */
    float velocity;  /* 0..1 */
    float pressure;  /* 0..1: after the strike (synth_press_t) */
    float slide;     /* 0..1 (CC74) */
    float macro;     /* the track's Macro 2, -1..1 (0: as made); a bowed sound's bow place */
} synth_input_t;

typedef struct {
    const synth_patch_t *patch;
    uint32_t phase[SYNTH_UNISON_MAX];
    uint32_t inc[SYNTH_UNISON_MAX]; /* at `semis` */
    float ratio[SYNTH_UNISON_MAX];
    float gain_l[SYNTH_UNISON_MAX], gain_r[SYNTH_UNISON_MAX];
    uint32_t table_offset;  /* the mip level for `semis`, in a bank's data */
    uint32_t fshift;        /* phase >> fshift = table index << 14 | fraction */
    uint32_t xf_offset;     /* the level it left, faded out over XF_STEPS (a hop without a step) */
    uint8_t xf_fshift, xf_left;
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
    float strike;           /* the strike's brightness left, octaves (synth_strike_oct()) */
    float hand;             /* the player's own vibrato (synth_hand_follow()) */
} synth_voice_t;

/* The engine's shared state the voices read. */
typedef struct {
    const tiles_wt_bank_t *banks[TILES_WT_BANK_IDS]; /* by number: factory, then user (wavetable.h) */
    float beats_per_second;
    const int16_t *tape;  /* the granular tape (NULL: none), full scale 32768 */
    uint32_t tape_frames; /* of it loaded so far */
    float tape_gain;      /* brings what it holds to one loudness */
} synth_context_t;

void synth_voice_start(synth_voice_t *v, const synth_patch_t *patch, const synth_input_t *in, uint32_t seed,
                       bool legato);
/* lift: 0..1, or SYNTH_LIFT_NONE. */
void synth_voice_release(synth_voice_t *v, float lift);
void synth_voice_kill(synth_voice_t *v);

static inline bool synth_voice_active(const synth_voice_t *v) {
    return v->amp.stage != SYNTH_ENV_IDLE;
}

/* The level of the amp envelope now (what the stealing order compares). */
static inline float synth_voice_level(const synth_voice_t *v) {
    return v->amp.value;
}

/* Adds n (a multiple of SYNTH_CTRL) frames into l and r. */
void synth_voice_render(synth_voice_t *v, const synth_context_t *ctx, const synth_input_t *in, float *l, float *r,
                        uint32_t n);
