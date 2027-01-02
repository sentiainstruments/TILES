#pragma once

/* The sound TILES makes itself: the wavetable, FM and granular engines
 * (synth_voice.h, fm_voice.h, grain_voice.h) playing the MIDI TILES
 * sends, on four tracks plus drums, a sound (patch) per track
 * (docs/architecture/audio-engine.md, "Tracks"; synth-engines.md). Plain C with no Pico dependencies, so
 * test/test_audio_engine.c runs it on the computer. Runs on core 1
 * (audio/usb_audio.c). */

#include "feel.h"

#include <stdbool.h>
#include <stdint.h>

#define TILES_AUDIO_RATE_HZ 48000u
#define TILES_AUDIO_TRACKS 4u
#define TILES_AUDIO_TRACK_DRUMS TILES_AUDIO_TRACKS /* the kit: no voices here yet */
#define TILES_AUDIO_VOICES 20u      /* slots: five a track; the budget decides how many sound, stealing the oldest */
#define TILES_AUDIO_TRACK_VOICES 6u /* one track's most: a chord leaves the others room */
#define TILES_AUDIO_DRUM_VOICES 5u  /* drum samples ringing at once (the sampler) */

/* The guardrails (docs/architecture/audio-engine.md, "Guardrails"): every
 * voice together stays under TARGET % of core 1, after the reserve for the
 * effects, the drums and the rest of a pass (measured on unit 2, cycles per sample: plate 242 and
 * delay 71 at 24 kHz, ensemble 102, overdrive 122 a driven track, drum
 * samples ~65 each; all the effects live at most 644 in a soak with four
 * driven tracks); the live guard ends voices above CEILING %. */
#define TILES_AUDIO_TARGET_PCT 90u
#define TILES_AUDIO_CEILING_PCT 95u
#define TILES_AUDIO_RESERVE_CYCLES 1050u
/* When the effects and the kit measure more than the reserve plans for (four
 * driven tracks reach ~1,300, a synthesized kit ~1,500), the reserve is
 * their recent most plus the rest of a pass: the master, USB, the notes
 * coming in (tiles_audio_engine_pass()), this at least. */
#define TILES_AUDIO_RESERVE_REST 200u

/* Wavetable banks in RAM at once (42 KB each), any of the library's
 * (wavetable.h), built on core 0 when a sound needs one
 * (tiles_audio_engine_service()). Every track's sound fits while the four
 * want at most this many. */
#define TILES_AUDIO_WT_SLOTS 4u

/* Builds the wavetables the tracks' sounds need and fills the other slots
 * (~50 ms a bank, the first time) and clears the effects; call once before anything else. bend_range is the
 * semitones a full pitch bend means (what TILES announces to receivers),
 * tiles_audio_engine_set_bend_range() one channel's.
 * clk_mhz sets the budget; now_us (NULL: none) times each track's voices
 * live, to learn their cost and run the load guard. */
void tiles_audio_engine_init(uint8_t bend_range_semitones, uint32_t clk_mhz, uint32_t (*now_us)(void));
void tiles_audio_engine_set_bend_range(uint8_t channel, uint8_t semitones);
/* How far down the player's tilt may bend a note: a bowed string's line
 * memory is made long enough for it, if there is room (at least 4). */
void tiles_audio_engine_set_bend_reach(uint8_t semitones);

/* Core 1, after a block of n frames: all the pass took, its waits left out. */
void tiles_audio_engine_pass(uint32_t us, uint32_t n);
/* Another core's help with the dearest notes: `ring` asks it to call
 * tiles_audio_engine_help() soon (NULL: none). Late or never, the notes are
 * rendered here: the sound is the same. */
void tiles_audio_engine_set_helper(void (*ring)(void));
void tiles_audio_engine_help(void);
/* Hand it no MIDI just now: a note is being started, or as many as it can
 * hold wait for the ones cut to fade (a few ms). */
bool tiles_audio_engine_busy(void);
/* How much of what was offered it took lately, 0..1. */
float tiles_audio_engine_helped(void);

/* One channel message (status 0x80-0xEF). Note on/off (a note-off's
 * release velocity: the lift), poly and channel pressure, pitch bend,
 * CC 64 (sustain), CC 74 (slide), CC 120/123 (all off). */
void tiles_audio_engine_midi(uint8_t status, uint8_t data1, uint8_t data2);

/* Renders frames (a multiple of 8) of interleaved stereo, signed 24-bit
 * audio in the top 24 bits of each int32 (USB audio's 4-byte subslot
 * layout). */
void tiles_audio_engine_render(int32_t *out_lr, uint32_t frames);

/* Voices still sounding (releases included). */
uint8_t tiles_audio_engine_active_voices(void);

/* For the motors (feel.h), from core 0: the energy now of the played note
 * `note` on `channel` (TILES_FEEL_ANY_NOTE: of all of them there, a
 * chord's) and what its sound's routes add, -1..1 and past; false if it
 * doesn't sound. The feel of the sound `channel` plays. A drum's energy. */
bool tiles_audio_engine_feel(uint8_t channel, uint8_t note, float *energy_now, float *routes);
tiles_feel_t tiles_audio_engine_feel_sound(uint8_t channel);
float tiles_audio_engine_feel_drum(uint8_t drum);

/* The track a channel plays on (0-3, or TILES_AUDIO_TRACK_DRUMS) and
 * whether it is a sequencer lane's: lane N is track N; melodic, Duet's
 * melody and bass guitar share lane 2's track, chords lane 3's, the
 * physics modes lane 4's. */
uint8_t tiles_audio_engine_track(uint8_t channel, bool *from_lane);


/* Voices sounding on one track (releases included). */
uint8_t tiles_audio_engine_track_voices(uint8_t track);

/* A track's cost per voice in cycles per sample: set when an engine loads
 * (its measured figure), then followed live. */
void tiles_audio_engine_set_track_cost(uint8_t track, uint32_t cycles);
uint32_t tiles_audio_engine_track_cost(uint8_t track);

/* Voices the load guard has ended since boot. */
uint32_t tiles_audio_engine_shed_count(void);
/* Voices sounding that nobody could hear now, so not rendered. */
uint32_t tiles_audio_engine_resting(void);
/* Notes that gave way to a new one. */
uint32_t tiles_audio_engine_cut_count(void);
/* Notes that started with fewer unison copies to fit the budget, since init. */
uint32_t tiles_audio_engine_thinned_count(void);

/* The master since boot, per channel: the mix's loudest sample before its
 * soft clip (1.0 = full scale), samples over 1.0 (squeezed by the clip,
 * ~1.6 dB down there already) and samples at its ceiling (flattened). */
typedef struct {
    float peak;
    uint32_t knee, clips;
    uint32_t rescues; /* blocks silenced for a bad number (NaN, runaway): 0 unless something is broken */
} tiles_audio_master_t;
tiles_audio_master_t tiles_audio_engine_master(void);

/* Each track's sound, in two steps: core 0 copies preset `slot` (presets.h)
 * into the track's free sound, then core 1 switches the track to it
 * (tiles_audio_engine_sound_use(), via usb_audio), the old sound's voices
 * ending in 5 ms. A sound whose wavetable bank isn't in RAM waits for it
 * (BUILDING: the track plays its old sound meanwhile, and
 * tiles_audio_engine_service() says when to switch), or, when the only
 * room is the old sound's own bank, switches at once and stays silent
 * until its bank is built (~0.3 s). fm_load() fills it with a DX7 voice
 * (unpacked, fm_voice.h) instead. set_patch() does it all at once: on the
 * computer, and before core 1 runs. */
typedef enum {
    TILES_SOUND_REFUSED = 0, /* an empty slot, or the last one still to be switched to */
    TILES_SOUND_READY,       /* switch to it now */
    TILES_SOUND_BUILDING,    /* its bank is being built: switch when service() says */
    TILES_SOUND_CURRENT,     /* the track plays it already (a waiting one is dropped) */
    TILES_SOUND_FULL,        /* its bank has no room: the other tracks' sounds hold every slot */
} tiles_sound_load_t;
tiles_sound_load_t tiles_audio_engine_sound_load(uint8_t track, uint8_t slot);
/* One of a set's tracks: where sound_load() would wait or be FULL it
 * switches now, silent until its banks are built, its old ones freed (the
 * set's other tracks switch too; a set fits the slots, test_sets.c). */
tiles_sound_load_t tiles_audio_engine_sound_load_set(uint8_t track, uint8_t slot);
bool tiles_audio_engine_fm_load(uint8_t track, const uint8_t voice[155], const char *name);
/* The track's sound as it is, but reading wavetable `bank` (a preset's
 * byte 14: wavetable.h), loaded the same way, for trying wavetables on: in
 * RAM only, until the track's sound changes. REFUSED for an FM, bowed or
 * tape sound or a number no wavetable has; CURRENT if it reads it already.
 * The track's slot reads TILES_AUDIO_PATCH_BANK after it (choosing the
 * slot again brings the stored sound back). */
tiles_sound_load_t tiles_audio_engine_sound_wavetable(uint8_t track, uint8_t bank);
/* The wavetable the track's sound reads (-1: none, an FM, bowed or tape sound). */
int tiles_audio_engine_track_wavetable(uint8_t track);
/* Core 0, every pass: builds the banks sounds want, a step at a time for
 * about `budget_us` (at least one step); a bit set for each track whose
 * waiting sound is now ready to switch to. */
uint8_t tiles_audio_engine_service(uint32_t budget_us);
/* The slots' banks ("classic,glass,-,+talk": - empty, + being built); the
 * last bank built: its time, and its longest single step. */
void tiles_audio_engine_wt_slots(char *out, uint32_t size);
uint32_t tiles_audio_engine_wt_build_ms(void);
uint32_t tiles_audio_engine_wt_step_us(void);
void tiles_audio_engine_sound_use(uint8_t track);
void tiles_audio_engine_set_patch(uint8_t track, uint8_t slot);
/* tiles_audio_engine_patch() for a track playing a sound no slot holds
 * (a DX7 bank voice, a wavetable tried on). */
#define TILES_AUDIO_PATCH_BANK 0xFFu
/* The track's preset slot. */
uint8_t tiles_audio_engine_patch(uint8_t track);
/* The track's sound's name (its preset's, or the bank voice's). */
const char *tiles_audio_engine_track_name(uint8_t track);

/* The tempo synced LFOs, the delay, the pump and the bubbles follow (120 until set). */
void tiles_audio_engine_set_tempo(float beats_per_minute);
/* The song reaches beat `beat` now: the bubbles' grid lines up with it
 * (between beats, and with the clock stopped, it runs at the tempo). Core 1. */
void tiles_audio_engine_beat(uint32_t beat);

/* The track live play goes to (the Deck's selected one, 0-3), the MPE
 * channels and the chord channel both; TILES_AUDIO_TRACKS: each its own
 * (2 and 3). Any core. */
void tiles_audio_engine_set_live_track(uint8_t track);
/* The track the physics modes and Bouncing notes play (3 until set): the one
 * they were last shown on, so they keep its sound in the background. Any
 * core. */
void tiles_audio_engine_set_world_track(uint8_t track);

/* Nothing has been heard for 50 ms, a reverb's tail included. Any core. */
bool tiles_audio_engine_faint(void);

typedef enum {
    TILES_CLICK_PLAY = 0,
    TILES_CLICK_RECORD,   /* tight */
    TILES_CLICK_COUNT_IN, /* soft: until the take begins */
    TILES_CLICK_COUNT,
} tiles_click_t;

/* The metronome: a short click after the effects, beat 1 (`accent`) higher
 * and louder, a sound of its own for playing, a take and the beats before
 * one. Core 1. */
void tiles_audio_engine_click(tiles_click_t kind, bool accent);

/* A track's level, 0-1 (the Deck's mixer: its level, mute and solo), track
 * 0-3 or TILES_AUDIO_TRACK_DRUMS; ramped over a block. Core 1. */
void tiles_audio_engine_set_level(uint8_t track, float level);

/* A track's Macro 2 (no control moves it yet), -1..1, back to 0 with each
 * new sound: a bowed sound's bow place (toward the bridge as it rises).
 * Set on core 1; read and asked about (macro_used: the track's sound has
 * one) from any core. */
void tiles_audio_engine_set_macro(uint8_t track, float value);
float tiles_audio_engine_macro(uint8_t track);
bool tiles_audio_engine_macro_used(uint8_t track);

/* The effects (fx.h). A track's own (TILES_FX_TRACK_*: its sound's until
 * changed, and again when the sound changes) or the shared ones'
 * (TILES_FX_BUS_*), by number so the settings link and the menus share
 * one list. */
enum {
    TILES_FX_TRACK_REVERB = 0,
    TILES_FX_TRACK_DELAY,
    TILES_FX_TRACK_CHORUS,
    TILES_FX_TRACK_DRIVE,
    TILES_FX_TRACK_DARK,
    TILES_FX_TRACK_CRUSH,
    TILES_FX_TRACK_PUMP,
    TILES_FX_TRACK_RESONATOR, /* the in-key resonators' send */
    TILES_FX_TRACK_PARAMS,
};
enum {
    TILES_FX_BUS_DECAY = 0,
    TILES_FX_BUS_DAMPING,
    TILES_FX_BUS_PREDELAY_MS,
    TILES_FX_BUS_MOD,
    TILES_FX_BUS_SIXTEENTHS,
    TILES_FX_BUS_FEEDBACK,
    TILES_FX_BUS_TONE,
    TILES_FX_BUS_TO_REVERB,
    TILES_FX_BUS_CHORUS_RATE,
    TILES_FX_BUS_CHORUS_DEPTH,
    TILES_FX_BUS_PUMP_RELEASE,
    TILES_FX_BUS_RESONATOR_DECAY,
    TILES_FX_BUS_PARAMS,
};
#define TILES_FX_TARGETS (TILES_AUDIO_TRACKS + 1u) /* the tracks, then the drums (TILES_AUDIO_TRACK_DRUMS) */
#define TILES_FX_TARGET_BUS TILES_FX_TARGETS       /* the target for the shared ones */
void tiles_audio_engine_set_fx(uint8_t target, uint8_t param, float value);
float tiles_audio_engine_fx(uint8_t target, uint8_t param);

/* A track's sound to keep over a power-off: its slot + 1 (0: the track's
 * first sound), then its effects, each 0 for the sound's own, else 1 + its
 * amount in 200ths. False, `out` untouched: no sound started, or one no
 * slot holds. */
#define TILES_AUDIO_KEPT_BYTES (1u + TILES_FX_TRACK_PARAMS)
bool tiles_audio_engine_kept(uint8_t track, uint8_t out[TILES_AUDIO_KEPT_BYTES]);
/* The tracks' kept sounds in a row, for tiles_audio_engine_init() to start
 * with (read only there; NULL: their first sounds). */
void tiles_audio_engine_start_with(const uint8_t *kept);

/* A drum's own reverb, delay, chorus, drive or crush (TILES_FX_TRACK_*), in
 * the kit's place: 0 the kit's, else 1 + its amount in 200ths. With any of
 * its own a drum leaves the kit's effects for a path of its own; the rest
 * still follow the kit's. Core 0. */
#define TILES_DRUM_FX_COUNT 5u
#define TILES_DRUM_FX_KIT 0u
#define TILES_DRUM_FX_FULL 201u
extern const uint8_t g_tiles_drum_fx[TILES_DRUM_FX_COUNT]; /* which, in the order kept */
void tiles_audio_engine_set_drum_fx(uint8_t drum, uint8_t which, uint8_t amount);
uint8_t tiles_audio_engine_drum_fx(uint8_t drum, uint8_t which);

/* The effects' cycles per sample, followed live (0 before any). */
uint32_t tiles_audio_engine_fx_cost(void);

/* A test: cycles per sample of one voice of preset `slot` held alone for
 * `frames` (a granular one after 0.5 s untimed, its cloud full), away from
 * the playing voices; `cycles` reads a cycle counter. 0 if its wavetable
 * bank has no room. bench_ready() builds that bank first (up to ~0.15 s,
 * so outside a timed or interrupt-free stretch); false if it can't. The
 * sound and its voice live in `area`, the caller's (bench_bytes() of it,
 * 8-byte aligned: SYNTH BENCH borrows the effects' memory). */
uint32_t tiles_audio_engine_bench_bytes(void);
bool tiles_audio_engine_bench_ready(uint8_t slot, void *area);
uint32_t tiles_audio_engine_bench(uint8_t slot, uint32_t frames, uint32_t (*cycles)(void), void *area);
