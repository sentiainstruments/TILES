#include "audio_engine.h"

#include "audio_hot.h"
#include "drum_synth.h"
#include "fx.h"
#include "master.h"
#include "fx_memory.h"
#include "bowed_voice.h"
#include "bubble_voice.h"
#include "piano_voice.h"
#include "grain_voice.h"
#include "presets.h"
#include "midi_channels.h"
#include "sampler.h"
#include "flash_staging.h"
#include "synth_voice.h"
#include "wavetable.h"

#include <math.h>
#include <string.h>

/* Small rather than fast (RAM): the odd block, or a short loop. */
#if defined(__clang__)
#define SMALL __attribute__((noinline))
#else
#define SMALL __attribute__((noinline, optimize("Os")))
#endif
/* Frames per block: a control step of the voices (SYNTH_CTRL); MIDI lands
 * on a block. */
#define BLOCK_FRAMES 16u
_Static_assert(BLOCK_FRAMES % SYNTH_CTRL == 0u, "whole control steps a block");
/* Several loud voices reach the soft clip's knee. */
#define MIX_GAIN 0.3f
/* The note stack of a mono track (notes held, newest last). */
#define MONO_STACK 8u
/* A loop's notes this close (8 ms) are a chord: sent together, each waits
 * for the one before to start, and for old voices to fade. */
#define TOGETHER_BLOCKS 24u
/* A full-scale drum sample alone stays below the knee (about -6 dBFS). */
#define DRUM_GAIN 0.5f
/* Measured costs follow the live timing over ~16 blocks. */
#define COST_SMOOTHING (1.0f / 16.0f)
/* The load the guard compares, smoothed over ~8 blocks (2.7 ms): a USB
 * interrupt landing in one block isn't an overload. */
#define LOAD_SMOOTHING (1.0f / 8.0f)
/* The smoothed load over the ceiling this many blocks running: end a voice. */
#define GUARD_BLOCKS 3u
/* A block that took this many times its own length was paused (a flash
 * write), not loaded: not learned from. */
#define PAUSED_RATIO 1.5f
/* No voice starts or stops on a step: every one comes in over 2 ms (a low
 * note's longer waves take up to 5) and, given away, goes out over 5. */
#define EDGE_IN_MIN 6.0f  /* blocks */
#define EDGE_IN_MAX 15.0f
#define EDGE_OUT (1.0f / 15.0f)
/* A sound with an attack this slow rises from where it is when its note is
 * struck again; a quicker one starts afresh while the old one fades. */
#define RISE_MS 20.0f
#define LEVEL_STEP (1.0f / 15.0f) /* a track's level moves this much a block at most: a mute takes 5 ms */
#define FX_STEP 0.06f             /* its effects' amounts, a block: ~5 ms */
#define RINGS 3e-5f               /* -90 dB: a track's effects and body rest below it */

enum { VOICE_OFF = 0, VOICE_ON, VOICE_HELD, VOICE_RELEASE };

typedef struct {
    uint8_t state;
    uint8_t channel;
    uint8_t note;
    uint8_t track;
    bool lane;      /* a sequencer lane's note, not a played one */
    bool fast;      /* given away: fading out */
    bool marked;    /* chosen to give way, while a note-on decides */
    uint8_t lift;   /* its note-off's release velocity (0: none), for a release the pedal held */
    bool layer;     /* the second sound of a layered note: it comes and goes with its `pair` */
    bool whole;     /* one of a chord's notes on a one-note sound: apart from its one voice */
    uint8_t engine;      /* whose state `u` holds */
    uint8_t pair;   /* the note's other voice, while their ages match (pair_of()) */
    bool unheard;   /* a tail buried in the mix: out in 5 ms, then it goes on unrendered (listen()) */
    bool still;     /* at no level, its last block wasn't rendered */
    uint8_t turns;  /* times it has been measured (listen()), 255 at most */
    float share;    /* its part of its track's cost: less when it started with fewer copies */
    float detune;   /* its own few cents, drawn at each note (VOICE_DETUNE) */
    float velocity; /* 0..1 */
    float poly;     /* poly pressure 0..1 */
    synth_press_t press; /* pressure after the strike */
    float random;   /* -1..1, drawn at its start: the routes' RANDOM */
    float gain;     /* the balance, level and edge its last block ended on (not the wavetable's level) */
    float edge, edge_step; /* how far in it is, 0..1, and what a block adds */
    float all, highs; /* the most energy a block, whole and its slopes', at level 1 */
    float leant;      /* the slide and the tilt it went unheard at */
    uint32_t age;
    const synth_patch_t *patch; /* the sound it started with (NULL: none yet) */
    union {
        synth_voice_t sv; /* SYNTH_ENGINE_WAVETABLE */
        tiles_fm_voice_t fm;
        tiles_grain_voice_t gr;
        tiles_bowed_voice_t bw;
        tiles_bubble_voice_t bb;
        tiles_piano_voice_t pn;
    } u;
} voice_t;
_Static_assert(sizeof(tiles_bowed_voice_t) <= sizeof(synth_voice_t), "a bowed voice fits the slot: no RAM of its own");
_Static_assert(sizeof(tiles_bubble_voice_t) <= sizeof(synth_voice_t), "a bubble voice fits the slot");
_Static_assert(sizeof(tiles_piano_voice_t) <= sizeof(synth_voice_t), "a piano voice fits the slot");

typedef struct {
    uint8_t channel, note, velocity;
} held_note_t;

static voice_t s_voice[TILES_AUDIO_VOICES];

/* What each track's bubbles follow; the song's beat, and sixteenths into it. */
static tiles_bubble_world_t s_bubbles[TILES_AUDIO_TRACKS];
static uint32_t s_beat;
static float s_in_beat;

/* Notes with room in the budget but no slot yet, or a full core: they start
 * as the voices giving way fade out, 5 ms at most. */
typedef struct {
    uint8_t channel, note, velocity, track, copies;
    bool lane, whole;
} waiting_t;
#define WAITING_MAX 8u
static waiting_t s_wait[WAITING_MAX];
static uint8_t s_waiting;

/* A note's start is code from flash, 0.3-0.4 ms: put up for the other core
 * while the sound goes on, its voices off until it is done. No MIDI is
 * taken and no other note starts meanwhile. */
typedef struct {
    uint32_t state; /* JOB_* */
    waiting_t w;
    voice_t *v, *l;
    const synth_patch_t *patch, *layer;
    uint8_t blocks; /* waited so far */
} start_job_t;
static start_job_t s_start;

static float s_bend[16];     /* semitones */
static float s_pressure[16]; /* channel pressure: 1 a full press, up to 2 */
static float s_slide[16];    /* CC74 0..1 */
static volatile float s_motion[TILES_AUDIO_TRACKS]; /* CC 1, 0..1: a physics mode's motion */
static bool s_sustain[16];
static uint8_t s_bend_range[16]; /* semitones a full bend means */
#define STRING_BEND_DOWN 4u /* semitones a string always has the memory to bend down */
static uint8_t s_bend_reach = STRING_BEND_DOWN;
static uint32_t s_age;
static uint8_t s_track_patch[TILES_AUDIO_TRACKS]; /* its preset slot, or TILES_AUDIO_PATCH_BANK */
static volatile uint8_t s_live_track = TILES_AUDIO_TRACKS;
static volatile uint8_t s_world_track = 3u;
static const synth_patch_t *s_track_sound[TILES_AUDIO_TRACKS];
static volatile float s_macro[TILES_AUDIO_TRACKS]; /* Macro 2, -1..1: 0 with each new sound */

/* Each track's sound, a RAM copy (presets.h): two, so voices still fading
 * from the last one keep theirs while core 0 fills the other
 * (tiles_audio_engine_sound_load()). */
static tiles_sound_t s_sound[TILES_AUDIO_TRACKS][2];
static volatile uint8_t s_sound_next[TILES_AUDIO_TRACKS];   /* the one the next load fills */
static volatile bool s_sound_pending[TILES_AUDIO_TRACKS];   /* filled, not yet switched to */
/* Their notes' starts, worked out when a sound is loaded: the sound's and
 * its layer's; and the track's last thinner one (a wide chord's). */
static synth_ready_t s_ready[TILES_AUDIO_TRACKS][2][2], s_ready_thin[TILES_AUDIO_TRACKS];
static uint8_t s_sound_slot[TILES_AUDIO_TRACKS];            /* the pending one's preset slot */
static held_note_t s_mono_held[TILES_AUDIO_TRACKS][MONO_STACK];
static uint8_t s_mono_count[TILES_AUDIO_TRACKS];
/* Blocks rendered, and at which each track's one voice last got a note. */
static uint32_t s_blocks;
static uint32_t s_mono_at[TILES_AUDIO_TRACKS];

/* The wavetables in RAM: whichever library banks the sounds want
 * (TILES_WT_BANK_*); the classic one too for a sub or an empty user bank.
 * s_ctx.banks[] points at a bank's slot, NULL while it is in none. Core 0
 * builds into an unhooked slot a step at a time (service()); a slot is
 * emptied only once no sound wants its bank, no voice plays it and core 1
 * isn't mid-render with its pointer. The bowed strings and their bodies
 * live in a slot too, as a bank of their own (BANK_STRINGS): the tracks'
 * body nets, then units of line memory. */
#define BANK_STRINGS TILES_WT_BANK_IDS
#define BANKS_ALL (TILES_WT_BANK_IDS + 1u)
_Static_assert(BANKS_ALL <= 32u, "a bit a bank");
#define STRING_UNITS ((sizeof(tiles_wt_bank_t) / sizeof(int16_t) - TILES_AUDIO_TRACKS * TILES_BODY_NET_SAMPLES) / TILES_STRING_UNIT)
_Static_assert(STRING_UNITS >= TILES_AUDIO_VOICES, "a string for every voice");
static int16_t *s_strings; /* that slot (NULL: in none) */
static synth_context_t s_ctx;
static tiles_wt_bank_t s_slots[TILES_AUDIO_WT_SLOTS];
static int8_t s_slot_bank[TILES_AUDIO_WT_SLOTS]; /* -1: empty */
static uint32_t s_slot_gen[TILES_AUDIO_WT_SLOTS]; /* a user bank's contents it was built from */
static uint32_t s_aliased; /* empty user banks, reading the classic one wherever it is */
static uint32_t s_slot_used[TILES_AUDIO_WT_SLOTS]; /* when a sound last wanted it: the oldest goes first */
static uint32_t s_use_clock;
/* A step of the build leaves nothing in its scratch: the saves' buffer. */
_Static_assert(TILES_WT_SCRATCH_FLOATS * sizeof(float) <= TILES_WORK_BYTES, "a build step fits the work buffer");
static float *build_scratch(void) {
    return (float *)(void *)tiles_flash_staging();
}
static tiles_wt_spectrum_t s_build_spectrum;
static struct {
    tiles_wt_builder_t b;
    int8_t slot, bank;     /* building (slot -1: not) */
    uint32_t gen;          /* the user bank's contents it builds */
    int8_t retire;         /* a slot being emptied (-1: none): its bank unhooked, */
    uint32_t retire_seq;   /* core 1 mid-render then */
    uint32_t start_us, step_us, last_ms;
} s_build = {.slot = -1, .retire = -1};
static volatile uint32_t s_render_seq; /* core 1: renders finished */
static volatile bool s_rendering;
static bool s_sound_waiting[TILES_AUDIO_TRACKS]; /* the free sound is loaded, its bank isn't in RAM yet */
static uint32_t s_want_also; /* banks wanted besides the tracks' (the bench, filling at init) */

/* Each track's effects (its sound's, changed by a track setting), their
 * insert state, and its block before it is mixed. */
/* The last is the drums': dry until set, whichever kit plays. */
static tiles_fx_amounts_t s_track_fx[TILES_FX_TARGETS];
static tiles_fx_amounts_t s_fx_now[TILES_FX_TARGETS]; /* on their way there */
static volatile bool s_fx_moving[TILES_FX_TARGETS];
static bool s_rings[TILES_FX_TARGETS], s_body_rings[TILES_AUDIO_TRACKS]; /* its effects, its body, still sound */
static tiles_fx_insert_t s_insert[TILES_FX_TARGETS];
static float s_track_l[TILES_FX_TARGETS][BLOCK_FRAMES], s_track_r[TILES_FX_TARGETS][BLOCK_FRAMES];
static tiles_bowed_body_t s_body[TILES_AUDIO_TRACKS]; /* a bowed sound's body, once for all its notes */
static float s_fx_cost;

/* The drums' own effects (tiles_audio_engine_set_drum_fx()). Core 0 writes
 * what is asked, a byte each; core 1 follows it and keeps the rest. */
#define DRUMS TILES_DRUM_MODELS
const uint8_t g_tiles_drum_fx[TILES_DRUM_FX_COUNT] = {TILES_FX_TRACK_REVERB, TILES_FX_TRACK_DELAY, TILES_FX_TRACK_CHORUS,
                                                      TILES_FX_TRACK_DRIVE, TILES_FX_TRACK_CRUSH};
static volatile uint8_t s_drum_fx[DRUMS][TILES_DRUM_FX_COUNT];
static volatile uint8_t s_drums_own; /* a bit a drum with any of its own */
static uint8_t s_drums_apart;        /* on a path of their own now */
static struct {
    float now[TILES_DRUM_FX_COUNT];
    tiles_fx_insert_t insert;
    bool rings;
} s_drum[DRUMS];

/* The tape's level after its gain: a note of scatter about as loud as
 * one of the pads' (rendered on the computer, 2026-11-23). */
#define TAPE_RMS 0.3f

/* The granular tape: a drum slot, mixed to mono, in the delay's line while
 * a track's sound wants it (the delay rests meanwhile). The last such sound
 * chosen picks the slot; tracks with tape sounds share it. */
static struct {
    int16_t *buf;    /* the delay's line, lent (NULL: not) */
    uint32_t room;   /* its samples */
    uint32_t fx_gen; /* the effects' memory it was lent from */
    int32_t slot;    /* copied in (-1: none) */
    uint32_t slot_gen;
} s_tape;
#define SPACE_SMOOTHING 0.015f /* a block: pressure reaches the sends over ~45 ms */
static uint8_t s_tape_tracks; /* a bit a track whose sound is a tape sound */
static uint8_t s_tape_slot;   /* the slot the last one asked for */

/* The tape's memory is going (lent to the pad capture, or cleared): its
 * copy stops first, so no chunk lands in it after. */
static void tape_drop(void) {
    tiles_sampler_copy_stop();
    s_tape.buf = NULL;
    s_tape.slot = -1;
    s_ctx.tape = NULL;
    s_ctx.tape_frames = 0u;
}

/* The track plays this sound now: is it a tape sound, and of which slot? */
TILES_AUDIO_COLD static void follow_tape(uint8_t track, const synth_patch_t *p) {
    bool tape = p->engine == SYNTH_ENGINE_GRAIN && p->grain != NULL && p->grain->source == TILES_GRAIN_SRC_TAPE;
    s_tape_tracks = (uint8_t)(tape ? s_tape_tracks | (1u << track) : s_tape_tracks & ~(1u << track));
    if (tape) {
        s_tape_slot = p->grain->slot;
    }
}

/* The budget, in cycles per output sample. */
static uint32_t (*s_now_us)(void);
#define HELP_JOBS 6u
#define HELP_FROM 0.45f      /* of the budget: under it this core does all */
#define HELP_WORTH 120.0f    /* cycles a sample: a cheaper voice isn't worth handing over */
#define HELP_PART 0.22f      /* of a core, what the other one takes at most */
#define HELP_FULL 0.8f       /* of the budget; past it: */
#define HELP_PART_FULL 0.33f /* a margin the budget doesn't count */
#define FADING_MOST 0.2f /* of the core */
#define HELP_SURE 0.75f /* of the other core's part, what the budget counts on */
static void (*s_help_ring)(void); /* asks the other core for help (NULL: it gives none) */
static float s_help;              /* how much of what is put up it takes, 0..1, smoothed */
/* A job for whichever core takes it first. */
enum { JOB_NONE = 0, JOB_UP, JOB_TAKEN, JOB_DONE };
static bool job_take(uint32_t *state) {
    uint32_t up = JOB_UP;
    return __atomic_compare_exchange_n(state, &up, JOB_TAKEN, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
static float s_clk_mhz;
static float s_core_cycles;  /* the whole of core 1 per sample */
static float s_budget;       /* what synth voices may take: target minus the reserve */
static float s_ceiling;      /* what the guard holds them to */
static float s_target_cycles, s_ceiling_cycles; /* the same before the reserve */
static float s_drum_cost; /* the kit's, before its effects */
static float s_fx_held;   /* the effects' and the kit's together, at their recent most */
static float s_counted;   /* the last block's voices, effects and kit, */
static float s_rest;      /* and what a pass takes besides, smoothed */
#define REST_SMOOTHING (1.0f / 64.0f)
static float s_pass; /* the whole of a pass, smoothed (0: never told) */
#define PASS_SMOOTHING 0.25f
#define PASS_FULL 0.92f /* of the core */
/* Down 200 cycles a second: a voice let in while the effects rest
 * would meet them waking. */
#define FX_HELD_FALL (200.0f / (float)TILES_AUDIO_RATE_HZ)
static float s_cost[TILES_AUDIO_TRACKS];
/* patch_cost(): what a silent track goes back to. */
static float s_cost_est[TILES_AUDIO_TRACKS];
static float s_body_cost[TILES_AUDIO_TRACKS];   /* its strings' body, once a track, beside its notes' */
static float s_layer_share[TILES_AUDIO_TRACKS]; /* a layer voice's cost against the track's own (0: no layer) */
static float s_space[TILES_AUDIO_TRACKS];       /* the track's pressure on its sends, smoothed */
static uint32_t s_over_blocks;
static float s_load; /* cycles a sample, fading voices left out, smoothed */
static uint32_t s_shed;
static uint32_t s_cut;  /* notes that gave way to a new one */
static uint32_t s_thinned;
/* A voice's work besides its unison copies, in copies: what thinning a
 * note saves (a first guess; the live timing learns the rest). */
#define THIN_FIXED 3.0f
/* A note thinned below this many copies goes without its layer too. */
#define THIN_LAYER_MIN 3u
/* Each note's own pitch, +- this many semitones (2 cents): voices that
 * differ a little, as an analog polysynth's do (theirs +-5-10 cents),
 * enough to be rich, not to sound out of tune. */
#define VOICE_DETUNE 0.02f
static tiles_audio_master_t s_master;

/* The other voice of a layered note, while it sounds. */
static voice_t *pair_of(const voice_t *v) {
    voice_t *p = v->pair < TILES_AUDIO_VOICES ? &s_voice[v->pair] : NULL;
    return p != NULL && p->state != VOICE_OFF && p->age == v->age && p->layer != v->layer ? p : NULL;
}

/* ---- Unheard voices: what nobody hears isn't rendered ---- */

/* A tail this far under the mix, whole and in its highs, is masked (-40 dB;
 * against a hearing model, 0.3 % of what it picks could be heard); back
 * once the mix leaves it 6 dB closer. */
#define UNHEARD 1e-4f
#define HEARD 4e-4f
#define LISTEN_BLOCKS 8u    /* a tail's turn to be measured: every 2.7 ms */
#define LISTEN_HELD 8u      /* a held note's: one turn in this many */
#define LISTEN_MIX 4u       /* the mix is measured one block in this many */
#define LISTEN_FALL_HELD 0.968f
#define LISTEN_FALL 0.996f  /* a turn: a sound growing darker is followed in ~0.7 s */
#define LISTEN_TURNS 40u    /* 0.1 s before it can go; a sparse one (grains, bubbles) 0.7 s */
#define LEANT 0.06f         /* a slide or tilt since of this much may open it: it comes back */
#define STILL_SHARE 0.2f    /* of a voice's cost, what going on unrendered takes */
#define MIX_RISE ((float)LISTEN_MIX / 150.0f) /* 50 ms */
#define MIX_FALL ((float)LISTEN_MIX / 40.0f)  /* 13 ms: a tail left bare is back at once */
static float s_mix_all, s_mix_highs; /* the mix's energy a block */
static uint32_t s_listen;

/* A voice of any engine. */
static inline uint8_t engine_of(const voice_t *v) {
    return v->patch != NULL ? v->patch->engine : SYNTH_ENGINE_WAVETABLE;
}

static inline bool is_fm(const voice_t *v) {
    return engine_of(v) == SYNTH_ENGINE_FM;
}

/* One copy (note-off and the pedal's let-go both). */
TILES_AUDIO_COLD static void voice_release(voice_t *v) {
    float lift = v->lift != 0u ? (float)(v->lift - 1u) * (1.0f / 126.0f) : SYNTH_LIFT_NONE;
    switch (engine_of(v)) {
    case SYNTH_ENGINE_FM:
        tiles_fm_voice_release(&v->u.fm, lift);
        break;
    case SYNTH_ENGINE_GRAIN:
        tiles_grain_voice_release(&v->u.gr, lift);
        break;
    case SYNTH_ENGINE_BOWED:
        tiles_bowed_voice_release(&v->u.bw, lift);
        break;
    case SYNTH_ENGINE_BUBBLE:
        tiles_bubble_voice_release(&v->u.bb, lift);
        break;
    case SYNTH_ENGINE_PIANO:
        tiles_piano_voice_release(&v->u.pn, lift);
        break;
    default:
        synth_voice_release(&v->u.sv, lift);
        break;
    }
}

/* 0..~1 in every engine (an FM carrier's gain goes to 2). */
TILES_AUDIO_COLD static float voice_level(const voice_t *v) {
    switch (engine_of(v)) {
    case SYNTH_ENGINE_FM:
        return 0.5f * tiles_fm_voice_level(&v->u.fm);
    case SYNTH_ENGINE_GRAIN:
        return tiles_grain_voice_level(&v->u.gr);
    case SYNTH_ENGINE_BOWED:
        return tiles_bowed_voice_level(&v->u.bw);
    case SYNTH_ENGINE_BUBBLE:
        return tiles_bubble_voice_level(&v->u.bb);
    case SYNTH_ENGINE_PIANO:
        return tiles_piano_voice_level(&v->u.pn);
    default:
        return synth_voice_level(&v->u.sv);
    }
}

/* Its engine at rest: it has faded out. */
TILES_AUDIO_COLD static void voice_rest(voice_t *v) {
    switch (engine_of(v)) {
    case SYNTH_ENGINE_FM:
        v->u.fm.sounding = false;
        break;
    case SYNTH_ENGINE_GRAIN:
        v->u.gr.amp.stage = SYNTH_ENV_IDLE;
        break;
    case SYNTH_ENGINE_BOWED:
        v->u.bw.sounding = false;
        break;
    case SYNTH_ENGINE_BUBBLE:
        v->u.bb.amp.stage = SYNTH_ENV_IDLE;
        break;
    case SYNTH_ENGINE_PIANO:
        v->u.pn.amp.stage = SYNTH_ENV_IDLE;
        break;
    default:
        v->u.sv.amp.stage = SYNTH_ENV_IDLE;
        break;
    }
}

/* An FM sound's level, velocity and pressure shares, as the wavetable
 * voice takes them. */
static float fm_gain(const voice_t *v, const synth_input_t *in) {
    const synth_patch_t *p = v->patch;
    float velocity = 1.0f - p->velocity_level + p->velocity_level * in->velocity * in->velocity;
    return p->level * velocity * (1.0f + p->pressure_level * v->u.fm.pressure_s);
}

/* FM's morph is its brightness: the macro opens it as slide does. */
static tiles_fm_input_t fm_input(const synth_input_t *in) {
    tiles_fm_input_t f = {in->note, in->velocity, in->pressure, synth_clamp(in->slide + 0.5f * in->macro, 0.0f, 1.0f)};
    return f;
}

typedef struct {
    uint32_t bank;
} design_ctx_t;

TILES_AUDIO_COLD static void design(void *ctx, uint32_t frame, tiles_wt_spectrum_t *spectrum) {
    tiles_wt_design(((const design_ctx_t *)ctx)->bank, frame, spectrum, build_scratch());
}

/* The bank a sound reads (-1: none, an FM or tape sound). */
static int32_t sound_bank(const synth_patch_t *p) {
    if (p == NULL || p->engine == SYNTH_ENGINE_FM || p->engine == SYNTH_ENGINE_BOWED || p->engine == SYNTH_ENGINE_BUBBLE ||
        p->engine == SYNTH_ENGINE_PIANO ||
        (p->engine == SYNTH_ENGINE_GRAIN && p->grain != NULL && p->grain->source == TILES_GRAIN_SRC_TAPE)) {
        return -1;
    }
    return tiles_wt_bank_id_valid(p->bank) ? (int32_t)p->bank : 0;
}

/* The banks one sound reads: A's, B's if it plays, the sub's; a bowed string's memory. */
TILES_AUDIO_COLD static uint32_t own_banks(const synth_patch_t *p) {
    if (tiles_bowed_is_string(p)) {
        return 1u << BANK_STRINGS;
    }
    int32_t a = sound_bank(p);
    if (a < 0) {
        return 0u;
    }
    uint32_t b = synth_patch_has_b(p) && tiles_wt_bank_id_valid(p->b_bank) ? 1u << tiles_wt_bank_playable(p->b_bank) : 0u;
    uint32_t sub = p->engine == SYNTH_ENGINE_WAVETABLE && p->sub > 0.0f ? 1u << TILES_WT_BANK_CLASSIC : 0u;
    return 1u << tiles_wt_bank_playable((uint32_t)a) | b | sub;
}

/* The banks a sound reads, its layer's too. */
TILES_AUDIO_COLD static uint32_t bank_bit(const synth_patch_t *p) {
    return p != NULL ? own_banks(p) | own_banks(p->under) : 0u;
}

static int16_t *strings_now(void) {
    return __atomic_load_n(&s_strings, __ATOMIC_ACQUIRE);
}

static bool resident(int32_t bank) {
    if (bank == (int32_t)BANK_STRINGS) {
        return strings_now() != NULL;
    }
    return bank < 0 || __atomic_load_n(&s_ctx.banks[bank], __ATOMIC_ACQUIRE) != NULL;
}

static bool all_resident(uint32_t banks) {
    for (int32_t b = 0; banks != 0u; b++, banks >>= 1) {
        if ((banks & 1u) != 0u && !resident(b)) {
            return false;
        }
    }
    return true;
}

/* Banks the tracks' sounds want (current, waiting to switch, loaded but
 * not yet switched to) and the bench's, but `skip`'s. */
TILES_AUDIO_COLD static uint32_t wanted(int32_t skip) {
    uint32_t m = s_want_also;
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        if ((int32_t)t == skip) {
            continue;
        }
        m |= bank_bit(__atomic_load_n(&s_track_sound[t], __ATOMIC_ACQUIRE));
        if (s_sound_waiting[t] || __atomic_load_n(&s_sound_pending[t], __ATOMIC_ACQUIRE)) {
            m |= bank_bit(&s_sound[t][s_sound_next[t]].patch);
        }
    }
    return m;
}

/* Banks voices are reading (core 0 looks at core 1's voices: a voice only
 * starts on a track's current sound, so a bank no sound wants only
 * leaves this set), a note about to start will, and ringing bodies are. */
TILES_AUDIO_COLD static uint32_t playing(void) {
    uint32_t m = 0;
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        if (__atomic_load_n(&s_voice[i].state, __ATOMIC_ACQUIRE) != VOICE_OFF) {
            m |= bank_bit(__atomic_load_n(&s_voice[i].patch, __ATOMIC_ACQUIRE));
        }
    }
    if (__atomic_load_n(&s_start.state, __ATOMIC_ACQUIRE) != JOB_NONE) {
        m |= bank_bit(s_start.patch) | bank_bit(s_start.layer);
    }
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        m |= s_body_rings[t] && s_body[t].net.lines != NULL ? 1u << BANK_STRINGS : 0u;
    }
    return m;
}

static bool too_many(uint32_t banks) {
    return (uint32_t)__builtin_popcount(banks) > TILES_AUDIO_WT_SLOTS;
}

/* A bank's slot for the voices (NULL: none). */
static void hook(uint32_t bank, const tiles_wt_bank_t *slot) {
    if (bank == BANK_STRINGS) {
        __atomic_store_n(&s_strings, slot != NULL ? s_slots[slot - s_slots].data : NULL, __ATOMIC_SEQ_CST);
        return;
    }
    uint32_t also = bank == TILES_WT_BANK_CLASSIC ? s_aliased : 0u;
    for (uint32_t b = 0; b < TILES_WT_BANK_IDS; b++) {
        if (b == bank || ((also >> b) & 1u) != 0u) {
            __atomic_store_n(&s_ctx.banks[b], slot, __ATOMIC_SEQ_CST);
        }
    }
}

static void slots_touch(uint32_t banks) {
    for (uint32_t s = 0; s < TILES_AUDIO_WT_SLOTS; s++) {
        if (s_slot_bank[s] >= 0 && ((banks >> s_slot_bank[s]) & 1u) != 0u) {
            s_slot_used[s] = ++s_use_clock;
        }
    }
}

static uint32_t elapsed_us(uint32_t since) {
    return s_now_us != NULL ? s_now_us() - since : 0u;
}

TILES_AUDIO_COLD static void build_begin(int32_t slot, int32_t bank) {
    static design_ctx_t ctx;
    ctx.bank = (uint32_t)bank;
    s_build.slot = (int8_t)slot;
    s_build.bank = (int8_t)bank;
    s_build.gen = tiles_wt_bank_gen((uint32_t)bank);
    s_build.start_us = s_now_us != NULL ? s_now_us() : 0u;
    s_build.step_us = 0u;
    if (bank == (int32_t)BANK_STRINGS) {
        memset(&s_slots[slot], 0, sizeof(s_slots[slot]));
        return;
    }
    tiles_wt_build_begin(&s_build.b, &s_slots[slot], design, &ctx, &s_build_spectrum, build_scratch());
}

/* Starts making room for a wanted bank: an empty slot builds at once; else
 * the slot whose bank was wanted longest ago, once nothing plays it, is
 * unhooked and emptied when core 1 is past it. */
TILES_AUDIO_COLD static void build_next(void) {
    uint32_t want = wanted(-1), busy = want | playing();
    int32_t bank = -1;
    for (int32_t b = 0; b < (int32_t)BANKS_ALL && bank < 0; b++) {
        bank = (want >> b) & 1u && !resident(b) ? b : -1;
    }
    if (bank < 0) {
        return;
    }
    int32_t victim = -1;
    for (uint32_t s = 0; s < TILES_AUDIO_WT_SLOTS; s++) {
        if (s_slot_bank[s] < 0) {
            build_begin((int32_t)s, bank);
            return;
        }
        if (!((busy >> s_slot_bank[s]) & 1u) && (victim < 0 || s_slot_used[s] < s_slot_used[victim])) {
            victim = (int32_t)s;
        }
    }
    if (victim < 0) {
        return; /* the voices of the bank going still fade: next pass */
    }
    hook((uint32_t)s_slot_bank[victim], NULL);
    s_build.retire = (int8_t)victim;
    s_build.retire_seq = __atomic_load_n(&s_render_seq, __ATOMIC_SEQ_CST);
    if (!__atomic_load_n(&s_rendering, __ATOMIC_SEQ_CST)) {
        s_slot_bank[victim] = -1; /* core 1 isn't rendering: its next render reads NULL */
        s_build.retire = -1;
        build_begin(victim, bank);
    }
}

/* The starts of the notes of the track's sound `k` (0, 1), just filled. */
TILES_AUDIO_COLD static void prepare_sound(uint8_t track, uint8_t k) {
    const synth_patch_t *p[2] = {&s_sound[track][k].patch, &s_sound[track][k].under};
    for (uint32_t i = 0; i < 2u; i++) {
        s_ready[track][k][i].patch = NULL;
        if (s_ready_thin[track].patch == p[i]) {
            s_ready_thin[track].patch = NULL;
        }
        if (p[i]->engine == SYNTH_ENGINE_WAVETABLE && (i == 0u || p[0]->under != NULL)) {
            synth_voice_prepare(&s_ready[track][k][i], p[i], 0u);
        }
    }
}

/* The track's free sound is filled and its banks are there: core 1 may switch. */
TILES_AUDIO_COLD static void sound_ready(uint8_t track) {
    prepare_sound(track, s_sound_next[track]);
    __atomic_store_n(&s_sound_pending[track], true, __ATOMIC_RELEASE);
}

/* The user banks as they are now: an empty one reads the classic bank; one
 * imported over or deleted has its slot emptied like a victim, and is built
 * again if a sound wants it. Imports wait for silence. */
TILES_AUDIO_COLD static void refresh_user_banks(void) {
    for (uint32_t b = TILES_WT_USER_FIRST; b < TILES_WT_BANK_IDS; b++) {
        if ((s_aliased >> b) & 1u) {
            if (tiles_wt_bank_playable(b) == b) {
                __atomic_store_n(&s_ctx.banks[b], NULL, __ATOMIC_SEQ_CST);
                s_aliased &= ~(1u << b);
            }
            continue;
        }
        bool held = s_build.slot >= 0 && s_build.bank == (int8_t)b;
        for (uint32_t s = 0; s < TILES_AUDIO_WT_SLOTS; s++) {
            held |= s_slot_bank[s] == (int8_t)b;
            if (s_build.retire < 0 && s_slot_bank[s] == (int8_t)b && s_build.slot != (int8_t)s &&
                s_slot_gen[s] != tiles_wt_bank_gen(b)) {
                hook(b, NULL);
                s_build.retire = (int8_t)s;
                s_build.retire_seq = __atomic_load_n(&s_render_seq, __ATOMIC_SEQ_CST);
            }
        }
        if (!held && tiles_wt_bank_playable(b) != b) {
            s_aliased |= 1u << b;
            hook(b, __atomic_load_n(&s_ctx.banks[TILES_WT_BANK_CLASSIC], __ATOMIC_ACQUIRE));
        }
    }
}

TILES_AUDIO_COLD uint8_t tiles_audio_engine_service(uint32_t budget_us) {
    refresh_user_banks();
    if (s_build.retire >= 0) {
        if (!__atomic_load_n(&s_rendering, __ATOMIC_SEQ_CST) ||
            __atomic_load_n(&s_render_seq, __ATOMIC_SEQ_CST) != s_build.retire_seq) {
            s_slot_bank[s_build.retire] = -1;
            s_build.retire = -1;
            build_next();
        }
    } else if (s_build.slot < 0) {
        build_next();
    }
    if (s_build.slot >= 0) {
        uint32_t t0 = s_now_us != NULL ? s_now_us() : 0u;
        bool done = false;
        do {
            uint32_t s0 = s_now_us != NULL ? s_now_us() : 0u;
            done = s_build.bank == (int8_t)BANK_STRINGS || tiles_wt_build_step(&s_build.b);
            uint32_t took = elapsed_us(s0);
            s_build.step_us = took > s_build.step_us ? took : s_build.step_us;
        } while (!done && elapsed_us(t0) < budget_us);
        if (done) {
            int32_t slot = s_build.slot;
            s_slot_bank[slot] = s_build.bank;
            s_slot_gen[slot] = s_build.gen;
            s_slot_used[slot] = ++s_use_clock;
            hook((uint32_t)s_build.bank, &s_slots[slot]);
            s_build.last_ms = elapsed_us(s_build.start_us) / 1000u;
            s_build.slot = -1;
        }
    }
    uint8_t ready = 0;
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        if (!s_sound_waiting[t]) {
            continue;
        }
        uint32_t banks = bank_bit(&s_sound[t][s_sound_next[t]].patch), rest = wanted((int32_t)t) | banks;
        /* Another track took the room it waited for: its own old bank is the
         * only room left, so it switches now, silent until built. */
        bool stuck = !too_many(rest) && too_many(rest | bank_bit(s_track_sound[t]));
        if (all_resident(banks) || stuck) {
            s_sound_waiting[t] = false;
            sound_ready((uint8_t)t);
            ready |= (uint8_t)(1u << t);
        }
    }
    return ready;
}

/* Builds until every wanted bank is in RAM: at init, on the computer, for
 * the bench (core 1 may be rendering). It gives up before the loop's 1 s
 * watchdog would restart TILES. */
TILES_AUDIO_COLD static void build_all_now(void) {
    uint32_t t0 = s_now_us != NULL ? s_now_us() : 0u;
    for (uint32_t i = 0; i < 100000u && elapsed_us(t0) < 700000u; i++) {
        uint32_t want = wanted(-1);
        bool all = s_build.slot < 0 && s_build.retire < 0;
        for (int32_t b = 0; all && b < (int32_t)BANKS_ALL; b++) {
            all = !((want >> b) & 1u) || resident(b);
        }
        if (all) {
            return;
        }
        (void)tiles_audio_engine_service(UINT32_MAX);
    }
}

TILES_AUDIO_COLD void tiles_audio_engine_wt_slots(char *out, uint32_t size) {
    uint32_t n = 0;
    out[0] = '\0';
    for (uint32_t s = 0; s < TILES_AUDIO_WT_SLOTS && n + TILES_WT_NAME_MAX + 3u < size; s++) {
        int8_t bank = s_build.slot == (int8_t)s ? s_build.bank : s_slot_bank[s];
        const char *name = bank < 0 ? "-" : bank == (int8_t)BANK_STRINGS ? "strings" : tiles_wt_bank_name((uint32_t)bank);
        if (s > 0u) {
            out[n++] = ',';
        }
        if (s_build.slot == (int8_t)s) {
            out[n++] = '+';
        }
        for (const char *c = name; *c != '\0'; c++) {
            out[n++] = *c;
        }
        out[n] = '\0';
    }
}

uint32_t tiles_audio_engine_wt_build_ms(void) {
    return s_build.last_ms;
}

uint32_t tiles_audio_engine_wt_step_us(void) {
    return s_build.step_us;
}

/* A patch's cost before it has been measured, cycles per voice-sample,
 * from SYNTH BENCH on unit 2 (2026-11-14), then learned live. */
TILES_AUDIO_COLD static float body_cost(const synth_patch_t *p) {
    const synth_patch_t *u = p->under;
    const tiles_bowed_params_t *b = p->engine == SYNTH_ENGINE_BOWED                  ? p->bowed
                                    : u != NULL && u->engine == SYNTH_ENGINE_BOWED ? u->bowed
                                                                                   : NULL;
    return b != NULL ? tiles_bowed_body_cost(b) : 0.0f;
}

TILES_AUDIO_COLD static float patch_cost(const synth_patch_t *p) {
    if (p->engine == SYNTH_ENGINE_FM) {
        /* Operators at output level 0 are skipped. */
        uint32_t ops = 0;
        for (uint32_t k = 0; k < 6u; k++) {
            ops += p->fm->dx7[k * TILES_DX7_OP_BYTES + 16u] > 0u ? 1u : 0u;
        }
        return 30.0f + 22.0f * (float)ops;
    }
    if (p->engine == SYNTH_ENGINE_BOWED) {
        return p->bowed != NULL ? tiles_bowed_cost(p->bowed) : 100.0f;
    }
    if (p->engine == SYNTH_ENGINE_PIANO) {
        return 150.0f; /* SYNTH BENCH on TILES-FE-01: 149 */
    }
    if (p->engine == SYNTH_ENGINE_BUBBLE) {
        /* SYNTH BENCH on TILES-FE-01 (2026-12-26): ~50 a voice, ~60 a bubble
         * (seltzer 334 with four), ~105 a glass one (icicle 148 with one,
         * pebble 270 with two); a held note's bubbles:
         * the strike's, a splash, and the stream over a bubble's life. */
        const tiles_bubble_params_t *b = p->bubble;
        if (b == NULL) {
            return 50.0f;
        }
        float life_s = b->decay_ms * 0.001f * (0.4f + 1.2f * b->size);
        float rate = b->grid > 0.0f ? (b->hits + 0.5f * b->hits_pressure) * 0.5f / b->grid /* at 120 BPM */
                                    : b->rate + 0.5f * b->rate_pressure;
        float n = b->burst + 1.0f + rate * life_s;
        return 50.0f + (b->shine > 0.0f ? 105.0f : 60.0f) * (n < (float)TILES_BUBBLES_MAX ? n : (float)TILES_BUBBLES_MAX);
    }
    if (p->engine == SYNTH_ENGINE_GRAIN) {
        /* SYNTH BENCH on unit 4 (2026-12-14): ~100 a voice with its
         * filter, ~70 a grain. */
        return p->grain != NULL ? 100.0f + 70.0f * tiles_grain_overlap(p->grain) : 170.0f;
    }
    /* The wavetable sounds' SYNTH BENCH on unit 4 (2026-12-14), fitted: 12
     * cycles off on average; 25 less a voice since control steps of 16
     * (TILES-FE-01, 2026-12-21). */
    float copies = (float)(p->unison < 1u ? 1u : p->unison);
    const uint8_t form = synth_patch_form(p);
    if (form == SYNTH_FORM_SYNC) {
        copies = 1.0f + exp2f(SYNTH_OF_STEPS((float)p->sync + 0.5f * (float)(p->sync_env + p->sync_pressure)) * (1.0f / 12.0f));
    } else if (form == SYNTH_FORM_PULSE) {
        copies *= 1.8f;
    }
    bool stereo = (p->unison > 1u || synth_patch_has_b(p)) && p->width > 0.0f;
    float channels = stereo ? 2.0f : 1.0f;
    bool folds = p->fold > 0.0f || p->fold_env != 0.0f || p->pressure_fold != 0.0f;
    bool shaped = folds || p->drive > 0.0f || p->drive_env != 0.0f || p->pressure_drive != 0.0f;
    bool moving = p->lfo_oct != 0.0f || p->wave_lfo != 0.0f || p->vibrato_cents != 0.0f;
    float a_channel = (p->filter == SYNTH_FILTER_LADDER24 ? 52.0f : 25.0f) + (shaped ? 35.0f : 0.0f) +
                      (folds ? 64.0f : 0.0f) + (p->noise > 0.0f ? 15.0f : 0.0f) + (p->hp_hz > 0.0f ? 29.0f : 0.0f);
    /* B: a copy, its frames and the mix; SYNTH BENCH on TILES-FE-01
     * (2026-12-21): ~93 mono, ~136 stereo. Its other copies as A's. */
    float b = 0.0f;
    if (synth_patch_has_b(p)) {
        uint32_t bc = p->b_unison < 1u ? 1u : p->b_unison > SYNTH_B_UNISON_MAX ? SYNTH_B_UNISON_MAX : p->b_unison;
        b = 50.0f + 43.0f * channels + 54.0f * (float)(bc - 1u);
    }
    return 73.0f + 54.0f * copies - (stereo ? 20.0f : 0.0f) + a_channel * channels + (p->sub > 0.0f ? 74.0f : 0.0f) +
           (moving ? 12.0f : 0.0f) + b;
}

/* A layer voice's cost against its sound's own. One silent until pressed
 * counts as a quarter (a hand leans on one track at a time), one that
 * dies away as a half; the guard is there if they all speak at once. */
TILES_AUDIO_COLD static float layer_share(const synth_patch_t *p) {
    if (p->under == NULL) {
        return 0.0f;
    }
    return patch_cost(p->under) / patch_cost(p) * (p->under->pressure_hold <= -1.0f ? 0.25f : p->under->amp.sustain <= 0.0f ? 0.5f : 1.0f);
}

TILES_AUDIO_COLD void tiles_audio_engine_set_bend_range(uint8_t channel, uint8_t semitones) {
    s_bend_range[channel & 15u] = semitones;
}

TILES_AUDIO_COLD void tiles_audio_engine_set_bend_reach(uint8_t semitones) {
    s_bend_reach = semitones > STRING_BEND_DOWN ? semitones : STRING_BEND_DOWN;
}

static const uint8_t *s_start_with;
static float *track_fx_field(tiles_fx_amounts_t *fx, uint8_t param);

TILES_AUDIO_COLD void tiles_audio_engine_start_with(const uint8_t *kept) {
    s_start_with = kept;
}

/* The track's kept sound, or its first if that one is gone. */
TILES_AUDIO_COLD static uint8_t start_sound(uint8_t track, tiles_sound_t *s) {
    uint8_t kept = s_start_with != NULL ? s_start_with[track * TILES_AUDIO_KEPT_BYTES] : 0u;
    if (kept != 0u && kept <= TILES_PRESET_SLOTS && tiles_preset_get((uint8_t)(kept - 1u), s)) {
        return (uint8_t)(kept - 1u);
    }
    uint8_t slot = g_factory_track_default[track];
    if (!tiles_preset_get(slot, s)) {
        tiles_sound_from_patch(s, &g_factory_presets[slot]);
    }
    return slot;
}

/* Four sounds that want more banks than there are: layers go first, then
 * oscillator B, from the last track back (place_loaded()'s order of loss). */
TILES_AUDIO_COLD static void fit_start_sounds(void) {
    for (uint32_t i = 0; i < 2u * TILES_AUDIO_TRACKS && too_many(wanted(-1)); i++) {
        synth_patch_t *p = &s_sound[TILES_AUDIO_TRACKS - 1u - i % TILES_AUDIO_TRACKS][0].patch;
        if (i < TILES_AUDIO_TRACKS) {
            p->under = NULL;
        } else {
            p->mix = p->mix_pressure = p->mix_slide = 0.0f;
        }
    }
}

TILES_AUDIO_COLD void tiles_audio_engine_init(uint8_t bend_range_semitones, uint32_t clk_mhz, uint32_t (*now_us)(void)) {
    static bool built;
    if (!built) {
        memset(s_slot_bank, -1, sizeof(s_slot_bank));
        tiles_fm_init();
        built = true;
    }
    tiles_fx_init(tiles_fx_memory());
    tiles_master_init();
    tiles_drum_synth_init();
    s_fx_cost = 0.0f;
    s_drum_cost = 0.0f;
    s_ctx.beats_per_second = 2.0f; /* 120 BPM until told */
    s_beat = 0u;
    s_in_beat = 0.0f;
    memset(s_voice, 0, sizeof(s_voice));
    s_waiting = 0u;
    memset(s_rings, 0, sizeof(s_rings));
    memset(s_body_rings, 0, sizeof(s_body_rings));
    memset(s_body, 0, sizeof(s_body));
    memset(s_bend, 0, sizeof(s_bend));
    memset(s_pressure, 0, sizeof(s_pressure));
    memset(s_slide, 0, sizeof(s_slide));
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        s_motion[t] = 0.0f;
    }
    memset(s_sustain, 0, sizeof(s_sustain));
    memset(s_mono_count, 0, sizeof(s_mono_count));
    memset(s_bend_range, bend_range_semitones, sizeof(s_bend_range));
    s_age = 0;
    s_start.state = JOB_NONE;
    s_now_us = now_us;
    s_clk_mhz = (float)clk_mhz;
    s_core_cycles = (float)clk_mhz * 1000000.0f / (float)TILES_AUDIO_RATE_HZ;
    s_target_cycles = s_core_cycles * (float)TILES_AUDIO_TARGET_PCT / 100.0f;
    s_ceiling_cycles = s_core_cycles * (float)TILES_AUDIO_CEILING_PCT / 100.0f;
    s_budget = s_target_cycles - (float)TILES_AUDIO_RESERVE_CYCLES;
    s_ceiling = s_ceiling_cycles - (float)TILES_AUDIO_RESERVE_CYCLES;
    s_fx_held = 0.0f;
    s_counted = 0.0f;
    s_rest = 0.0f;
    s_pass = 0.0f;
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        s_track_patch[t] = start_sound((uint8_t)t, &s_sound[t][0]);
        s_track_sound[t] = &s_sound[t][0].patch;
        s_sound_next[t] = 1u;
        s_sound_pending[t] = false;
        s_sound_waiting[t] = false;
    }
    fit_start_sounds();
    s_tape_tracks = 0u;
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        prepare_sound((uint8_t)t, 0u);
        s_cost[t] = s_cost_est[t] = patch_cost(s_track_sound[t]);
        s_layer_share[t] = layer_share(s_track_sound[t]);
        s_body_cost[t] = body_cost(s_track_sound[t]);
        s_space[t] = 0.0f;
        s_track_fx[t] = s_track_sound[t]->fx;
        if (s_start_with != NULL && s_start_with[t * TILES_AUDIO_KEPT_BYTES] == s_track_patch[t] + 1u) {
            const uint8_t *own = &s_start_with[t * TILES_AUDIO_KEPT_BYTES + 1u];
            for (uint8_t p = 0; p < TILES_FX_TRACK_PARAMS; p++) {
                if (own[p] != 0u) {
                    *track_fx_field(&s_track_fx[t], p) = synth_clamp((float)(own[p] - 1u) * (1.0f / 200.0f), 0.0f, 1.0f);
                }
            }
        }
        s_fx_now[t] = s_track_fx[t];
        tiles_fx_insert_reset(&s_insert[t]);
        follow_tape((uint8_t)t, s_track_sound[t]);
    }
    memset(&s_track_fx[TILES_AUDIO_TRACK_DRUMS], 0, sizeof(s_track_fx[0]));
    s_fx_now[TILES_AUDIO_TRACK_DRUMS] = s_track_fx[TILES_AUDIO_TRACK_DRUMS];
    tiles_fx_insert_reset(&s_insert[TILES_AUDIO_TRACK_DRUMS]);
    s_rings[TILES_AUDIO_TRACK_DRUMS] = false;
    memset(s_drum, 0, sizeof(s_drum));
    memset((void *)s_drum_fx, 0, sizeof(s_drum_fx));
    s_drums_own = s_drums_apart = 0u;
    /* The tracks' banks, then the library in order into what is left. */
    build_all_now();
    for (int32_t b = 0; b < (int32_t)TILES_WT_BANK_COUNT; b++) {
        bool empty = false;
        for (uint32_t s = 0; s < TILES_AUDIO_WT_SLOTS; s++) {
            empty |= s_slot_bank[s] < 0;
        }
        if (!empty) {
            break;
        }
        s_want_also = 1u << b;
        build_all_now();
    }
    s_want_also = 0u;
    s_over_blocks = 0;
    s_load = 0.0f;
    s_shed = 0;
    s_mix_all = 0.0f;
    s_mix_highs = 0.0f;
    memset(&s_master, 0, sizeof(s_master));
    memset(&s_tape, 0, sizeof(s_tape));
    tape_drop();
    tiles_fx_memory_set_lend_hook(tape_drop);
}

TILES_AUDIO_COLD void tiles_audio_engine_set_track_cost(uint8_t track, uint32_t cycles) {
    if (track < TILES_AUDIO_TRACKS) {
        s_cost[track] = s_cost_est[track] = (float)cycles;
    }
}

uint32_t tiles_audio_engine_track_cost(uint8_t track) {
    return track < TILES_AUDIO_TRACKS ? (uint32_t)(s_cost[track] + 0.5f) : 0u;
}

uint32_t tiles_audio_engine_thinned_count(void) {
    return s_thinned;
}

TILES_AUDIO_COLD uint32_t tiles_audio_engine_cut_count(void) {
    return s_cut;
}

uint32_t tiles_audio_engine_resting(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        n += s_voice[i].state != VOICE_OFF && s_voice[i].still ? 1u : 0u;
    }
    return n;
}

uint32_t tiles_audio_engine_shed_count(void) {
    return s_shed;
}

tiles_audio_master_t tiles_audio_engine_master(void) {
    return s_master;
}

static void fade_out(voice_t *v) {
    v->state = VOICE_RELEASE;
    v->fast = true;
    v->edge_step = -EDGE_OUT;
}

/* Notes still waiting, dropped: a track's (0xFF: any track's) and, with a
 * channel, that one's note. */
#define NOT_WHOLE 0xFEu /* any channel, but no whole chord's notes */
TILES_AUDIO_COLD static void waiting_drop(uint8_t track, uint8_t channel, uint8_t note) {
    uint8_t k = 0;
    for (uint8_t i = 0; i < s_waiting; i++) {
        const waiting_t w = s_wait[i];
        bool any = channel == 0xFFu || (channel == NOT_WHOLE && !w.whole);
        bool gone = (track == 0xFFu || w.track == track) && (any || (w.channel == channel && w.note == note));
        if (!gone) {
            s_wait[k++] = w;
        }
    }
    s_waiting = k;
}

TILES_AUDIO_COLD static void assign_sound(uint8_t track, const synth_patch_t *p, uint8_t patch) {
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        if (s_voice[i].state != VOICE_OFF && s_voice[i].track == track) {
            fade_out(&s_voice[i]); /* the old sound ends in 5 ms */
        }
    }
    waiting_drop(track, 0xFFu, 0u);
    s_track_patch[track] = patch;
    s_track_sound[track] = p;
    s_macro[track] = 0.0f;
    s_mono_count[track] = 0u;
    s_cost[track] = s_cost_est[track] = patch_cost(p);
    s_layer_share[track] = layer_share(p);
    s_body_cost[track] = body_cost(p);
    s_space[track] = 0.0f;
    s_track_fx[track] = p->fx;
    s_fx_moving[track] = true;
    follow_tape(track, p);
}

/* The track's free sound, for core 0 to fill (NULL while the last one is
 * still to be switched to). */
TILES_AUDIO_COLD static tiles_sound_t *free_sound(uint8_t track) {
    if (track >= TILES_AUDIO_TRACKS || __atomic_load_n(&s_sound_pending[track], __ATOMIC_ACQUIRE)) {
        return NULL;
    }
    return &s_sound[track][s_sound_next[track]];
}

TILES_AUDIO_COLD static tiles_sound_load_t place_loaded(uint8_t track, tiles_sound_t *s, bool make_room);

/* The sound the track plays now, whole. */
static const tiles_sound_t *sound_now(uint8_t track) {
    for (uint32_t k = 0; k < 2u; k++) {
        if (&s_sound[track][k].patch == s_track_sound[track]) {
            return &s_sound[track][k];
        }
    }
    return NULL;
}

TILES_AUDIO_COLD tiles_sound_load_t tiles_audio_engine_sound_wavetable(uint8_t track, uint8_t bank) {
    tiles_sound_t *s = free_sound(track);
    const tiles_sound_t *now = track < TILES_AUDIO_TRACKS ? sound_now(track) : NULL;
    if (s == NULL || now == NULL || !tiles_wt_bank_id_valid(bank) || sound_bank(&now->patch) < 0) {
        return TILES_SOUND_REFUSED;
    }
    s_sound_waiting[track] = false;
    if (now->patch.bank == bank) {
        return TILES_SOUND_CURRENT;
    }
    *s = *now;
    tiles_sound_fix(s);
    s->patch.bank = bank;
    s_sound_slot[track] = TILES_AUDIO_PATCH_BANK; /* no longer the stored slot: choosing it again brings it back */
    return place_loaded(track, s, false);
}

TILES_AUDIO_COLD int tiles_audio_engine_track_wavetable(uint8_t track) {
    const synth_patch_t *p = track < TILES_AUDIO_TRACKS ? s_track_sound[track] : NULL;
    return sound_bank(p) < 0 ? -1 : (int)p->bank;
}

TILES_AUDIO_COLD static tiles_sound_load_t load_slot(uint8_t track, uint8_t slot, bool make_room) {
    tiles_sound_t *s = free_sound(track);
    if (s == NULL) {
        return TILES_SOUND_REFUSED;
    }
    s_sound_waiting[track] = false;
    if (slot == s_track_patch[track]) {
        return TILES_SOUND_CURRENT;
    }
    if (!tiles_preset_get(slot, s)) {
        return TILES_SOUND_REFUSED;
    }
    s_sound_slot[track] = slot;
    return place_loaded(track, s, make_room);
}

TILES_AUDIO_COLD tiles_sound_load_t tiles_audio_engine_sound_load(uint8_t track, uint8_t slot) {
    return load_slot(track, slot, false);
}

TILES_AUDIO_COLD tiles_sound_load_t tiles_audio_engine_sound_load_set(uint8_t track, uint8_t slot) {
    return load_slot(track, slot, true);
}

/* The track's loaded sound on its way in: switch now if its banks are in
 * RAM, wait while they're built, or refuse when the other tracks hold
 * every slot (one of a set: switch, its old banks freed for the set).
 * Layers make room first, its own and then the other tracks' (until those
 * load their sound again), then its own oscillator B (A plays alone): no
 * sound is refused for either. */
TILES_AUDIO_COLD static tiles_sound_load_t place_loaded(uint8_t track, tiles_sound_t *s, bool make_room) {
    uint32_t banks = bank_bit(&s->patch), held = wanted((int32_t)track);
    if (s->patch.under != NULL && too_many(held | banks)) {
        s->patch.under = NULL;
        banks = bank_bit(&s->patch);
    }
    for (uint32_t i = 0; i < 2u * TILES_AUDIO_TRACKS && too_many(held | banks); i++) {
        synth_patch_t *other = &s_sound[i / 2u][i % 2u].patch;
        if (i / 2u != track && other->under != NULL) {
            __atomic_store_n(&other->under, NULL, __ATOMIC_RELEASE); /* its notes sounding keep theirs */
            held = wanted((int32_t)track);
        }
    }
    if (!make_room && synth_patch_has_b(&s->patch) && too_many(held | banks)) {
        s->patch.mix = 0.0f;
        s->patch.mix_pressure = 0.0f;
        s->patch.mix_slide = 0.0f;
        banks = bank_bit(&s->patch);
    }
    slots_touch(banks);
    if (all_resident(banks)) {
        sound_ready(track);
        return TILES_SOUND_READY;
    }
    uint32_t rest = held | banks;
    bool full = too_many(rest);
    if (full && !make_room) {
        return TILES_SOUND_FULL;
    }
    /* A set's tracks don't wait: two waiting, each old sound holding the
     * room the other needs, would wait for ever. */
    if (!full && !make_room && !too_many(rest | bank_bit(s_track_sound[track]))) {
        s_sound_waiting[track] = true; /* the old sound plays on until the bank is built */
        return TILES_SOUND_BUILDING;
    }
    /* Only the old sound's own bank can make room, or one of a set: switch
     * now, silent until the new bank is built. */
    sound_ready(track);
    return TILES_SOUND_READY;
}

TILES_AUDIO_COLD bool tiles_audio_engine_fm_load(uint8_t track, const uint8_t voice[TILES_DX7_VOICE_BYTES],
                                                 const char *name) {
    tiles_sound_t *s = free_sound(track);
    if (s == NULL) {
        return false;
    }
    s_sound_waiting[track] = false;
    memset(s, 0, sizeof(*s));
    memcpy(s->fm.dx7, voice, TILES_DX7_VOICE_BYTES);
    s->fm.pressure_db = 16.0f; /* as the factory FM sounds (calibrated): brighter with pressure and slide */
    s->fm.slide_db = 13.0f;
    strncpy(s->name, name, TILES_PRESET_NAME_MAX);
    s->patch.engine = SYNTH_ENGINE_FM;
    s->patch.voice_mode = SYNTH_POLY;
    /* Carriers add up: level by their count, about the factory sounds'
     * loudness (first guess). */
    uint8_t carriers = tiles_fm_carriers(voice);
    s->patch.level = 0.6f / sqrtf((float)(carriers < 1u ? 1u : carriers));
    s->patch.velocity_level = 0.2f;
    s->patch.pressure_level = 0.8f; /* about +4 dB at full pressure, as the factory sounds */
    s->patch.fx.reverb = 0.2f;
    s->patch.fx.delay = 0.1f;
    tiles_sound_fix(s);
    s_sound_slot[track] = TILES_AUDIO_PATCH_BANK;
    sound_ready(track);
    return true;
}

TILES_AUDIO_COLD void tiles_audio_engine_sound_use(uint8_t track) {
    if (track >= TILES_AUDIO_TRACKS || !__atomic_load_n(&s_sound_pending[track], __ATOMIC_ACQUIRE)) {
        return;
    }
    uint8_t next = s_sound_next[track];
    assign_sound(track, &s_sound[track][next].patch, s_sound_slot[track]);
    s_sound_next[track] = (uint8_t)(1u - next);
    __atomic_store_n(&s_sound_pending[track], false, __ATOMIC_RELEASE);
}

TILES_AUDIO_COLD static void end_voices(uint8_t track) {
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        if (s_voice[i].track == track && s_voice[i].state != VOICE_OFF) {
            voice_rest(&s_voice[i]);
            s_voice[i].state = VOICE_OFF;
        }
    }
}

/* A bad number in a track's block (synth_level_ok()): its notes end and its
 * state starts over, so it can't reach the shared effects or stay. */
TILES_AUDIO_COLD static void rescue_track(uint8_t track, float *l, float *r, uint32_t n) {
    memset(l, 0, n * sizeof(float));
    memset(r, 0, n * sizeof(float));
    tiles_fx_insert_reset(&s_insert[track]);
    if (track == TILES_AUDIO_TRACK_DRUMS) {
        tiles_drum_synth_rest();
    } else {
        end_voices(track);
        memset(&s_body[track], 0, sizeof(s_body[track]));
        s_body_rings[track] = false;
        s_space[track] = 0.0f;
    }
    s_master.rescues++;
}

/* The same in the mix: the shared effects or the drum machine. */
TILES_AUDIO_COLD static void rescue_mix(float *l, float *r, uint32_t n) {
    memset(l, 0, n * sizeof(float));
    memset(r, 0, n * sizeof(float));
    tiles_fx_rescue();
    tiles_drum_synth_rest();
    s_master.rescues++;
}

TILES_AUDIO_COLD void tiles_audio_engine_set_patch(uint8_t track, uint8_t slot) {
    tiles_sound_load_t r = load_slot(track, slot, true);
    if (r == TILES_SOUND_READY) {
        tiles_audio_engine_sound_use(track);
        end_voices(track); /* no render here to fade them: their bank may go */
    }
    if (r == TILES_SOUND_READY || r == TILES_SOUND_BUILDING) {
        build_all_now();
        tiles_audio_engine_sound_use(track);
    }
}

const char *tiles_audio_engine_track_name(uint8_t track) {
    return track < TILES_AUDIO_TRACKS && s_track_sound[track] != NULL ? s_track_sound[track]->name : "";
}

TILES_AUDIO_COLD static float *track_fx_field(tiles_fx_amounts_t *fx, uint8_t param) {
    switch (param) {
    case TILES_FX_TRACK_REVERB:
        return &fx->reverb;
    case TILES_FX_TRACK_DELAY:
        return &fx->delay;
    case TILES_FX_TRACK_CHORUS:
        return &fx->chorus;
    case TILES_FX_TRACK_DRIVE:
        return &fx->drive;
    case TILES_FX_TRACK_DARK:
        return &fx->dark;
    case TILES_FX_TRACK_CRUSH:
        return &fx->crush;
    case TILES_FX_TRACK_PUMP:
        return &fx->pump;
    case TILES_FX_TRACK_RESONATOR:
        return &fx->resonator;
    default:
        return NULL;
    }
}

TILES_AUDIO_COLD static float *bus_field(tiles_fx_bus_t *b, uint8_t param) {
    switch (param) {
    case TILES_FX_BUS_DECAY:
        return &b->reverb_decay;
    case TILES_FX_BUS_DAMPING:
        return &b->reverb_damping;
    case TILES_FX_BUS_PREDELAY_MS:
        return &b->reverb_predelay_ms;
    case TILES_FX_BUS_MOD:
        return &b->reverb_mod;
    case TILES_FX_BUS_SIXTEENTHS:
        return &b->delay_sixteenths;
    case TILES_FX_BUS_FEEDBACK:
        return &b->delay_feedback;
    case TILES_FX_BUS_TONE:
        return &b->delay_tone;
    case TILES_FX_BUS_TO_REVERB:
        return &b->delay_to_reverb;
    case TILES_FX_BUS_CHORUS_RATE:
        return &b->chorus_rate;
    case TILES_FX_BUS_CHORUS_DEPTH:
        return &b->chorus_depth;
    case TILES_FX_BUS_RESONATOR_DECAY:
        return &b->resonator_decay;
    case TILES_FX_BUS_PUMP_RELEASE:
        return &b->pump_release;
    default:
        return NULL;
    }
}

TILES_AUDIO_COLD void tiles_audio_engine_set_fx(uint8_t target, uint8_t param, float value) {
    if (target < TILES_FX_TARGETS) {
        float *f = track_fx_field(&s_track_fx[target], param);
        if (f != NULL) {
            *f = synth_clamp(value, 0.0f, 1.0f);
            s_fx_moving[target] = true;
        }
    } else if (target == TILES_FX_TARGET_BUS) {
        tiles_fx_bus_t bus = *tiles_fx_bus();
        float *f = bus_field(&bus, param);
        if (f != NULL) {
            *f = value;
            tiles_fx_set_bus(&bus);
        }
    }
}

TILES_AUDIO_COLD void tiles_audio_engine_set_drum_fx(uint8_t drum, uint8_t which, uint8_t amount) {
    if (drum >= DRUMS || which >= TILES_DRUM_FX_COUNT) {
        return;
    }
    s_drum_fx[drum][which] = amount > TILES_DRUM_FX_FULL ? TILES_DRUM_FX_FULL : amount;
    uint8_t own = 0u;
    for (uint32_t d = 0; d < DRUMS; d++) {
        for (uint32_t k = 0; k < TILES_DRUM_FX_COUNT; k++) {
            own |= (uint8_t)((s_drum_fx[d][k] != TILES_DRUM_FX_KIT ? 1u : 0u) << d);
        }
    }
    s_drums_own = own;
}

TILES_AUDIO_COLD uint8_t tiles_audio_engine_drum_fx(uint8_t drum, uint8_t which) {
    return drum < DRUMS && which < TILES_DRUM_FX_COUNT ? s_drum_fx[drum][which] : TILES_DRUM_FX_KIT;
}

TILES_AUDIO_COLD float tiles_audio_engine_fx(uint8_t target, uint8_t param) {
    if (target < TILES_FX_TARGETS) {
        float *f = track_fx_field(&s_track_fx[target], param);
        return f != NULL ? *f : 0.0f;
    }
    if (target == TILES_FX_TARGET_BUS) {
        tiles_fx_bus_t bus = *tiles_fx_bus();
        float *f = bus_field(&bus, param);
        return f != NULL ? *f : 0.0f;
    }
    return 0.0f;
}

TILES_AUDIO_COLD bool tiles_audio_engine_kept(uint8_t track, uint8_t out[TILES_AUDIO_KEPT_BYTES]) {
    const synth_patch_t *p = track < TILES_AUDIO_TRACKS ? s_track_sound[track] : NULL;
    if (p == NULL || s_track_patch[track] >= TILES_PRESET_SLOTS) {
        return false;
    }
    out[0] = (uint8_t)(s_track_patch[track] + 1u);
    tiles_fx_amounts_t own = p->fx;
    for (uint8_t k = 0; k < TILES_FX_TRACK_PARAMS; k++) {
        float v = *track_fx_field(&s_track_fx[track], k);
        bool changed = fabsf(v - *track_fx_field(&own, k)) > 0.0025f;
        out[1u + k] = changed ? (uint8_t)(1u + (uint32_t)(synth_clamp(v, 0.0f, 1.0f) * 200.0f + 0.5f)) : 0u;
    }
    return true;
}

uint32_t tiles_audio_engine_fx_cost(void) {
    return (uint32_t)(s_fx_cost + 0.5f);
}

uint8_t tiles_audio_engine_patch(uint8_t track) {
    return track < TILES_AUDIO_TRACKS ? s_track_patch[track] : 0u;
}

/* Each track's level and the drums' (the Deck's mixer), and where each
 * block's ramp starts. */
static float s_level[TILES_AUDIO_TRACKS + 1u] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
static float s_level_now[TILES_AUDIO_TRACKS + 1u] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};

void tiles_audio_engine_set_level(uint8_t track, float level) {
    if (track <= TILES_AUDIO_TRACKS) {
        s_level[track] = synth_clamp(level, 0.0f, 1.0f);
    }
}

void tiles_audio_engine_set_macro(uint8_t track, float value) {
    if (track < TILES_AUDIO_TRACKS) {
        s_macro[track] = synth_clamp(value, -1.0f, 1.0f);
    }
}

float tiles_audio_engine_macro(uint8_t track) {
    return track < TILES_AUDIO_TRACKS ? s_macro[track] : 0.0f;
}

TILES_AUDIO_COLD bool tiles_audio_engine_macro_used(uint8_t track) {
    const synth_patch_t *p = track < TILES_AUDIO_TRACKS ? s_track_sound[track] : NULL;
    return p != NULL && p->engine == SYNTH_ENGINE_BOWED;
}

void tiles_audio_engine_set_live_track(uint8_t track) {
    s_live_track = track;
}

void tiles_audio_engine_set_world_track(uint8_t track) {
    s_world_track = track < TILES_AUDIO_TRACKS ? track : 3u;
}

/* Nothing is heard, tails and clicks included: under -86 dB on average for 50 ms. */
#define FAINT 5e-5f
#define FAINT_FRAMES (TILES_AUDIO_RATE_HZ / 20u)
static volatile uint32_t s_faint_frames = FAINT_FRAMES;

TILES_AUDIO_COLD bool tiles_audio_engine_faint(void) {
    return s_faint_frames >= FAINT_FRAMES;
}

/* The clicks: a sine burst each. `in`: what a sample leaves of its fade in. */
static const struct {
    float hz, hz_1, amp, amp_1, decay, in; /* _1: on beat 1 */
} k_click[TILES_CLICK_COUNT] = {
    [TILES_CLICK_PLAY] = {1050.0f, 1600.0f, 0.2f, 0.35f, 0.99826f, 0.0f},      /* 12 ms to -9 dB */
    [TILES_CLICK_RECORD] = {2500.0f, 3400.0f, 0.32f, 0.5f, 0.9935f, 0.0f},     /* a tick: 3 ms */
    [TILES_CLICK_COUNT_IN] = {440.0f, 660.0f, 0.24f, 0.32f, 0.9992f, 0.992f}, /* soft and round: 27 ms */
};
static struct {
    float phase, inc, amp, decay;
    float under, in; /* what the fade in still holds back */
} s_click;

TILES_AUDIO_COLD void tiles_audio_engine_click(tiles_click_t kind, bool accent) {
    kind = kind < TILES_CLICK_COUNT ? kind : TILES_CLICK_PLAY;
    s_click.phase = 0.0f;
    s_click.inc = (accent ? k_click[kind].hz_1 : k_click[kind].hz) / (float)TILES_AUDIO_RATE_HZ;
    s_click.amp = accent ? k_click[kind].amp_1 : k_click[kind].amp;
    s_click.decay = k_click[kind].decay;
    s_click.in = k_click[kind].in;
    s_click.under = s_click.in > 0.0f ? s_click.amp : 0.0f;
}

void tiles_audio_engine_set_tempo(float beats_per_minute) {
    if (beats_per_minute >= 20.0f && beats_per_minute <= 400.0f) {
        s_ctx.beats_per_second = beats_per_minute / 60.0f;
    }
}

void tiles_audio_engine_beat(uint32_t beat) {
    s_beat = beat;
    s_in_beat = 0.0f;
}

/* The bench's sound and its voice, in the caller's area (main RAM is full). */
typedef struct {
    tiles_sound_t sound;
    voice_t v;
    tiles_bubble_world_t bubbles;
    int16_t string[TILES_STRING_UNIT];
} bench_area_t;

uint32_t tiles_audio_engine_bench_bytes(void) {
    return (uint32_t)sizeof(bench_area_t);
}

TILES_AUDIO_COLD bool tiles_audio_engine_bench_ready(uint8_t slot, void *area) {
    bench_area_t *b = (bench_area_t *)area;
    if (b == NULL || !tiles_preset_get(slot, &b->sound)) {
        return false;
    }
    s_want_also = bank_bit(&b->sound.patch) & ~(1u << BANK_STRINGS); /* its string is in the area */
    if (!too_many(wanted(-1))) { /* else it would wait a second for room that can't come */
        build_all_now();
    }
    if (!all_resident(s_want_also)) {
        s_want_also = 0u;
        return false; /* the tracks hold every slot */
    }
    return true;
}

TILES_AUDIO_COLD uint32_t tiles_audio_engine_bench(uint8_t slot, uint32_t frames, uint32_t (*cycles)(void),
                                                   void *area) {
    if (frames == 0u || !tiles_audio_engine_bench_ready(slot, area)) {
        return 0u;
    }
    bench_area_t *b = (bench_area_t *)area;
    const synth_patch_t *p = &b->sound.patch;
    voice_t *v = &b->v;
    memset(v, 0, sizeof(*v));
    v->patch = p;
    synth_input_t in = {48.0f, 0.8f, 0.5f, 0.5f, 0.0f, 0.0f, 0.0f};
    tiles_fm_input_t fin = fm_input(&in);
    if (is_fm(v)) {
        tiles_fm_voice_start(&v->u.fm, p->fm, &fin, 0.0f, false);
    } else if (p->engine == SYNTH_ENGINE_GRAIN) {
        tiles_grain_voice_start(&v->u.gr, p, &in, 12345u, false, false);
    } else if (p->engine == SYNTH_ENGINE_BOWED) {
        tiles_bowed_voice_start(&v->u.bw, p, &in, 12345u, false, b->string, 1u);
    } else if (p->engine == SYNTH_ENGINE_BUBBLE) {
        tiles_bubble_voice_start(&v->u.bb, p, &in, 12345u, false);
        b->bubbles = (tiles_bubble_world_t){.step = 8.0f / (float)TILES_AUDIO_RATE_HZ, .scale = 0x5ADu}; /* 120 BPM, C minor */
    } else if (p->engine == SYNTH_ENGINE_PIANO) {
        tiles_piano_voice_start(&v->u.pn, p, &in, false);
    } else {
        synth_voice_start(&v->u.sv, p, NULL, &in, 12345u, false);
    }
    float l[BLOCK_FRAMES], r[BLOCK_FRAMES];
    /* A cloud takes a while to fill: time it full, after 0.5 s untimed. */
    for (uint32_t i = 0; p->engine == SYNTH_ENGINE_GRAIN && i < TILES_AUDIO_RATE_HZ / 2u; i += BLOCK_FRAMES) {
        tiles_grain_voice_render(&v->u.gr, p, &s_ctx, &in, l, r, BLOCK_FRAMES);
    }
    uint64_t total = 0;
    uint32_t done = 0;
    while (done < frames) {
        memset(l, 0, sizeof(l));
        memset(r, 0, sizeof(r));
        uint32_t t0 = cycles();
        if (is_fm(v)) {
            tiles_fm_voice_render(&v->u.fm, &fin, fm_gain(v, &in), l, r, BLOCK_FRAMES);
        } else if (p->engine == SYNTH_ENGINE_GRAIN) {
            tiles_grain_voice_render(&v->u.gr, p, &s_ctx, &in, l, r, BLOCK_FRAMES);
        } else if (p->engine == SYNTH_ENGINE_BOWED) {
            tiles_bowed_voice_render(&v->u.bw, &in, l, r, BLOCK_FRAMES);
        } else if (p->engine == SYNTH_ENGINE_BUBBLE) {
            tiles_bubble_voice_render(&v->u.bb, p, &b->bubbles, 48u, &in, l, r, BLOCK_FRAMES);
            b->bubbles.at += (float)BLOCK_FRAMES * b->bubbles.step;
        } else if (p->engine == SYNTH_ENGINE_PIANO) {
            tiles_piano_voice_render(&v->u.pn, p, &in, l, r, BLOCK_FRAMES);
        } else {
            synth_voice_render(&v->u.sv, &s_ctx, &in, l, r, BLOCK_FRAMES);
        }
        total += cycles() - t0;
        done += BLOCK_FRAMES;
    }
    s_want_also = 0u;
    return (uint32_t)(total / done);
}

uint8_t tiles_audio_engine_track(uint8_t channel, bool *from_lane) {
    *from_lane = true;
    switch (channel) {
    case TILES_MIDI_CH_SEQ_LANE_0:
        return 0u;
    case TILES_MIDI_CH_SEQ_LANE_1:
        return 1u;
    case TILES_MIDI_CH_SEQ_LANE_2:
        return 2u;
    case TILES_MIDI_CH_SEQ_LANE_3:
        return 3u;
    default:
        break;
    }
    *from_lane = false;
    uint8_t live = s_live_track;
    switch (channel) {
    case TILES_MIDI_CH_CHORD: /* Prism, Duet's chords, the chord strip */
        return live < TILES_AUDIO_TRACKS ? live : 2u;
    case TILES_MIDI_CH_GAME: /* the physics modes, bouncing notes, games */
        return s_world_track;
    case TILES_MIDI_CH_DRUMS:
        return TILES_AUDIO_TRACK_DRUMS;
    default: /* the MPE master and pool: melodic, Duet's melody, bass */
        return live < TILES_AUDIO_TRACKS ? live : 1u;
    }
}

/* The voice to give up on `track` (-1: any): the quietest releasing tail,
 * else (unless tails_only) the oldest sequencer note, else, for a played
 * note only, the oldest played note but a chord's lowest. From any track, a
 * track's last held note stays: a chord never silences the bass. */
static voice_t *victim(int32_t track, bool tails_only, bool take_played) {
    voice_t *tail = NULL, *lane = NULL, *played = NULL;
    uint8_t held[TILES_AUDIO_TRACKS] = {0}, low[TILES_AUDIO_TRACKS];
    memset(low, 0xFF, sizeof(low));
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        const voice_t *v = &s_voice[i];
        if (v->state != VOICE_OFF && v->state != VOICE_RELEASE && !v->marked && !v->layer) {
            held[v->track]++;
            low[v->track] = !v->lane && v->note < low[v->track] ? v->note : low[v->track];
        }
    }
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        voice_t *v = &s_voice[i];
        if (v->state == VOICE_OFF || v->marked || v->fast || (track >= 0 && v->track != (uint8_t)track)) {
            continue; /* a voice being cut has given way already */
        }
        if (v->layer && pair_of(v) != NULL) {
            continue; /* it goes with its note */
        }
        if (v->state == VOICE_RELEASE) {
            if (tail == NULL || (v->unheard ? 0.0f : voice_level(v)) < (tail->unheard ? 0.0f : voice_level(tail))) {
                tail = v;
            }
        } else if (track < 0 && held[v->track] < 2u && !take_played) {
            continue;
        } else if (v->lane) {
            if (lane == NULL || v->age < lane->age) {
                lane = v;
            }
        } else if ((v->note != low[v->track] || held[v->track] < 2u) && (played == NULL || v->age < played->age)) {
            played = v;
        }
    }
    if (tail != NULL || tails_only) {
        return tail;
    }
    if (lane != NULL) {
        return lane;
    }
    return take_played ? played : NULL;
}

/* The next voice to give way for a note on `track`. A track at its 6 gives
 * from itself first (a played note takes its lane's voice). Otherwise: a
 * releasing tail anywhere, this track's oldest sequencer note, the oldest
 * sequencer note anywhere, then (for a played note) the oldest played note
 * on the busiest track. A sequencer note never takes a played one. */
static voice_t *next_victim(uint8_t track, bool played, bool from_track) {
    if (from_track) {
        return victim((int32_t)track, false, played);
    }
    voice_t *v = victim(-1, true, false);
    if (v == NULL) {
        v = victim((int32_t)track, false, false);
    }
    if (v == NULL) {
        v = victim(-1, false, false);
    }
    if (v == NULL && played) {
        uint32_t count[TILES_AUDIO_TRACKS] = {0};
        for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
            if (s_voice[i].state != VOICE_OFF && !s_voice[i].marked) {
                count[s_voice[i].track]++;
            }
        }
        uint8_t busiest = 0u;
        for (uint8_t t = 1u; t < TILES_AUDIO_TRACKS; t++) {
            if (count[t] > count[busiest]) {
                busiest = t;
            }
        }
        v = victim((int32_t)busiest, false, true);
    }
    return v;
}

/* A wavetable voice of `copies` unison copies, against the sound's full count. */
TILES_AUDIO_COLD static float thin_share(const synth_patch_t *p, uint32_t copies) {
    uint32_t full = p->unison < 1u ? 1u : p->unison;
    if (p->engine != SYNTH_ENGINE_WAVETABLE || copies >= full || synth_patch_form(p) == SYNTH_FORM_SYNC) {
        return 1.0f;
    }
    return (THIN_FIXED + (float)copies) / (THIN_FIXED + (float)full);
}

/* Ends a note quickly, its layer with it. */
static void give_way(voice_t *v) {
    voice_t *both[2] = {v, pair_of(v)};
    for (uint32_t i = 0; i < 2u && both[i] != NULL; i++) {
        fade_out(both[i]);
    }
}

/* How much of the budget may be taken with a voice of this many copies in:
 * wide ones stop early, so the notes to come have room. */
static float room_for(uint32_t copies) {
    return copies > 3u ? 0.7f : copies > 1u ? 0.88f : 1.0f;
}

/* Struck again, a note of `p` rises from where it is (else it starts
 * afresh): a slow attack, or a mono sound that glides. */
TILES_AUDIO_COLD static bool rises(const voice_t *v, const synth_patch_t *p) {
    const synth_patch_t *u = p->under;
    bool carries = (p->engine == SYNTH_ENGINE_WAVETABLE || p->engine == SYNTH_ENGINE_GRAIN) &&
                   (u == NULL || u->engine == SYNTH_ENGINE_WAVETABLE || u->engine == SYNTH_ENGINE_GRAIN);
    bool glides = p->voice_mode == SYNTH_MONO && p->glide_ms > 0.0f;
    return v->patch == p && ((carries && (glides || p->amp.attack_ms >= RISE_MS)) ||
                             (glides && u == NULL && p->engine == SYNTH_ENGINE_FM));
}

/* Whether a note of `copies` (0: the sound's own) brings its layer. */
static bool with_layer(uint8_t track, uint8_t copies) {
    return s_track_sound[track]->under != NULL && (copies == 0u || copies >= THIN_LAYER_MIN);
}

/* A voice's part of the core, cycles a sample (its layer has its own). */
static inline float voice_cost(const voice_t *v) {
    return s_cost[v->track] * v->share * (v->still ? STILL_SHARE : 1.0f);
}

/* The same, a silent layer at its full cost: a lean brings it in at once. */
static inline float voice_claim(const voice_t *v) {
    return s_cost[v->track] * v->share * (v->still && v->unheard ? STILL_SHARE : 1.0f);
}

/* A note's, its layer's with it. */
static float note_claim(const voice_t *v) {
    const voice_t *p = pair_of(v);
    return voice_claim(v) + (p != NULL && !p->fast ? voice_claim(p) : 0.0f);
}

/* The strings' bodies: those that ring, and the tracks' in `also`. */
static SMALL float bodies(uint32_t also) {
    float cost = 0.0f;
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        cost += s_body_rings[t] || ((also >> t) & 1u) != 0u ? s_body_cost[t] : 0.0f;
    }
    return cost;
}

/* Every voice has a cost (its track's, measured live, times its share);
 * the voices together stay inside the budget. A wide unison note that
 * doesn't fit starts thinner first (5, 3, then 1 copy and no layer: a
 * chord stays whole, a little less thick; a one-copy note drops its
 * layer); still too big, or no slot for it, it takes room in the order
 * above, as many voices as it needs; if they aren't enough it is skipped
 * and nothing is taken (false). `copies` gets the thinner count, or 0. */
static bool make_room(uint8_t track, bool lane, uint8_t *copies) {
    *copies = 0u;
    uint32_t on_track = 0, sounding = 0, asked = 1u << track;
    int32_t slots = 0; /* free, or soon: fading voices leave theirs */
    float load = 0.0f, dear = 0.0f, dears = 0.0f; /* `dears` voices worth handing to the other core */
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        sounding |= s_voice[i].state != VOICE_OFF && !s_voice[i].layer ? 1u << s_voice[i].track : 0u;
    }
    /* A track none of whose notes sound starts again from its estimate: the
     * cost learned while leaned on, or from a layer outliving its note (a
     * fraction of a voice), is several times a fresh strike's. */
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        if (((sounding >> t) & 1u) == 0u) {
            s_cost[t] = s_cost_est[t];
        }
    }
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        const voice_t *v = &s_voice[i];
        if (v->state == VOICE_OFF || v->fast) {
            slots++;
            continue; /* fading out: neither the track's nor the budget's */
        }
        float cost = voice_claim(v);
        load += cost;
        dear += cost >= HELP_WORTH ? cost : 0.0f;
        dears += cost >= HELP_WORTH ? 1.0f : 0.0f;
        on_track += v->track == track && !v->layer ? 1u : 0u; /* a layered note is one */
    }
    for (uint32_t i = 0; i < s_waiting; i++) {
        const waiting_t *w = &s_wait[i];
        asked |= 1u << w->track;
        bool two = with_layer(w->track, w->copies);
        float cost = s_cost[w->track] * (w->copies != 0u ? thin_share(s_track_sound[w->track], w->copies) : 1.0f);
        load += cost + (two ? s_cost[w->track] * s_layer_share[w->track] : 0.0f);
        dear += cost >= HELP_WORTH ? cost : 0.0f;
        dears += cost >= HELP_WORTH ? 1.0f : 0.0f;
        on_track += w->track == track ? 1u : 0u;
        slots -= two ? 2 : 1;
    }
    load += bodies(asked);
    /* What the other core takes off this one. */
    if (s_cost[track] >= HELP_WORTH) { /* the note asking */
        dear += s_cost[track];
        dears += 1.0f;
    }
    float jobs = dears - 1.0f < (float)HELP_JOBS ? dears - 1.0f : (float)HELP_JOBS;
    float part = jobs > 0.0f ? __builtin_fminf(dear * jobs / dears, HELP_PART * s_core_cycles) : 0.0f;
    float budget = s_budget + s_help * HELP_SURE * part;
    if (s_waiting == WAITING_MAX) {
        return false;
    }
    bool played = !lane;
    bool track_full = on_track >= TILES_AUDIO_TRACK_VOICES;
    const synth_patch_t *p = s_track_sound[track];
    float under = p->under != NULL ? s_cost[track] * s_layer_share[track] : 0.0f;
    float need = s_cost[track] + under;
    int32_t need_slots = p->under != NULL ? 2 : 1;
    bool affordable = load + need <= budget * room_for(p->unison);
    if (!track_full && slots >= need_slots && affordable) {
        return true;
    }
    static const uint8_t k_thinner[3] = {5u, 3u, 1u};
    for (uint32_t i = 0; i < 3u && !track_full && !affordable; i++) {
        bool layered = k_thinner[i] >= THIN_LAYER_MIN && under > 0.0f;
        bool thinner = k_thinner[i] < p->unison || (k_thinner[i] < THIN_LAYER_MIN && under > 0.0f);
        float cost = s_cost[track] * thin_share(p, k_thinner[i]) + (layered ? under : 0.0f);
        if (thinner && slots >= (layered ? 2 : 1) && load + cost <= budget * room_for(k_thinner[i])) {
            *copies = k_thinner[i];
            s_thinned++;
            return true;
        }
    }
    bool fits = false, first = true;
    while (!fits) {
        voice_t *v = next_victim(track, played, track_full && first);
        if (v == NULL) {
            break;
        }
        v->marked = true;
        first = false;
        load -= note_claim(v);
        slots += pair_of(v) != NULL ? 2 : 1;
        fits = load + need <= budget && slots >= need_slots;
    }
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        voice_t *v = &s_voice[i];
        if (v->marked) {
            v->marked = false;
            if (fits) {
                s_cut++;
                give_way(v);
            }
        }
    }
    return fits;
}

static float raw_pressure(const voice_t *v) {
    return s_pressure[v->channel] > v->poly ? s_pressure[v->channel] : v->poly;
}

/* What a sound hears is what the hand adds after the strike. A bow needs
 * weight from the first touch: half of it is the whole pressure. */
/* The sound a voice belongs to: a layer's, its note's (or the track's). */
static const synth_patch_t *owner_of(const voice_t *v) {
    if (!v->layer) {
        return v->patch;
    }
    const voice_t *p = pair_of(v);
    return p != NULL ? p->patch : v->track < TILES_AUDIO_TRACKS ? s_track_sound[v->track] : NULL;
}

/* The routes' sources the engine has for every voice (no LFO or
 * envelope: the wavetable voice's own), into src[SYNTH_SRC_COUNT]. */
static __attribute__((noinline)) void route_sources(const voice_t *v, const synth_input_t *in, float *src) {
    for (uint32_t i = 0; i < SYNTH_SRC_COUNT; i++) {
        src[i] = 0.0f;
    }
    src[SYNTH_SRC_VELOCITY] = in->velocity;
    src[SYNTH_SRC_PRESSURE] = in->pressure;
    src[SYNTH_SRC_TILT] = in->slide;
    src[SYNTH_SRC_BEND] = in->bend;
    src[SYNTH_SRC_MOTION] = in->motion;
    src[SYNTH_SRC_RANDOM] = v->random;
    src[SYNTH_SRC_KEY] = ((float)v->note - 60.0f) * (1.0f / 12.0f);
}

/* What a sound's routes add to `dst`. */
static __attribute__((noinline)) float routed(const synth_patch_t *p, const float *src, uint8_t dst) {
    float sum = 0.0f;
    for (uint32_t i = 0; p != NULL && i < SYNTH_ROUTES; i++) {
        const synth_route_t *rt = &p->routes[i];
        sum += rt->dst == dst && rt->src < SYNTH_SRC_COUNT ? src[rt->src] * (float)rt->amount * 0.001f : 0.0f;
    }
    return sum;
}

/* A route of `p` reaching `dst` (SYNTH_DST_COUNT: any). */
static SMALL bool has_route(const synth_patch_t *p, uint8_t dst) {
    for (uint32_t i = 0; i < SYNTH_ROUTES; i++) {
        if ((p->routes[i].dst == dst || dst == SYNTH_DST_COUNT) && p->routes[i].src != SYNTH_SRC_NONE) {
            return true;
        }
    }
    return false;
}

#define ROUTE_BEND_FULL 12.0f /* semitones: a bend route's 1 */

static __attribute__((noinline)) synth_input_t voice_input(const voice_t *v) {
    bool on_track = v->track < TILES_AUDIO_TRACKS;
    synth_input_t in = {(float)v->note + s_bend[v->channel] + v->detune, v->velocity, v->press.press, s_slide[v->channel],
                        on_track ? s_macro[v->track] : 0.0f,
                        synth_clamp(s_bend[v->channel] * (1.0f / ROUTE_BEND_FULL), -1.0f, 1.0f),
                        on_track ? s_motion[v->track] : 0.0f};
    /* The tilt that isn't bend moves a layer's morph. */
    const synth_patch_t *owner = owner_of(v);
    if (v->layer && owner != NULL) {
        in.macro += owner->layer_tilt * in.slide;
    }
    /* The wavetable voice takes its own routes, LFOs and envelopes too. */
    if (engine_of(v) != SYNTH_ENGINE_WAVETABLE && v->patch != NULL && has_route(v->patch, SYNTH_DST_COUNT)) {
        float src[SYNTH_SRC_COUNT];
        route_sources(v, &in, src);
        in.note += routed(v->patch, src, SYNTH_DST_PITCH);
        in.macro += routed(v->patch, src, SYNTH_DST_MORPH);
    }
    in.macro = synth_clamp(in.macro, -1.0f, 1.0f);
    return in;
}

/* A voice's share of its note now: the balance between a sound and its
 * layer (leaning past the strike moves it, the same for both), and a level
 * route outside the wavetable engine. */
static __attribute__((noinline)) float voice_gain(const voice_t *v, const synth_input_t *in) {
    const synth_patch_t *owner = owner_of(v);
    bool level = engine_of(v) != SYNTH_ENGINE_WAVETABLE && v->patch != NULL && has_route(v->patch, SYNTH_DST_LEVEL);
    bool layered = owner != NULL && owner->under != NULL &&
                   (owner->layer_balance != 0.0f || owner->layer_pressure != 0.0f || has_route(owner, SYNTH_DST_LAYER));
    if (!level && !layered) {
        return 1.0f;
    }
    float src[SYNTH_SRC_COUNT];
    route_sources(v, in, src);
    float g = level ? 1.0f + routed(v->patch, src, SYNTH_DST_LEVEL) : 1.0f;
    if (layered) {
        float b = synth_clamp(owner->layer_balance + owner->layer_pressure * v->press.press +
                                  routed(owner, src, SYNTH_DST_LAYER),
                              -1.0f, 1.0f);
        g *= v->layer ? (b < 0.0f ? 1.0f - b * b : 1.0f) : (b > 0.0f ? 1.0f - b * b : 1.0f);
    }
    return g < 0.0f ? 0.0f : g;
}

/* What a sound's notes start with, at most `copies` of its own (0: all):
 * ready since it was picked, but for a thinner one. */
static const synth_ready_t *ready_for(uint8_t track, const synth_patch_t *p, uint8_t copies) {
    for (uint32_t k = 0; k < 2u; k++) {
        for (uint32_t under = 0; under < 2u; under++) {
            const synth_ready_t *r = &s_ready[track][k][under];
            if (r->patch == p && (copies == 0u || copies >= r->copies)) {
                return r;
            }
        }
    }
    synth_ready_t *thin = &s_ready_thin[track];
    if (thin->patch != p || thin->copies != copies) {
        synth_voice_prepare(thin, p, copies);
    }
    return thin;
}

/* Line memory for `v`'s string, clear of every sounding voice's and of the
 * same note's first voice (still off, its start under way); NULL: none
 * left. One note starts at a time (start_job_t). */
TILES_AUDIO_COLD static int16_t *string_lines(const voice_t *v, uint32_t units) {
    int16_t *pool = strings_now();
    if (pool == NULL || units == 0u) {
        return NULL;
    }
    pool += TILES_AUDIO_TRACKS * TILES_BODY_NET_SAMPLES;
    const voice_t *first = __atomic_load_n(&s_start.state, __ATOMIC_ACQUIRE) != JOB_NONE ? s_start.v : NULL;
    uint32_t used = 0, want = (1u << units) - 1u;
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        const voice_t *o = &s_voice[i];
        bool on = __atomic_load_n(&o->state, __ATOMIC_ACQUIRE) != VOICE_OFF || o == first;
        if (o != v && on && tiles_bowed_is_string(o->patch) && o->u.bw.units != 0u) {
            uint32_t at = (uint32_t)(o->u.bw.str.near - pool) / TILES_STRING_UNIT;
            used |= ((1u << o->u.bw.units) - 1u) << at;
        }
    }
    for (uint32_t at = 0; at + units <= STRING_UNITS; at++) {
        if ((used & (want << at)) == 0u) {
            return pool + at * TILES_STRING_UNIT;
        }
    }
    return NULL;
}

/* Everything but its state: the caller switches it on. */
static void start_voice(voice_t *v, const synth_patch_t *patch, uint8_t channel, uint8_t note, uint8_t velocity,
                        uint8_t track, bool lane, bool legato, uint8_t copies) {
    if (v->state == VOICE_OFF) { /* else it rises from where it is */
        float in_blocks = synth_clamp(EDGE_IN_MIN + 0.375f * (60.0f - (float)note), EDGE_IN_MIN, EDGE_IN_MAX);
        v->gain = 0.0f;
        v->edge = 0.0f;
        v->edge_step = 1.0f / in_blocks;
    } else if (v->unheard) {
        v->edge_step = 1.0f / EDGE_IN_MIN;
    }
    v->unheard = false;
    v->still = false;
    v->turns = 0u;
    v->all = 0.0f;
    v->highs = 0.0f;
    if (!legato) { /* a glide keeps its note's pitch offset */
        uint32_t h = (s_age + 1u) * 2654435761u;
        v->detune = ((float)(h >> 8) * (2.0f / 16777216.0f) - 1.0f) * VOICE_DETUNE;
    }
    v->channel = channel;
    v->note = note;
    v->track = track;
    v->lane = lane;
    v->fast = false;
    v->lift = 0u;
    v->velocity = (float)velocity / 127.0f;
    v->poly = 0.0f;
    v->layer = false;
    v->random = ((float)((s_age * 2246822519u) >> 8) * (2.0f / 16777216.0f)) - 1.0f;
    v->pair = TILES_AUDIO_VOICES; /* none */
    synth_press_start(&v->press);
    if (!legato) {
        v->press.press = 0.0f;
    }
    v->age = ++s_age;
    bool same_sound = v->patch == patch;
    if (v->engine != patch->engine) { /* the slot last played another one (its patch may hold a new sound by now) */
        memset(&v->u, 0, sizeof(v->u));
        v->engine = patch->engine;
    }
    v->patch = patch;
    synth_input_t in = voice_input(v);
    if (patch->engine == SYNTH_ENGINE_FM) {
        tiles_fm_input_t fin = fm_input(&in);
        bool glide = legato || (patch->voice_mode == SYNTH_MONO && !v->whole); /* as the wavetable voice */
        tiles_fm_voice_start(&v->u.fm, patch->fm, &fin, glide ? patch->glide_ms : 0.0f, legato);
    } else if (patch->engine == SYNTH_ENGINE_GRAIN) {
        bool sounding = same_sound && tiles_grain_voice_active(&v->u.gr);
        tiles_grain_voice_start(&v->u.gr, patch, &in, s_age * 2654435761u, sounding, legato);
    } else if (patch->engine == SYNTH_ENGINE_BOWED) {
        uint32_t units = tiles_bowed_voice_units(patch, in.note, s_bend_reach);
        int16_t *lines = string_lines(v, units);
        if (lines == NULL) {
            units = tiles_bowed_voice_units(patch, in.note, STRING_BEND_DOWN);
            lines = string_lines(v, units);
        }
        tiles_bowed_voice_start(&v->u.bw, patch, &in, s_age * 2654435761u, legato && same_sound, lines, units);
    } else if (patch->engine == SYNTH_ENGINE_BUBBLE) {
        tiles_bubble_voice_start(&v->u.bb, patch, &in, s_age * 2654435761u, legato && same_sound);
    } else if (patch->engine == SYNTH_ENGINE_PIANO) {
        tiles_piano_voice_start(&v->u.pn, patch, &in, legato && same_sound);
    } else {
        v->u.sv.copies_cap = copies;
        synth_voice_start(&v->u.sv, patch, ready_for(track, patch, copies), &in, s_age * 2654435761u, legato);
    }
    v->share = patch->engine == SYNTH_ENGINE_WAVETABLE ? thin_share(patch, v->u.sv.copies) : 1.0f;
}

static voice_t *free_slot(const voice_t *but) {
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        if (s_voice[i].state == VOICE_OFF && &s_voice[i] != but) {
            return &s_voice[i];
        }
    }
    return NULL;
}

/* The second sound of the note `v` just started (any engine: a hybrid), in
 * `l`: the one it had, or a free slot; none (NULL): the note goes without. */
static void start_layer(voice_t *v, voice_t *l, const synth_patch_t *under, bool legato) {
    if (l == NULL) {
        return;
    }
    l->whole = v->whole;
    start_voice(l, under, v->channel, v->note, (uint8_t)(v->velocity * 127.0f + 0.5f), v->track, v->lane, legato, 0u);
    l->layer = true;
    l->age = v->age;
    l->detune = v->detune;
    l->share = s_layer_share[v->track];
    l->pair = (uint8_t)(v - s_voice);
    v->pair = (uint8_t)(l - s_voice);
}

static void start_run(start_job_t *j) {
    const waiting_t *w = &j->w;
    j->v->whole = w->whole;
    start_voice(j->v, j->patch, w->channel, w->note, w->velocity, w->track, w->lane, false, w->copies);
    if (j->layer != NULL) {
        start_layer(j->v, j->l, j->layer, false);
    }
}

static void start_on(start_job_t *j) {
    j->v->state = VOICE_ON;
    if (j->layer != NULL && j->l != NULL) {
        j->l->state = VOICE_ON;
    }
    __atomic_store_n(&j->state, JOB_NONE, __ATOMIC_RELEASE);
}

/* A put-up start that is done, switched on; one the other core hasn't come
 * to in a block, done here. True while it is still at it. */
static SMALL bool starting(bool block) {
    start_job_t *j = &s_start;
    uint32_t state = __atomic_load_n(&j->state, __ATOMIC_ACQUIRE);
    if (state == JOB_NONE) {
        return false;
    }
    j->blocks += block ? 1u : 0u;
    if (state == JOB_UP && j->blocks > 1u && job_take(&j->state)) {
        start_run(j);
        state = JOB_DONE;
    }
    if (state != JOB_DONE) {
        return true;
    }
    start_on(j);
    return false;
}

bool tiles_audio_engine_busy(void) {
    if (starting(false)) {
        return true;
    }
    return s_waiting == WAITING_MAX;
}

/* The notes cut for a chord would fade on top of it: past a share of this
 * core (the other takes most of them), or with the core full, a note of
 * `cost` waits them out, 5 ms at most. */
static SMALL bool fades_first(float cost) {
    float fading = 0.0f;
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        const voice_t *v = &s_voice[i];
        fading += v->state != VOICE_OFF && v->fast ? voice_cost(v) : 0.0f;
    }
    return fading * (1.0f - HELP_SURE * s_help) > FADING_MOST * s_core_cycles ||
           (fading > 0.0f && s_pass + cost > PASS_FULL * s_core_cycles);
}

/* A note make_room() let in, in free slots; false while the voices giving
 * way still hold them, or the core. */
static bool start_note(const waiting_t *w) {
    if (fades_first(s_cost[w->track])) {
        return false;
    }
    const synth_patch_t *patch = s_track_sound[w->track];
    const synth_patch_t *layer =
        with_layer(w->track, w->copies) ? __atomic_load_n(&patch->under, __ATOMIC_ACQUIRE) : NULL;
    voice_t *v = free_slot(NULL), *l = layer != NULL ? free_slot(v) : NULL;
    bool fading = false;
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        fading |= s_voice[i].state != VOICE_OFF && s_voice[i].fast;
    }
    if (v == NULL || (layer != NULL && l == NULL && fading)) {
        return false;
    }
    s_start.w = *w;
    s_start.v = v;
    s_start.l = l;
    s_start.patch = patch;
    s_start.layer = layer;
    s_start.blocks = 0u;
    s_pass += s_pass > 0.0f ? s_cost[w->track] : 0.0f; /* until it is measured */
    if (s_help_ring == NULL) {
        s_start.state = JOB_TAKEN;
        start_run(&s_start);
        start_on(&s_start);
        return true;
    }
    __atomic_store_n(&s_start.state, JOB_UP, __ATOMIC_RELEASE);
    s_help_ring();
    return true;
}

static void start_or_wait(waiting_t w) {
    if ((s_waiting != 0u || starting(false) || !start_note(&w)) && s_waiting < WAITING_MAX) {
        s_wait[s_waiting++] = w;
    }
}

/* One a block, so a chord's starts don't land in the same one. */
static void start_waiting(void) {
    if (start_note(&s_wait[0])) {
        s_waiting--;
        memmove(s_wait, &s_wait[1], s_waiting * sizeof(s_wait[0]));
    }
}

/* A mono track's one voice (sounding, or its tail; its layer goes with it). */
TILES_AUDIO_COLD static voice_t *mono_voice(uint8_t track) {
    voice_t *found = NULL;
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        voice_t *v = &s_voice[i];
        if (v->state != VOICE_OFF && v->track == track && !v->whole && !v->fast && !v->layer &&
            (found == NULL || v->age > found->age)) {
            found = v;
        }
    }
    return found;
}

TILES_AUDIO_COLD static void mono_forget(uint8_t track, uint8_t channel, uint8_t note) {
    uint8_t n = s_mono_count[track], k = 0;
    for (uint8_t i = 0; i < n; i++) {
        held_note_t h = s_mono_held[track][i];
        if (!(h.channel == channel && h.note == note)) {
            s_mono_held[track][k++] = h;
        }
    }
    s_mono_count[track] = k;
}

/* A note into the voice `v` that already sounds, its layer beside it (the
 * one it had, gliding with it on a legato step). */
static void mono_start(voice_t *v, const synth_patch_t *patch, uint8_t channel, uint8_t note, uint8_t velocity,
                       uint8_t track, bool lane, bool legato) {
    voice_t *old = pair_of(v);
    start_voice(v, patch, channel, note, velocity, track, lane, legato, 0u);
    v->state = VOICE_ON;
    const synth_patch_t *layer = __atomic_load_n(&patch->under, __ATOMIC_ACQUIRE);
    if (layer != NULL) {
        voice_t *l = old != NULL ? old : free_slot(NULL);
        start_layer(v, l, layer, legato && old != NULL);
        if (l != NULL) {
            l->state = VOICE_ON;
        }
    } else if (old != NULL) {
        give_way(old);
    }
}

static void note_on(uint8_t channel, uint8_t note, uint8_t velocity) {
    bool lane;
    uint8_t track = tiles_audio_engine_track(channel, &lane);
    if (track == TILES_AUDIO_TRACK_DRUMS) {
        return; /* drums are the sampler's (usb_audio.c) */
    }
    const synth_patch_t *patch = s_track_sound[track];
    /* A one-note sound still plays a chord whole: a chord pad's, or a loop's
     * notes that start together. */
    bool mono = patch->voice_mode != SYNTH_POLY;
    bool whole = mono && (channel == TILES_MIDI_CH_CHORD ||
                          (lane && s_mono_count[track] > 0u && s_blocks - s_mono_at[track] <= TOGETHER_BLOCKS));
    s_mono_at[track] = whole ? s_blocks : s_mono_at[track];
    if (mono && !whole) {
        /* Mono: the newest held note sounds; legato glides into it while
         * another is still held. */
        mono_forget(track, channel, note);
        if (s_mono_count[track] == MONO_STACK) {
            mono_forget(track, s_mono_held[track][0].channel, s_mono_held[track][0].note);
        }
        bool held_before = s_mono_count[track] > 0u;
        s_mono_held[track][s_mono_count[track]++] = (held_note_t){channel, note, velocity};
        s_mono_at[track] = s_blocks;
        voice_t *v = mono_voice(track);
        if (v != NULL) {
            bool legato = patch->voice_mode == SYNTH_LEGATO && held_before && v->state != VOICE_RELEASE;
            if (legato || rises(v, patch)) {
                mono_start(v, patch, channel, note, velocity, track, lane, legato);
            } else {
                give_way(v);
                start_or_wait((waiting_t){channel, note, velocity, track, 0u, lane, false});
            }
            return;
        }
        waiting_drop(track, NOT_WHOLE, 0u);
    }
    /* The same note again: struck again, never two. */
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        voice_t *v = &s_voice[i];
        if (v->state != VOICE_OFF && !v->fast && !v->layer && v->channel == channel && v->note == note) {
            if (rises(v, patch)) {
                mono_start(v, patch, channel, note, velocity, track, lane, false);
                return;
            }
            give_way(v);
        }
    }
    uint8_t copies;
    if (make_room(track, lane, &copies)) {
        start_or_wait((waiting_t){channel, note, velocity, track, copies, lane, whole});
    }
}

/* The track a mono sound holds the note on: the live track may have changed
 * under a held key. */
TILES_AUDIO_COLD static uint8_t mono_holder(uint8_t channel, uint8_t note, uint8_t track) {
    for (uint8_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        for (uint8_t i = 0; i < s_mono_count[t]; i++) {
            if (s_mono_held[t][i].channel == channel && s_mono_held[t][i].note == note) {
                return t;
            }
        }
    }
    return track;
}

TILES_AUDIO_COLD static void note_off(uint8_t channel, uint8_t note, uint8_t lift) {
    bool lane;
    uint8_t track = mono_holder(channel, note, tiles_audio_engine_track(channel, &lane));
    waiting_drop(0xFFu, channel, note);
    if (track < TILES_AUDIO_TRACKS && s_track_sound[track]->voice_mode != SYNTH_POLY) {
        mono_forget(track, channel, note);
        voice_t *v = mono_voice(track);
        if (v != NULL && v->channel == channel && v->note == note && v->state == VOICE_ON && s_mono_count[track] > 0u) {
            /* Back to the newest note still held, gliding. */
            held_note_t h = s_mono_held[track][s_mono_count[track] - 1u];
            mono_start(v, s_track_sound[track], h.channel, h.note, h.velocity, track, lane, true);
            return;
        }
    }
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        voice_t *v = &s_voice[i];
        if (v->state == VOICE_ON && v->channel == channel && v->note == note) {
            v->lift = lift;
            v->state = s_sustain[channel] ? VOICE_HELD : VOICE_RELEASE;
            if (v->state == VOICE_RELEASE) {
                voice_release(v);
            }
        }
    }
}

TILES_AUDIO_COLD static void release_channel(uint8_t channel, bool held_only) {
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        voice_t *v = &s_voice[i];
        if (v->channel != channel) {
            continue;
        }
        if (v->state == VOICE_HELD || (!held_only && v->state == VOICE_ON)) {
            v->state = VOICE_RELEASE;
            voice_release(v);
        }
    }
}

void tiles_audio_engine_midi(uint8_t status, uint8_t data1, uint8_t data2) {
    uint8_t channel = status & 0x0Fu;
    switch (status & 0xF0u) {
        case 0x90u:
            if (data2 > 0u) {
                note_on(channel, data1 & 0x7Fu, data2);
            } else {
                note_off(channel, data1 & 0x7Fu, 0u);
            }
            break;
        case 0x80u:
            note_off(channel, data1 & 0x7Fu, data2 & 0x7Fu); /* its release velocity: the lift */
            break;
        case 0xA0u:
            for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
                voice_t *v = &s_voice[i];
                if (v->state != VOICE_OFF && v->channel == channel && v->note == data1) {
                    v->poly = (float)data2 / 127.0f;
                }
            }
            break;
        case 0xD0u:
            s_pressure[channel] = (float)(data1 + data2) / 127.0f; /* data2: past a full press (midi_out.c) */
            break;
        case 0xE0u: {
            int32_t bend = (int32_t)(((uint32_t)data2 << 7) | data1) - 8192;
            s_bend[channel] = (float)bend / 8192.0f * (float)s_bend_range[channel];
            break;
        }
        case 0xB0u:
            if (data1 == 64u) {
                s_sustain[channel] = data2 >= 64u;
                if (!s_sustain[channel]) {
                    release_channel(channel, true);
                }
            } else if (data1 == 74u) {
                s_slide[channel] = (float)data2 / 127.0f;
            } else if (data1 == 1u) {
                bool lane;
                uint8_t track = tiles_audio_engine_track(channel, &lane);
                if (track < TILES_AUDIO_TRACKS) {
                    s_motion[track] = (float)data2 / 127.0f;
                }
            } else if (data1 == 120u || data1 == 123u) {
                release_channel(channel, false);
                bool lane;
                uint8_t track = tiles_audio_engine_track(channel, &lane);
                if (track < TILES_AUDIO_TRACKS) {
                    s_mono_count[track] = 0u;
                    waiting_drop(track, 0xFFu, 0u);
                }
            }
            break;
        default:
            break;
    }
}

static bool engine_run(voice_t *v, const synth_input_t *inp, float *l, float *r, uint32_t n);

/* ---- The other core's help ------------------------------------------------- */

/* When the notes ask for much of this core, up to HELP_JOBS of them a block
 * are put up: whichever core comes to one first renders it, so the sound
 * never waits for a busy core and is the same whoever did it. */
typedef struct {
    uint32_t state; /* JOB_*: taken with a compare and swap */
    voice_t *v;
    synth_input_t in;
    float to;    /* the voice's gain at the block's end */
    uint32_t n, us;
    bool helped;
    bool sounds; /* after the block */
    float l[BLOCK_FRAMES], r[BLOCK_FRAMES];
} job_t;
static job_t s_job[HELP_JOBS];

static SMALL void job_run(job_t *j) {
    memset(j->l, 0, sizeof(j->l));
    memset(j->r, 0, sizeof(j->r));
    j->sounds = engine_run(j->v, &j->in, j->l, j->r, j->n);
}

void TILES_AUDIO_HOT(tiles_audio_engine_help)(void) {
    if (job_take(&s_start.state)) {
        start_run(&s_start);
        __atomic_store_n(&s_start.state, JOB_DONE, __ATOMIC_RELEASE);
    }
    for (uint32_t i = 0; i < HELP_JOBS; i++) {
        job_t *j = &s_job[i];
        if (job_take(&j->state)) {
            uint32_t t0 = s_now_us != NULL ? s_now_us() : 0u;
            job_run(j);
            j->helped = true;
            j->us = s_now_us != NULL ? s_now_us() - t0 : 0u;
            __atomic_store_n(&j->state, JOB_DONE, __ATOMIC_RELEASE);
        }
    }
}

TILES_AUDIO_COLD float tiles_audio_engine_helped(void) {
    return s_help;
}

TILES_AUDIO_COLD void tiles_audio_engine_set_helper(void (*ring)(void)) {
    s_help = ring != NULL ? 1.0f : 0.0f;
    s_help_ring = ring;
}

/* A block on: its pressure and what it hears (`in`); its gain at the block's end. */
static __attribute__((noinline)) float voice_step(voice_t *v, synth_input_t *in, uint32_t n) {
    if (v->state == VOICE_ON) { /* let go, it keeps the pressure it had */
        synth_press_step(&v->press, raw_pressure(v), (float)n * (1.0f / (float)TILES_AUDIO_RATE_HZ));
    }
    *in = voice_input(v);
    float g = voice_gain(v, in);
    if (v->edge_step != 0.0f) {
        float e = synth_clamp(v->edge + v->edge_step, 0.0f, 1.0f);
        v->edge = e;
        v->edge_step = e == 1.0f ? 0.0f : v->edge_step;
        g *= e * e * (3.0f - 2.0f * e);
    }
    return g;
}

/* A block's energy, and its slopes': the highs weigh most in those. */
static __attribute__((noinline)) void TILES_AUDIO_HOT(energy)(const float *l, const float *r, uint32_t n, float *all,
                                                              float *highs) {
    float e = 0.0f, d = 0.0f, pl = l[0], pr = r[0];
    for (uint32_t i = 0; i < n; i++) {
        float x = l[i], y = r[i], dx = x - pl, dy = y - pr;
        e += x * x + y * y;
        d += dx * dx + dy * dy;
        pl = x;
        pr = y;
    }
    *all = e;
    *highs = d;
}

/* Whether an engine can go on unrendered: a string's motion is its sound. */
static inline bool goes_on(const voice_t *v) {
    return engine_of(v) != SYNTH_ENGINE_BOWED;
}

static inline bool turn(const voice_t *v) {
    return (s_listen + (uint32_t)(v - s_voice)) % LISTEN_BLOCKS == 0u;
}

static inline bool listens(const voice_t *v) {
    return turn(v) && !v->fast && !v->unheard && goes_on(v) &&
           (v->state == VOICE_RELEASE || (s_listen / LISTEN_BLOCKS) % LISTEN_HELD == 0u);
}

/* Whether `v` at `level` (energy) is over `share` of the mix: at its
 * track's level, a drive lifting it all it can. */
static bool over_mix(const voice_t *v, float level, float share) {
    float drive = s_fx_now[v->track].drive, g = MIX_GAIN * s_level_now[v->track] * (1.0f + 24.0f * drive * drive);
    level *= g * g;
    return v->all * level > share * s_mix_all || v->highs * level > share * s_mix_highs;
}

/* A voice's block, its gain aside: how loud it gets, for its level. Let go
 * and buried (its gain is 1 by then), it starts out. */
static SMALL void listen(voice_t *v, const synth_input_t *in, const float *l, const float *r, uint32_t n) {
    float all, highs, level = voice_level(v), at_one = 1.0f / (level * level + 1e-9f);
    energy(l, r, n, &all, &highs);
    bool held = v->state != VOICE_RELEASE;
    float fall = held ? LISTEN_FALL_HELD : LISTEN_FALL;
    uint32_t turns = v->turns + (held ? LISTEN_HELD : 1u);
    v->all = __builtin_fmaxf(all * at_one, v->all * fall);
    v->highs = __builtin_fmaxf(highs * at_one, v->highs * fall);
    v->turns = (uint8_t)(turns < 255u ? turns : 255u);
    bool sparse = engine_of(v) == SYNTH_ENGINE_GRAIN || engine_of(v) == SYNTH_ENGINE_BUBBLE;
    if (v->state == VOICE_RELEASE && v->edge_step == 0.0f && v->turns >= (sparse ? 255u : LISTEN_TURNS) &&
        !over_mix(v, level * level, UNHEARD)) {
        v->unheard = true;
        v->leant = in->slide + in->macro;
        v->edge_step = -EDGE_OUT;
    }
}

/* An unheard tail comes back once the mix has let it out, or a lean may
 * have, if there is room. */
static SMALL void listen_again(voice_t *v, const synth_input_t *in) {
    float level = voice_level(v);
    if ((over_mix(v, level * level, HEARD) || __builtin_fabsf(in->slide + in->macro - v->leant) > LEANT) &&
        s_load + s_cost[v->track] * v->share < s_budget) {
        v->unheard = false;
        v->turns = 0u;
        v->edge_step = 1.0f / EDGE_IN_MIN;
    }
}

/* A voice into l and r; at a share of its note (coming in or going out, a
 * hybrid's balance, a level route) through a block of its own, the share
 * ramped across it. */
static void TILES_AUDIO_HOT(render_voice)(voice_t *v, float *l, float *r, uint32_t n) {
    synth_input_t in;
    float g = voice_step(v, &in, n);
    v->still = g == 0.0f && v->gain == 0.0f && goes_on(v);
    if (v->still) {
        v->state = engine_run(v, &in, NULL, NULL, n) && !v->fast ? v->state : VOICE_OFF;
        if (v->state != VOICE_OFF && v->unheard && turn(v)) {
            listen_again(v, &in);
        }
        return;
    }
    bool hear = listens(v);
    if (g == 1.0f && v->gain == 1.0f && !hear) {
        v->state = engine_run(v, &in, l, r, n) ? v->state : VOICE_OFF;
        return;
    }
    float bl[BLOCK_FRAMES] = {0}, br[BLOCK_FRAMES] = {0};
    v->state = engine_run(v, &in, bl, br, n) ? v->state : VOICE_OFF;
    if (hear) {
        listen(v, &in, bl, br, n);
    }
    float from = v->gain, step = (g - from) / (float)n;
    for (uint32_t i = 0; i < n; i++) {
        l[i] += bl[i] * from;
        r[i] += br[i] * from;
        from += step;
    }
    v->gain = g;
    if (v->fast && v->edge == 0.0f) {
        voice_rest(v);
        v->state = VOICE_OFF;
    }
}

/* Puts up a block's voices for the other core: those fading out (on top of
 * the ones they gave way to), then others until this core has HELP_FROM of
 * its budget left to do, or the other its part. The tracks they are on. */
static SMALL uint32_t jobs_put_up(uint32_t n) {
    float load = 0.0f, dearest = 0.0f;
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        const voice_t *v = &s_voice[i];
        if (v->state != VOICE_OFF && !v->fast) {
            float cost = voice_cost(v);
            load += cost;
            dearest = cost > dearest ? cost : dearest;
        }
    }
    load += bodies(0u);
    float part = s_core_cycles * (load > HELP_FULL * s_budget ? HELP_PART_FULL : HELP_PART);
    float want = __builtin_fminf(load - HELP_FROM * s_budget, part);
    float worth = __builtin_fmaxf(HELP_WORTH, 0.5f * dearest);
    uint32_t up = 0, tracks = 0;
    for (uint32_t pass = 0; pass < 2u; pass++) {
        for (uint32_t i = 0; i < TILES_AUDIO_VOICES && up < HELP_JOBS; i++) {
            voice_t *v = &s_voice[i];
            if (v->state == VOICE_OFF || v->still || v->fast != (pass == 0u)) {
                continue;
            }
            float cost = voice_cost(v);
            if (cost < (pass == 0u ? HELP_WORTH : worth) || (pass == 1u && 0.5f * cost > want)) {
                continue;
            }
            want -= pass == 1u ? cost : 0.0f;
            tracks |= 1u << v->track;
            job_t *j = &s_job[up++];
            j->v = v;
            j->to = voice_step(v, &j->in, n);
            j->n = n;
            j->helped = false;
            __atomic_store_n(&j->state, JOB_UP, __ATOMIC_RELEASE);
        }
    }
    if (up != 0u) {
        s_help_ring();
    }
    return tracks;
}

static bool put_up(const voice_t *v) {
    bool is = false;
    for (uint32_t i = 0; i < HELP_JOBS; i++) {
        is |= s_job[i].state != JOB_NONE && s_job[i].v == v;
    }
    return is;
}

/* `track`'s notes that were put up, a bowed one into bl and br (its body's
 * input), the others into l and r; rendered here if the other core hasn't
 * come to them. The cycles it spent, less those spent here waiting for it:
 * with this core's time for the track, what its notes cost. */
static SMALL float jobs_collect(uint32_t track, float *bl, float *br, float *l, float *r) {
    float cycles = 0.0f;
    for (uint32_t i = 0; i < HELP_JOBS; i++) {
        job_t *j = &s_job[i];
        voice_t *v = j->v;
        if (j->state == JOB_NONE || v->track != track) {
            continue;
        }
        if (job_take(&j->state)) {
            job_run(j);
        } else if (__atomic_load_n(&j->state, __ATOMIC_ACQUIRE) != JOB_DONE) {
            uint32_t t0 = s_now_us != NULL ? s_now_us() : 0u;
            while (__atomic_load_n(&j->state, __ATOMIC_ACQUIRE) != JOB_DONE) {
            }
            cycles -= s_now_us != NULL ? (float)(s_now_us() - t0) * s_clk_mhz : 0.0f;
        }
        j->state = JOB_NONE;
        s_help += ((j->helped ? 1.0f : 0.0f) - s_help) * (1.0f / 32.0f);
        cycles += j->helped ? (float)j->us * s_clk_mhz : 0.0f;
        if (listens(v)) {
            listen(v, &j->in, j->l, j->r, j->n);
        }
        bool bowed = engine_of(v) == SYNTH_ENGINE_BOWED;
        float *to_l = bowed ? bl : l, *to_r = bowed ? br : r;
        float from = v->gain, step = (j->to - from) / (float)j->n;
        for (uint32_t k = 0; k < j->n; k++) {
            to_l[k] += j->l[k] * from;
            to_r[k] += j->r[k] * from;
            from += step;
        }
        v->gain = j->to;
        if (v->fast && v->edge == 0.0f) {
            voice_rest(v);
            v->state = VOICE_OFF;
        } else if (!j->sounds) {
            v->state = VOICE_OFF;
        }
    }
    return cycles;
}

/* A block of a voice's sound added to l and r: only what is the voice's own
 * is written, so either core may. False once it has ended. */
static bool TILES_AUDIO_HOT(engine_run)(voice_t *v, const synth_input_t *inp, float *l, float *r, uint32_t n) {
    synth_input_t in = *inp;
    if (engine_of(v) == SYNTH_ENGINE_BUBBLE) {
        const tiles_bubble_world_t *world = v->track < TILES_AUDIO_TRACKS ? &s_bubbles[v->track] : NULL;
        tiles_bubble_voice_render(&v->u.bb, v->patch, world, v->note, &in, l, r, n);
        return tiles_bubble_voice_active(&v->u.bb);
    }
    if (engine_of(v) == SYNTH_ENGINE_PIANO) {
        tiles_piano_voice_render(&v->u.pn, v->patch, &in, l, r, n);
        return tiles_piano_voice_active(&v->u.pn);
    }
    if (engine_of(v) == SYNTH_ENGINE_GRAIN) {
        tiles_grain_voice_render(&v->u.gr, v->patch, &s_ctx, &in, l, r, n);
        return tiles_grain_voice_active(&v->u.gr);
    }
    if (engine_of(v) == SYNTH_ENGINE_BOWED) {
        tiles_bowed_voice_render(&v->u.bw, &in, l, r, n);
        return tiles_bowed_voice_active(&v->u.bw);
    }
    if (is_fm(v)) {
        tiles_fm_input_t fin = fm_input(&in);
        tiles_fm_voice_render(&v->u.fm, &fin, fm_gain(v, &in), l, r, n);
        return tiles_fm_voice_active(&v->u.fm);
    }
    synth_voice_render(&v->u.sv, &s_ctx, &in, l, r, n);
    return synth_voice_active(&v->u.sv);
}

/* Learns each track's cost per voice from the block's timing, and holds
 * the voices under the ceiling: the smoothed load over it several blocks
 * running ends the quietest voice quickly (a tail, then a sequencer note,
 * then the oldest played note). A voice fading out (5 ms) is left out of
 * the load: counted, the guard would end another while it fades, then
 * another (a 7-voice chord once lost 6). */
static void TILES_AUDIO_HOT(guard)(const float *track_cycles, const float *helped, const float *track_body,
                                   const float *track_shares, const float *track_fading, uint32_t n) {
    float total = 0.0f, fading = 0.0f;
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        total += track_cycles[t];
        fading += track_fading[t] * s_cost[t];
    }
    if (total > s_core_cycles * (float)n * PAUSED_RATIO) {
        return; /* paused (a flash write): neither learned from nor counted */
    }
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        if (track_shares[t] > 0.0f) { /* a full voice's cost: thinned ones count their share */
            float per_voice = (track_cycles[t] + helped[t] - track_body[t]) / (track_shares[t] * (float)n);
            s_cost[t] += (per_voice - s_cost[t]) * COST_SMOOTHING;
        }
        if (track_body[t] > 0.0f) {
            s_body_cost[t] += (track_body[t] / (float)n - s_body_cost[t]) * COST_SMOOTHING;
        }
    }
    s_load += (total / (float)n - fading - s_load) * LOAD_SMOOTHING;
    if (s_load <= s_ceiling) {
        s_over_blocks = 0;
        return;
    }
    if (++s_over_blocks < GUARD_BLOCKS) {
        return;
    }
    s_over_blocks = 0;
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        s_voice[i].marked = s_voice[i].fast; /* already ending */
    }
    voice_t *v = victim(-1, false, true);
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        s_voice[i].marked = false;
    }
    if (v != NULL) {
        s_load -= note_claim(v); /* its fade isn't load from here */
        give_way(v);
        s_shed++;
    }
}

/* Voices into each track's block, the kit into the drums'; then per track
 * (at the mix level) its inserts and pump, into the mix and the sends; the
 * shared effects; the master. */
/* A track's effects toward what its sound or a setting asks (at once while
 * it is silent): a jump would click. */
static SMALL void fx_step(uint32_t t, bool silent) {
    s_fx_moving[t] = false; /* first: a change from now on is seen next time */
    float *now = (float *)&s_fx_now[t];
    const float *to = (const float *)&s_track_fx[t];
    bool moving = false;
    for (uint32_t k = 0; k < sizeof(tiles_fx_amounts_t) / sizeof(float); k++) {
        float d = to[k] - now[k];
        bool there = silent || __builtin_fabsf(d) < 1e-3f;
        now[k] = there ? to[k] : now[k] + d * FX_STEP;
        moving |= !there;
    }
    if (moving) {
        s_fx_moving[t] = true;
    }
}

static SMALL bool rings(const float *l, const float *r, uint32_t n) {
    float peak = 0.0f;
    for (uint32_t i = 0; i < n; i++) {
        peak = __builtin_fmaxf(peak, __builtin_fmaxf(__builtin_fabsf(l[i]), __builtin_fabsf(r[i])));
    }
    return peak > RINGS;
}

static float level_step(uint32_t t) {
    return s_level_now[t] + synth_clamp(s_level[t] - s_level_now[t], -LEVEL_STEP, LEVEL_STEP);
}

/* The mix and the shared effects' sends, a block. */
typedef struct {
    float l[BLOCK_FRAMES], r[BLOCK_FRAMES], chorus[BLOCK_FRAMES], clear[BLOCK_FRAMES], delay[BLOCK_FRAMES], reverb[BLOCK_FRAMES],
        resonator[BLOCK_FRAMES];
} mix_t;

/* A track's block, or a drum's: its level (moving), its inserts, then into
 * the mix and the sends. False: a bad number, nothing mixed. */
static __attribute__((noinline)) bool into_mix(mix_t *m, float *l, float *r, const tiles_fx_amounts_t *fx, float space,
                                               tiles_fx_insert_t *insert, float from, float to, uint32_t n) {
    float g = from, step = (to - from) / (float)n;
    for (uint32_t i = 0; i < n; i++) {
        l[i] *= g;
        r[i] *= g;
        g += step;
    }
    float to_clear = fx->chorus * fx->clear, to_ensemble = fx->chorus - to_clear;
    float to_delay = synth_clamp(fx->delay * space, 0.0f, 1.0f);
    float to_reverb = synth_clamp(fx->reverb * space, 0.0f, 1.0f);
    float to_resonator = synth_clamp(fx->resonator * space, 0.0f, 1.0f);
    tiles_fx_insert(insert, fx, l, r, n);
    float level = 0.0f;
    for (uint32_t i = 0; i < n; i++) {
        level += __builtin_fabsf(l[i]) + __builtin_fabsf(r[i]);
    }
    if (!synth_level_ok(level)) {
        return false;
    }
    for (uint32_t i = 0; i < n; i++) {
        m->l[i] += l[i];
        m->r[i] += r[i];
        float x = 0.5f * (l[i] + r[i]);
        m->chorus[i] += x * to_ensemble;
        m->clear[i] += x * to_clear;
        m->delay[i] += x * to_delay;
        m->reverb[i] += x * to_reverb;
        m->resonator[i] += x * to_resonator;
    }
    return true;
}

/* A drum's own amounts toward what is asked, or the kit's (at once while it
 * is silent): true once it has none of its own and is where the kit is. */
static SMALL bool drum_fx_step(uint32_t d, tiles_fx_amounts_t *fx) {
    bool back = ((s_drums_own >> d) & 1u) == 0u;
    float *of[TILES_DRUM_FX_COUNT] = {&fx->reverb, &fx->delay, &fx->chorus, &fx->drive, &fx->crush};
    for (uint32_t k = 0; k < TILES_DRUM_FX_COUNT; k++) {
        uint8_t own = s_drum_fx[d][k];
        float to = own != TILES_DRUM_FX_KIT ? (float)(own - 1u) * (1.0f / 200.0f) : *of[k];
        float left = to - s_drum[d].now[k];
        bool there = !s_drum[d].rings || __builtin_fabsf(left) < 1e-3f;
        s_drum[d].now[k] = there ? to : s_drum[d].now[k] + left * FX_STEP;
        *of[k] = s_drum[d].now[k];
        back = back && there;
    }
    return back;
}

/* The drums with effects of their own, one at a time, beside the kit. */
static SMALL void drums_apart(mix_t *m, float from, float to, uint32_t n) {
    const tiles_fx_amounts_t *kit = &s_fx_now[TILES_AUDIO_TRACK_DRUMS];
    for (uint32_t d = 0; d < DRUMS; d++) {
        if (((s_drums_apart >> d) & 1u) == 0u) {
            continue;
        }
        float l[BLOCK_FRAMES] = {0}, r[BLOCK_FRAMES] = {0};
        tiles_sampler_render((uint8_t)(1u << d), l, r, n);
        tiles_drum_synth_render((uint8_t)(1u << d), l, r, n);
        bool sounds = rings(l, r, n);
        s_drum[d].rings = s_drum[d].rings || sounds;
        tiles_fx_amounts_t fx = *kit;
        if (drum_fx_step(d, &fx)) {
            s_drums_apart &= (uint8_t)~(1u << d); /* from the next block */
        }
        if (!s_drum[d].rings) {
            continue;
        }
        if (!into_mix(m, l, r, &fx, 1.0f, &s_drum[d].insert, from, to, n)) {
            tiles_fx_insert_reset(&s_drum[d].insert);
            tiles_drum_synth_rest();
            s_master.rescues++;
        }
        s_drum[d].rings = sounds || rings(l, r, n);
    }
}

/* Before a block: drums newly on their own go on from where the kit's
 * effects are. */
static SMALL void drums_leave(uint8_t fresh) {
    const tiles_fx_amounts_t *kit = &s_fx_now[TILES_AUDIO_TRACK_DRUMS];
    for (uint32_t d = 0; d < DRUMS; d++) {
        if ((fresh >> d) & 1u) {
            const float now[TILES_DRUM_FX_COUNT] = {kit->reverb, kit->delay, kit->chorus, kit->drive, kit->crush};
            memcpy(s_drum[d].now, now, sizeof(now));
            s_drum[d].insert = s_insert[TILES_AUDIO_TRACK_DRUMS];
            s_drum[d].rings = s_rings[TILES_AUDIO_TRACK_DRUMS];
        }
    }
    s_drums_apart |= fresh;
}

void TILES_AUDIO_HOT(tiles_audio_engine_pass)(uint32_t us, uint32_t n) {
    float all = (float)us * s_clk_mhz / (float)n, rest = all - s_counted;
    if (rest < s_core_cycles * 0.5f) { /* else a flash write's pause */
        s_rest += (rest - s_rest) * REST_SMOOTHING;
    }
    s_pass += (__builtin_fminf(all, 1.25f * s_core_cycles) - s_pass) * PASS_SMOOTHING;
}

static void TILES_AUDIO_HOT(render_block)(int32_t *out_lr, uint32_t n) {
    float track_cycles[TILES_AUDIO_TRACKS] = {0}, helped[TILES_AUDIO_TRACKS] = {0}, track_body[TILES_AUDIO_TRACKS] = {0};
    uint32_t track_voices[TILES_AUDIO_TRACKS] = {0};
    float track_shares[TILES_AUDIO_TRACKS] = {0}, track_fading[TILES_AUDIO_TRACKS] = {0};
    if (!starting(true) && s_waiting != 0u) {
        start_waiting();
    }
    /* Tracks with voices put up last: the other core gets on meanwhile. */
    uint32_t up_tracks = s_help_ring != NULL ? jobs_put_up(n) : 0u;
    for (uint32_t k = 0; k < 2u * TILES_AUDIO_TRACKS; k++) {
        uint32_t t = k % TILES_AUDIO_TRACKS;
        if ((up_tracks >> t & 1u) != k / TILES_AUDIO_TRACKS) {
            continue;
        }
        float *tl = s_track_l[t], *tr = s_track_r[t];
        memset(tl, 0, n * sizeof(float));
        memset(tr, 0, n * sizeof(float));
        uint32_t t0 = s_now_us != NULL ? s_now_us() : 0u;
        float press = -1.0f;
        /* A bowed sound's notes (the track's or its layer's) through its
         * body, the rest beside them; the last one's body rings on. */
        const synth_patch_t *sound = __atomic_load_n(&s_track_sound[t], __ATOMIC_ACQUIRE);
        const synth_patch_t *under = sound != NULL ? __atomic_load_n(&sound->under, __ATOMIC_ACQUIRE) : NULL;
        const tiles_bowed_params_t *body = sound == NULL                                   ? NULL
                                           : sound->engine == SYNTH_ENGINE_BOWED             ? sound->bowed
                                           : under != NULL && under->engine == SYNTH_ENGINE_BOWED ? under->bowed
                                                                                            : NULL;
        float bl[BLOCK_FRAMES] = {0}, br[BLOCK_FRAMES] = {0};
        bool bowed = false;
        for (uint32_t vi = 0; vi < TILES_AUDIO_VOICES; vi++) {
            voice_t *v = &s_voice[vi];
            if (v->state != VOICE_OFF && v->track == t) {
                track_fading[t] += v->fast ? v->share : 0.0f;
                if (engine_of(v) == SYNTH_ENGINE_BOWED) {
                    bowed = true;
                    body = v->fast ? NULL : body; /* the next sound's body waits until this one's out */
                    if (!put_up(v)) {
                        render_voice(v, bl, br, n);
                    }
                } else if (!put_up(v)) {
                    render_voice(v, tl, tr, n);
                }
                press = v->state == VOICE_ON && v->press.press > press ? v->press.press : press;
                track_voices[t]++;
                track_shares[t] += v->share * (v->still ? STILL_SHARE : 1.0f);
            }
        }
        if ((up_tracks >> t & 1u) != 0u) {
            helped[t] = jobs_collect(t, bl, br, tl, tr);
        }
        if (bowed || s_body_rings[t]) {
            uint32_t b0 = s_now_us != NULL ? s_now_us() : 0u;
            int16_t *nets = strings_now();
            tiles_bowed_body_render(&s_body[t], body, nets != NULL ? nets + t * TILES_BODY_NET_SAMPLES : NULL, bl, br, n);
            s_body_rings[t] = bowed || rings(bl, br, n);
            for (uint32_t i = 0; i < n; i++) {
                tl[i] += bl[i];
                tr[i] += br[i];
            }
            track_body[t] = s_now_us != NULL ? (float)(s_now_us() - b0) * s_clk_mhz : 0.0f;
        }
        if (press >= 0.0f) { /* all let go: the sends stay where the hand left them */
            s_space[t] += (press - s_space[t]) * SPACE_SMOOTHING;
        }
        if (s_now_us != NULL) {
            track_cycles[t] = (float)(s_now_us() - t0) * s_clk_mhz;
        }
    }
    if (s_now_us != NULL) {
        guard(track_cycles, helped, track_body, track_shares, track_fading, n);
    }

    /* The kit: the sampler, and the drum machine if it rings. */
    uint32_t drums_t0 = s_now_us != NULL ? s_now_us() : 0u;
    float *drums_l = s_track_l[TILES_AUDIO_TRACK_DRUMS], *drums_r = s_track_r[TILES_AUDIO_TRACK_DRUMS];
    memset(drums_l, 0, n * sizeof(float));
    memset(drums_r, 0, n * sizeof(float));
    uint8_t fresh = (uint8_t)(s_drums_own & ~s_drums_apart);
    if (fresh != 0u) {
        drums_leave(fresh);
    }
    tiles_sampler_render((uint8_t)~s_drums_apart, drums_l, drums_r, n);
    tiles_drum_synth_render((uint8_t)~s_drums_apart, drums_l, drums_r, n);

    uint32_t fx_t0 = s_now_us != NULL ? s_now_us() : 0u;
    mix_t mix;
    memset(&mix, 0, sizeof(mix));
    float *mix_l = mix.l, *mix_r = mix.r;
    tiles_fx_block_begin(n, s_ctx.beats_per_second);
    for (uint32_t t = 0; t < TILES_FX_TARGETS; t++) {
        bool drums = t == TILES_AUDIO_TRACK_DRUMS;
        __asm__("" : "+r"(drums)); /* else the compiler makes the drums a loop of their own: 1.2 KB of RAM */
        bool sounds = drums ? rings(drums_l, drums_r, n) : track_voices[t] != 0u;
        bool silent = !sounds && !s_rings[t] && (drums || !s_body_rings[t]);
        float gain = drums ? DRUM_GAIN : MIX_GAIN, was = gain * s_level_now[t], to = level_step(t);
        if (drums && s_drums_apart != 0u) {
            drums_apart(&mix, was, gain * to, n);
        }
        if (s_fx_moving[t]) {
            fx_step(t, !s_rings[t]); /* as the last block left it: a first note finds them there */
        }
        if (silent) {
            s_level_now[t] = drums && s_drums_apart != 0u ? to : s_level[t]; /* else a drum of its own would jump */
            continue;
        }
        float *tl = s_track_l[t], *tr = s_track_r[t];
        s_level_now[t] = to;
        float space = drums ? 1.0f : 1.0f + s_track_sound[t]->pressure_space * s_space[t];
        if (!into_mix(&mix, tl, tr, &s_fx_now[t], space, &s_insert[t], was, gain * to, n)) {
            rescue_track((uint8_t)t, tl, tr, n);
        }
        s_rings[t] = sounds || rings(tl, tr, n);
    }
    tiles_fx_busses(mix.chorus, mix.clear, mix.delay, mix.reverb, mix_l, mix_r, n, s_ctx.beats_per_second);
    tiles_fx_resonator(mix.resonator, mix_l, mix_r, n);
    if (s_now_us != NULL) {
        float a_us = s_clk_mhz / (float)n, fx = (float)(s_now_us() - fx_t0) * a_us, kit = (float)(fx_t0 - drums_t0) * a_us;
        if (fx + kit < s_core_cycles * PAUSED_RATIO) { /* a flash write's pause is neither's */
            s_fx_cost += (fx - s_fx_cost) * COST_SMOOTHING;
            s_drum_cost += (kit - s_drum_cost) * COST_SMOOTHING;
        }
        s_counted = fx + kit;
        for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
            s_counted += track_cycles[t] / (float)n;
        }
        s_fx_held = __builtin_fmaxf(s_fx_cost + s_drum_cost, s_fx_held - FX_HELD_FALL * (float)n);
        float reserve = __builtin_fmaxf((float)TILES_AUDIO_RESERVE_CYCLES, s_fx_held + __builtin_fmaxf(s_rest, (float)TILES_AUDIO_RESERVE_REST));
        s_budget = s_target_cycles - reserve;
        s_ceiling = s_ceiling_cycles - reserve;
    }

    if (s_listen % LISTEN_MIX == 0u) {
        float all, highs;
        energy(mix_l, mix_r, n, &all, &highs);
        if (synth_level_ok(all)) {
            s_mix_all += (all - s_mix_all) * (all < s_mix_all ? MIX_FALL : MIX_RISE);
            s_mix_highs += (highs - s_mix_highs) * (highs < s_mix_highs ? MIX_FALL : MIX_RISE);
        }
    }
    s_listen++;

    if (s_click.amp > 1e-4f) { /* after the effects: never in a reverb */
        for (uint32_t i = 0; i < n; i++) {
            float c = (s_click.amp - s_click.under) * synth_sin_turns(s_click.phase);
            mix_l[i] += c;
            mix_r[i] += c;
            s_click.phase += s_click.inc;
            s_click.amp *= s_click.decay;
            s_click.under *= s_click.in;
        }
    }

    float peak = s_master.peak, level = 0.0f;
    uint32_t clips = 0;
    for (uint32_t i = 0; i < n; i++) {
        float al = __builtin_fabsf(mix_l[i]), ar = __builtin_fabsf(mix_r[i]);
        peak = __builtin_fmaxf(peak, __builtin_fmaxf(al, ar));
        level += al + ar;
        clips += (uint32_t)(al > 1.0f) + (uint32_t)(ar > 1.0f); /* full scale passed before the master */
    }
    if (!synth_level_ok(level)) {
        rescue_mix(mix_l, mix_r, n);
        peak = s_master.peak;
        clips = 0u;
    }
    s_faint_frames = level > FAINT * (float)(2u * n) ? 0u : s_faint_frames + n;
    uint32_t limited = tiles_master_limited();
    tiles_master_process(mix_l, mix_r, n);
    for (uint32_t i = 0; i < n; i++) {
        out_lr[2u * i] = (int32_t)(mix_l[i] * 8388607.0f) * 256; /* 24 bits in the top of the subslot */
        out_lr[2u * i + 1u] = (int32_t)(mix_r[i] * 8388607.0f) * 256;
    }
    s_master.peak = peak;
    s_master.knee += tiles_master_limited() - limited; /* samples the limiter turned down */
    s_master.clips += clips;
}

/* Lends the delay's line to the tape while a track wants it, keeps the
 * wanted slot copied in (again after a reload, or the effects' memory
 * coming back from the pad capture), and gives it back after. */
static void tape_service(void) {
    if (s_tape.buf != NULL && (tiles_fx_memory_lent() || tiles_fx_generation() != s_tape.fx_gen)) {
        tape_drop(); /* the memory went: nothing to give back */
    }
    if (s_tape_tracks == 0u) {
        if (s_tape.buf != NULL) {
            tape_drop();
            tiles_fx_delay_return();
        }
    } else if (s_tape.buf == NULL && !tiles_fx_memory_lent()) {
        s_tape.buf = tiles_fx_delay_lend(&s_tape.room);
        s_tape.fx_gen = tiles_fx_generation();
        s_tape.slot = -1;
    }
    if (s_tape.buf != NULL) {
        int32_t slot = tiles_sampler_loaded_slot(s_tape_slot);
        if (slot < 0) {
            tiles_sampler_copy_stop();
            s_tape.slot = -1;
        } else if (slot != s_tape.slot || tiles_sampler_slot_gen((uint8_t)slot) != s_tape.slot_gen) {
            s_tape.slot = slot;
            s_tape.slot_gen = tiles_sampler_slot_gen((uint8_t)slot);
            tiles_sampler_copy_start((uint8_t)slot, s_tape.buf, s_tape.room);
        }
    }
    s_ctx.tape = s_tape.buf;
    s_ctx.tape_frames = s_tape.buf != NULL ? tiles_sampler_copy_frames() : 0u;
    /* Any slot to one loudness: a quiet one up to 18 dB, a loud one down
     * to -12 dB (TAPE_RMS by ear against the pads, first guess). */
    float rms = s_ctx.tape_frames > 0u ? tiles_sampler_copy_rms() : 0.0f;
    s_ctx.tape_gain = rms > 0.0f ? synth_clamp(TAPE_RMS / rms, 0.25f, 8.0f) : 1.0f;
}

uint32_t tiles_audio_engine_tape_frames(void) {
    return s_ctx.tape_frames;
}

/* A track's sound, or its layer, has bubbles on the grid. */
static SMALL bool in_time(const synth_patch_t *p) {
    return p != NULL && p->engine == SYNTH_ENGINE_BUBBLE && p->bubble != NULL && p->bubble->grid > 0.0f;
}

/* What the bubbles follow in the next n frames, for the tracks that have any in time. */
static SMALL void bubbles_follow(uint32_t n) {
    const float at = 4.0f * (float)(s_beat & 255u) + s_in_beat; /* 256 beats: whole 16-step patterns */
    const float step = s_ctx.beats_per_second * (4.0f / (float)TILES_AUDIO_RATE_HZ);
    uint32_t tracks = 0;
    for (uint32_t t = 0; t < TILES_AUDIO_TRACKS; t++) {
        const synth_patch_t *p = __atomic_load_n(&s_track_sound[t], __ATOMIC_ACQUIRE);
        if (in_time(p) || (p != NULL && in_time(__atomic_load_n(&p->under, __ATOMIC_ACQUIRE)))) {
            tracks |= 1u << t;
            tiles_bubble_world_t *w = &s_bubbles[t];
            memset(w, 0, sizeof(*w));
            w->at = at;
            w->step = step;
            w->scale = tiles_fx_scale();
        }
    }
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES && tracks != 0u; i++) {
        const voice_t *v = &s_voice[i];
        if ((v->state == VOICE_ON || v->state == VOICE_HELD) && !v->layer && v->track < TILES_AUDIO_TRACKS &&
            (tracks >> v->track & 1u) != 0u) {
            tiles_bubble_world_t *w = &s_bubbles[v->track];
            w->low[(v->note & 127u) >> 3] |= (uint8_t)(1u << (v->note & 7u));
            w->held |= (uint16_t)(1u << (v->note % 12u));
        }
    }
    s_in_beat += (float)n * step;
    if (s_in_beat >= 4.0f) {
        s_in_beat -= 4.0f;
        s_beat++;
    }
}

void tiles_audio_engine_render(int32_t *out_lr, uint32_t frames) {
    __atomic_store_n(&s_rendering, true, __ATOMIC_SEQ_CST); /* before any bank pointer is read */
    tape_service();
    while (frames > 0u) {
        uint32_t n = frames < BLOCK_FRAMES ? frames : BLOCK_FRAMES;
        bubbles_follow(n);
        render_block(out_lr, n);
        s_blocks++;
        out_lr += 2u * n;
        frames -= n;
    }
    __atomic_store_n(&s_render_seq, s_render_seq + 1u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_rendering, false, __ATOMIC_SEQ_CST);
}

/* Counts leave out voices being cut (a 5 ms fade): they gave way already. */
uint8_t tiles_audio_engine_active_voices(void) {
    uint8_t count = 0;
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        if (s_voice[i].state != VOICE_OFF && !s_voice[i].fast) {
            count++;
        }
    }
    return count;
}

uint8_t tiles_audio_engine_track_voices(uint8_t track) {
    uint8_t count = 0;
    for (uint32_t i = 0; i < TILES_AUDIO_VOICES; i++) {
        if (s_voice[i].state != VOICE_OFF && !s_voice[i].fast && s_voice[i].track == track) {
            count++;
        }
    }
    return count;
}
