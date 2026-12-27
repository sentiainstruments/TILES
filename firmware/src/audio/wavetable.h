#pragma once

/* Band-limited wavetables: each frame is stored once per octave, every
 * copy holding only the harmonics that stay below Nyquist for the notes
 * it plays (a mip-map). The three longest copies (256, 128, 64
 * harmonics: notes under ~435 Hz) are 4x their harmonics, the shorter
 * ones 8x and 16x. A single copy reads every one with a cubic B-spline;
 * unison reads the 4x ones with a quadratic one, the rest linearly.
 * Frames are built from spectra at load by inverse FFT. 16-bit, in RAM. */

#include <stdbool.h>
#include <stdint.h>

#define TILES_WT_FRAMES 8u
#define TILES_WT_LEVELS 9u /* 256, 128 ... 1 harmonics */
#define TILES_WT_TOP_HARMONICS 256u
#define TILES_WT_CUBIC_LEVELS 3u /* the 4x copies (the rest 8x or more; grains read those linearly) */
/* Every level of one frame, guard points included: one before a copy's
 * start, two after it (tiles_wt_level_offset() is its first sample). */
#define TILES_WT_FRAME_SAMPLES 2651u

/* Interleaved: sample i of every frame side by side, so one pointer reaches
 * the two frames a voice crossfades and the next sample of each. */
typedef struct {
    int16_t data[TILES_WT_FRAME_SAMPLES * TILES_WT_FRAMES];
    float gain; /* int16 -> float, same for every frame */
} tiles_wt_bank_t;

static inline int16_t tiles_wt_sample(const tiles_wt_bank_t *bank, uint32_t frame, uint32_t i) {
    return bank->data[i * TILES_WT_FRAMES + frame];
}

/* A frame's spectrum: amplitude and phase (radians) of harmonics 1..n. */
typedef struct {
    float amp[TILES_WT_TOP_HARMONICS];
    float phase[TILES_WT_TOP_HARMONICS];
} tiles_wt_spectrum_t;

/* Fills `spectrum` for frame `frame` (0..TILES_WT_FRAMES-1). */
typedef void (*tiles_wt_design_fn)(void *ctx, uint32_t frame, tiles_wt_spectrum_t *spectrum);

#define TILES_WT_FFT_MAX 1024u
#define TILES_WT_SCRATCH_FLOATS (2u * TILES_WT_FFT_MAX)

/* Builds every frame and level; each frame is brought to the same loudness
 * (RMS), then the bank scaled to fit 16 bits. `spectrum` and `scratch`
 * (TILES_WT_SCRATCH_FLOATS) are working space. */
void tiles_wt_build(tiles_wt_bank_t *bank, tiles_wt_design_fn design, void *ctx, tiles_wt_spectrum_t *spectrum,
                    float *scratch);

/* The same build a step at a time (a frame's design, or one level of it;
 * twice over: the bank's peak is measured first), so it can run between
 * other work;
 * `spectrum` and `scratch` are the builder's until it is done. */
typedef struct {
    tiles_wt_bank_t *bank;
    tiles_wt_design_fn design;
    void *ctx;
    tiles_wt_spectrum_t *spectrum;
    float *scratch;
    float peak;
    float frame_gain[TILES_WT_FRAMES];
    uint8_t pass, frame, level; /* level 0: the design, then 1 + each level */
} tiles_wt_builder_t;

void tiles_wt_build_begin(tiles_wt_builder_t *b, tiles_wt_bank_t *bank, tiles_wt_design_fn design, void *ctx,
                          tiles_wt_spectrum_t *spectrum, float *scratch);
/* True once the bank is built. */
bool tiles_wt_build_step(tiles_wt_builder_t *b);

/* The spectrum of one cycle of a waveform drawn in time: TILES_WT_FFT_MAX
 * samples in `scratch`'s first half (the rest is working space). */
void tiles_wt_analyze(float *scratch, tiles_wt_spectrum_t *spectrum);

/* Each level's log2 length and offset inside a frame, and the highest
 * note frequency it may play (cycles per sample); in RAM, filled by the
 * first tiles_wt_build(). */
extern uint8_t g_wt_level_bits[TILES_WT_LEVELS];
extern uint16_t g_wt_level_offset[TILES_WT_LEVELS];
extern float g_wt_level_max_f[TILES_WT_LEVELS];

void tiles_wt_init_levels(void);

/* The copy for a note: f is the highest frequency it will play in the
 * block (cycles per sample). */
static inline uint32_t tiles_wt_level(float f) {
    uint32_t level = 0;
    while (level < TILES_WT_LEVELS - 1u && f > g_wt_level_max_f[level]) {
        level++;
    }
    return level;
}

static inline uint32_t tiles_wt_level_offset(uint32_t level) {
    return g_wt_level_offset[level];
}

static inline uint32_t tiles_wt_level_bits(uint32_t level) {
    return g_wt_level_bits[level];
}

/* The library (audio/wavetable_banks.c): a preset names its bank by this
 * number, so they never move. Only TILES_WT_SLOTS are in RAM at once
 * (audio_engine.c builds the others when a sound needs them). */
enum {
    TILES_WT_BANK_CLASSIC = 0, /* sine, triangle, saw, square, pulses: subtractive */
    TILES_WT_BANK_GLASS,       /* sine to glassy organ partials: bells, airy pads */
    TILES_WT_BANK_VOICE,       /* vowels and digital sync sweeps: choirs, growls */
    TILES_WT_BANK_TALK,        /* eight vowels set for bass notes, closed to open: talking basses */
    TILES_WT_BANK_GROWL,       /* phase modulation, gentle to harsh: growls, metallic leads */
    TILES_WT_BANK_FOLD,        /* a sine folded harder and harder: grit, hard techno */
    TILES_WT_BANK_BITS,        /* a sine at fewer steps and levels: digital, lo-fi */
    TILES_WT_BANK_SWEEP,       /* a saw through a resonant low-pass, closed to open */
    TILES_WT_BANK_ORGAN,       /* drawbar registrations, soft to full: keys, organ stabs */
    TILES_WT_BANK_NEURO,       /* fed-back FM, synced saws, folds, rings: neuro, tearout */
    TILES_WT_BANK_HARD,        /* saws and squares driven into clipping, rings: heavy techno */
    TILES_WT_BANK_PIANO,       /* a struck string: frames 0-3 its low partials by key, 4-7 the high ones */
    TILES_WT_BANK_TINE,        /* a tine swinging wider past its pickup: electric piano, bells to bark */
    TILES_WT_BANK_REED,        /* a reed swinging nearer its plate: the other electric piano */
    TILES_WT_BANK_COUNT,
};
#define TILES_WT_NAME_MAX 7u
void tiles_wt_design(uint32_t bank, uint32_t frame, tiles_wt_spectrum_t *spectrum, float *scratch);
/* A factory bank's name; a user bank's first TILES_WT_NAME_MAX letters
 * ("" if empty). */
const char *tiles_wt_bank_name(uint32_t bank);

/* Imported wavetables (audio/wt_store.c) are banks TILES_WT_USER_FIRST
 * and up; 14 and 15 are kept for factory banks to come. An empty one plays
 * as the classic bank. Bank numbers stay under 32 (the engine's masks). */
#define TILES_WT_USER_FIRST 16u
#define TILES_WT_USER_BANKS 8u
#define TILES_WT_BANK_IDS (TILES_WT_USER_FIRST + TILES_WT_USER_BANKS)
_Static_assert(TILES_WT_BANK_COUNT <= TILES_WT_USER_FIRST && TILES_WT_BANK_IDS <= 32u, "bank numbers");

typedef struct {
    bool (*frame)(uint32_t user, uint32_t frame, float *out); /* TILES_WT_FFT_MAX samples; false: empty */
    const char *(*name)(uint32_t user);                       /* NULL: empty */
    uint32_t (*gen)(uint32_t user);                           /* changes with its contents */
} tiles_wt_user_source_t;

/* NULL (the computer's builds): every user bank reads empty. */
void tiles_wt_set_user_source(const tiles_wt_user_source_t *source);

/* A number a preset may hold: a factory bank or a user one, filled or not. */
bool tiles_wt_bank_id_valid(uint32_t bank);
/* The bank a sound with this number plays: itself if it has frames, else
 * the classic bank. */
uint32_t tiles_wt_bank_playable(uint32_t bank);
/* Changes when a user bank is imported over or deleted (0 for factory banks). */
uint32_t tiles_wt_bank_gen(uint32_t bank);
