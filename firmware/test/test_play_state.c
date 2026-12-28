/*
 * services/play_state.c -- mode, scale, key and octave survive a power
 * cycle: saved after a quiet gap with the pads idle, never erasing while
 * the clock runs, restored into the real note map on a fresh boot and left
 * alone on a crash recovery. The drum kit (services/drum_kit.c) is saved
 * with them, within its limits, and each track's sound. Run with test/run.sh.
 */

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "drum_kit.h"
#include "drum_synth.h"
#include "log_store.h"
#include "note_map.h"
#include "play_state.h"
#include "sampler.h"
#include "usb_audio.h"
#include "deck.h"
#include "deck_core.h"
#include "midi_clock.h"

/* The engines' side, as drum_kit.c sees it. */
static uint8_t g_instrument;
static float g_shape[2][TILES_DRUM_KIT_DRUMS][2]; /* sampler, drum machine: pitch, decay */
void tiles_usb_audio_set_drum_instrument(uint8_t instrument) {
    g_instrument = instrument < TILES_DRUMS_COUNT ? instrument : TILES_DRUMS_SAMPLER;
}
uint8_t tiles_usb_audio_drum_instrument(void) { return g_instrument; }
void tiles_sampler_shape(uint8_t slot, float pitch, float decay) {
    g_shape[0][slot][0] = pitch;
    g_shape[0][slot][1] = decay;
}
void tiles_drum_synth_shape(uint8_t model, float pitch, float decay) {
    g_shape[1][model][0] = pitch;
    g_shape[1][model][1] = decay;
}
static uint8_t g_source[TILES_DRUM_KIT_DRUMS], g_drum_fx[TILES_DRUM_KIT_DRUMS][TILES_DRUM_FX_COUNT];
static float g_kit_fx[TILES_FX_TRACK_PARAMS];
void tiles_usb_audio_set_drum_source(uint8_t drum, uint8_t instrument) { g_source[drum] = instrument; }
const uint8_t g_tiles_drum_fx[TILES_DRUM_FX_COUNT] = {TILES_FX_TRACK_REVERB, TILES_FX_TRACK_DELAY, TILES_FX_TRACK_CHORUS,
                                                      TILES_FX_TRACK_DRIVE, TILES_FX_TRACK_CRUSH};
void tiles_audio_engine_set_drum_fx(uint8_t drum, uint8_t which, uint8_t amount) { g_drum_fx[drum][which] = amount; }
uint8_t tiles_audio_engine_drum_fx(uint8_t drum, uint8_t which) { return g_drum_fx[drum][which]; }
void tiles_audio_engine_set_fx(uint8_t target, uint8_t param, float v) { g_kit_fx[param] = target == TILES_AUDIO_TRACK_DRUMS ? v : g_kit_fx[param]; }
float tiles_audio_engine_fx(uint8_t target, uint8_t param) { return target == TILES_AUDIO_TRACK_DRUMS ? g_kit_fx[param] : 0.0f; }
/* The tracks' sounds, as the engine reports them; off: no sound to keep. */
static uint8_t g_kept[TILES_AUDIO_TRACKS][TILES_AUDIO_KEPT_BYTES];
static bool g_kept_off[TILES_AUDIO_TRACKS];
bool tiles_audio_engine_kept(uint8_t track, uint8_t out[TILES_AUDIO_KEPT_BYTES]) {
    if (!g_kept_off[track]) memcpy(out, g_kept[track], TILES_AUDIO_KEPT_BYTES);
    return !g_kept_off[track];
}
/* The Deck's mix and the clock. */
static uint8_t g_level[TILES_DECK_TRACKS] = {100u, 100u, 100u, 100u, 100u};
static float g_bpm = 120.0f;
uint8_t tiles_deck_mode_level(uint8_t track) { return g_level[track]; }
void tiles_deck_mode_set_level(uint8_t track, uint8_t percent) { g_level[track] = percent; }
float tiles_midi_clock_own_bpm(void) { return g_bpm; }
void tiles_midi_clock_begin_with_bpm(float bpm) { g_bpm = bpm >= 20.0f && bpm <= 300.0f ? bpm : g_bpm; }
static void fresh_mix(void) { /* as at power-up */
    memset(g_level, 100, sizeof(g_level));
    g_bpm = 120.0f;
}
static bool near(float a, float b) { return fabsf(a - b) < 1e-4f; }

static uint8_t g_mem[TILES_KV_NUM_SLOTS][TILES_KV_SECTOR_SIZE];
static int g_erases, g_programs;

static bool sim_read(uint8_t s, uint32_t o, uint8_t *b, uint32_t l) { memcpy(b, &g_mem[s][o], l); return true; }
static bool sim_erase(uint8_t s) { memset(g_mem[s], 0xFF, TILES_KV_SECTOR_SIZE); g_erases++; return true; }
static bool sim_program(uint8_t s, uint32_t o, const uint8_t *b, uint32_t l) {
    for (uint32_t i = 0; i < l; i++) { assert(g_mem[s][o + i] == 0xFF); g_mem[s][o + i] = b[i]; }
    g_programs++;
    return true;
}
static const tiles_kv_ops_t OPS = {sim_read, sim_erase, sim_program};

/* A power cycle: RAM back to defaults, then boot. */
static void power_cycle(void) {
    static const uint8_t blank_kit[TILES_DRUM_KIT_BYTES];
    tiles_drum_kit_load_bytes(blank_kit);
    tiles_drum_kit_select(0);
    memset(g_shape, 0, sizeof(g_shape));
    tiles_note_map_init(false);
    tiles_play_state_init(&OPS, false);
}

int main(void) {
    uint8_t mode = 0;
    uint32_t t = 0;

    /* 1. blank flash: defaults, no saved mode; the defaults are saved once */
    memset(g_mem, 0xFF, sizeof(g_mem));
    power_cycle();
    assert(!tiles_play_state_boot_mode(&mode));
    assert(tiles_note_map_get_scale() == TILES_SCALE_CHROMATIC);
    tiles_play_state_service(t = 400, 0, false, true);
    tiles_play_state_service(t = 2500, 0, false, true);
    assert(g_programs == 1 && tiles_play_state_get_info().have_saved);
    tiles_play_state_service(t = 2600, 0, false, true);
    assert(g_programs == 1);                                      /* nothing new */

    /* 2. a change waits for a quiet gap and idle pads */
    tiles_note_map_set_scale(TILES_SCALE_DORIAN);
    tiles_note_map_set_octave_shift(-2);
    tiles_note_map_set_key_offset(5);
    tiles_play_state_service(t = 3000, 6, false, true);           /* changed now */
    tiles_play_state_service(t = 4500, 6, false, true);
    assert(g_programs == 1 && tiles_play_state_get_info().pending);
    tiles_play_state_service(t = 5100, 6, false, false);          /* a pad is touched */
    assert(g_programs == 1);
    tiles_play_state_service(t = 5200, 6, false, true);
    assert(g_programs == 2 && !tiles_play_state_get_info().pending);
    tiles_play_state_info_t info = tiles_play_state_get_info();
    assert(info.mode == 6 && info.scale == TILES_SCALE_DORIAN && info.octave == -2 && info.key == 5);

    /* 3. power cycle: all four come back */
    power_cycle();
    assert(tiles_play_state_boot_mode(&mode) && mode == 6);
    assert(tiles_note_map_get_scale() == TILES_SCALE_DORIAN);
    assert(tiles_note_map_get_octave_shift() == -2 && tiles_note_map_get_key_offset() == 5);

    /* 4. crash recovery: RAM wins, the saved mode isn't offered */
    tiles_note_map_set_scale(TILES_SCALE_EGYPTIAN);
    tiles_play_state_init(&OPS, true);
    assert(!tiles_play_state_boot_mode(&mode));
    assert(tiles_note_map_get_scale() == TILES_SCALE_EGYPTIAN);
    assert(tiles_play_state_get_info().have_saved);

    /* 5. many changes while the clock runs: appends only, never an erase;
     * the one that needs an erase waits for the clock to stop */
    power_cycle();
    g_erases = 0;
    int saves_before = (int)tiles_play_state_get_info().saves, waited = 0;
    for (int i = 0; i < 40; i++) {
        tiles_note_map_set_key_offset((int8_t)(i % 12));
        tiles_note_map_set_octave_shift((int8_t)(i % 3));
        t += 100; tiles_play_state_service(t, 0, true, true);
        t += 2100; tiles_play_state_service(t, 0, true, true);
        if (tiles_play_state_get_info().pending) waited++;
    }
    assert(g_erases == 0 && waited > 0);
    int saves_running = (int)tiles_play_state_get_info().saves - saves_before;
    assert(saves_running > 0 && saves_running < 40);
    tiles_play_state_service(t += 100, 0, false, true);           /* clock stops: saved, with an erase */
    assert(!tiles_play_state_get_info().pending && g_erases == 1);
    power_cycle();
    assert(tiles_note_map_get_key_offset() == 39 % 12 && tiles_note_map_get_octave_shift() == 39 % 3);

    /* 6. idle with the clock stopped: the spare sector is erased ahead */
    g_erases = 0;
    for (int i = 0; i < 20; i++) {
        tiles_note_map_set_key_offset((int8_t)(i % 12));
        t += 100; tiles_play_state_service(t, 0, false, true);
        t += 2100; tiles_play_state_service(t, 0, false, true);
        t += 100; tiles_play_state_service(t, 0, false, true);    /* nothing due: prepare may erase */
    }
    assert(g_erases >= 1);
    power_cycle();
    assert(tiles_note_map_get_key_offset() == 19 % 12);

    /* 7. a record from a newer format is ignored, not misread */
    memset(g_mem, 0xFF, sizeof(g_mem));
    tiles_log_t log;
    tiles_log_init(&log, &OPS);
    const uint8_t future[4] = {3, TILES_SCALE_DORIAN, 1, 2};
    assert(tiles_log_append(&log, future, 4, 3, false) == TILES_LOG_OK);
    power_cycle();
    assert(!tiles_play_state_boot_mode(&mode) && tiles_note_map_get_scale() == TILES_SCALE_CHROMATIC);

    /* 8. the drum kit: limits, saved with the rest, back after a power cycle */
    memset(g_mem, 0xFF, sizeof(g_mem));
    power_cycle();
    tiles_drum_kit_select(3);
    tiles_drum_kit_turn_tune(5);
    tiles_drum_kit_turn_decay(4);                                 /* the sampler's top is as recorded */
    assert(tiles_drum_kit_tune(TILES_DRUMS_SAMPLER, 3) == 5 && tiles_drum_kit_decay(TILES_DRUMS_SAMPLER, 3) == 0);
    tiles_drum_kit_turn_decay(-3);
    assert(tiles_drum_kit_decay(TILES_DRUMS_SAMPLER, 3) == -3);
    assert(near(g_shape[0][3][0], exp2f(5.0f / 12.0f)) && near(g_shape[0][3][1], exp2f(-0.5f)));
    tiles_drum_kit_use(TILES_DRUMS_MACHINE);
    tiles_drum_kit_select(9);                                     /* no such drum: 3 stays */
    tiles_drum_kit_turn_tune(-40);
    tiles_drum_kit_turn_decay(40);
    assert(tiles_drum_kit_tune(TILES_DRUMS_MACHINE, 3) == -12 && tiles_drum_kit_decay(TILES_DRUMS_MACHINE, 3) == 12);
    assert(near(g_shape[1][3][0], 0.5f) && near(g_shape[1][3][1], 4.0f));
    assert(tiles_drum_kit_tune(TILES_DRUMS_SAMPLER, 3) == 5);     /* each instrument its own */
    tiles_play_state_service(t += 100, 0, true, true);
    tiles_play_state_service(t += 2100, 0, true, true);
    assert(!tiles_play_state_get_info().pending);
    power_cycle();
    assert(g_instrument == TILES_DRUMS_MACHINE);
    assert(tiles_drum_kit_tune(TILES_DRUMS_SAMPLER, 3) == 5 && tiles_drum_kit_decay(TILES_DRUMS_SAMPLER, 3) == -3);
    assert(tiles_drum_kit_tune(TILES_DRUMS_MACHINE, 3) == -12 && tiles_drum_kit_decay(TILES_DRUMS_MACHINE, 3) == 12);
    assert(near(g_shape[1][3][0], 0.5f) && near(g_shape[0][0][0], 1.0f));  /* every drum sent */
    tiles_drum_kit_load_bytes((const uint8_t[TILES_DRUM_KIT_BYTES]){1u}); /* the old default, saved unpicked */
    assert(g_instrument == TILES_DRUMS_SAMPLER);
    tiles_note_map_set_scale(TILES_SCALE_DORIAN);                 /* after a crash too: RAM doesn't keep it */
    tiles_drum_kit_load_bytes((const uint8_t[TILES_DRUM_KIT_BYTES]){0});
    tiles_play_state_init(&OPS, true);
    assert(tiles_drum_kit_decay(TILES_DRUMS_MACHINE, 3) == 12 && tiles_note_map_get_scale() == TILES_SCALE_DORIAN);

    /* the later kits: a tune each, no decay; the drum machine gets the picked kit's */
    const uint8_t last = TILES_DRUMS_MIX - 1u;
    tiles_drum_kit_use(last);
    assert(near(g_shape[1][3][0], 1.0f) && near(g_shape[1][3][1], 1.0f));
    tiles_drum_kit_select(7);
    tiles_drum_kit_turn_tune(-6);
    tiles_drum_kit_turn_decay(5);
    assert(tiles_drum_kit_tune(last, 7) == -6 && tiles_drum_kit_decay(last, 7) == 0);
    tiles_play_state_service(t += 100, 0, true, true);
    tiles_play_state_service(t += 2100, 0, true, true);
    power_cycle();
    assert(g_instrument == last && tiles_drum_kit_tune(last, 7) == -6 && near(g_shape[1][7][0], exp2f(-0.5f)));
    assert(tiles_drum_kit_tune(TILES_DRUMS_MACHINE, 3) == -12 && near(g_shape[1][3][0], 1.0f));
    tiles_drum_kit_use(TILES_DRUMS_MACHINE);
    assert(near(g_shape[1][3][0], 0.5f) && near(g_shape[1][3][1], 4.0f));
    tiles_drum_kit_use(TILES_DRUMS_COUNT);                        /* no such kit */
    assert(g_instrument == TILES_DRUMS_MACHINE);

    /* the mix: each drum from any kit, its tune along; the kit it came from as it was */
    tiles_drum_kit_use(TILES_DRUMS_MIX);
    for (uint8_t d = 0; d < TILES_DRUM_KIT_DRUMS; d++) {
        assert(tiles_drum_kit_mix(d) < TILES_DRUMS_MIX && g_source[d] == tiles_drum_kit_mix(d));
    }
    const uint8_t first = tiles_drum_kit_mix(0);
    tiles_drum_kit_set_mix(3, TILES_DRUMS_SAMPLER);
    tiles_drum_kit_set_mix(7, last);
    tiles_drum_kit_set_mix(6, TILES_DRUMS_MIX);                   /* not a kit */
    assert(g_source[3] == TILES_DRUMS_SAMPLER && near(g_shape[0][3][0], exp2f(5.0f / 12.0f)));
    assert(g_source[7] == last && near(g_shape[1][7][0], exp2f(-0.5f)) && tiles_drum_kit_mix(6) != TILES_DRUMS_MIX);
    tiles_drum_kit_select(7);
    tiles_drum_kit_turn_tune(1);
    assert(tiles_drum_kit_tune(TILES_DRUMS_MIX, 7) == -5 && tiles_drum_kit_tune(last, 7) == -6);
    /* a drum's step velocity, its own effects and the whole kit's, kept with it */
    assert(tiles_drum_kit_step_velocity(2) == TILES_DRUM_KIT_STEP_VELOCITY);
    tiles_drum_kit_set_step_velocity(2, 121u);
    tiles_audio_engine_set_drum_fx(1, 0, TILES_DRUM_FX_FULL);
    tiles_audio_engine_set_drum_fx(4, 3, 1u);
    tiles_audio_engine_set_fx(TILES_AUDIO_TRACK_DRUMS, TILES_FX_TRACK_DRIVE, 0.5f);
    tiles_play_state_service(t += 100, 0, true, true);
    tiles_play_state_service(t += 2100, 0, true, true);
    power_cycle();
    assert(g_instrument == TILES_DRUMS_MIX && g_source[0] == first && g_source[3] == TILES_DRUMS_SAMPLER && g_source[7] == last);
    assert(near(g_shape[1][7][0], exp2f(-5.0f / 12.0f)));
    assert(tiles_drum_kit_step_velocity(2) == 121u && tiles_drum_kit_step_velocity(3) == TILES_DRUM_KIT_STEP_VELOCITY);
    assert(g_drum_fx[1][0] == TILES_DRUM_FX_FULL && g_drum_fx[4][3] == 1u && g_drum_fx[1][1] == TILES_DRUM_FX_KIT);
    assert(near(g_kit_fx[TILES_FX_TRACK_DRIVE], 0.5f) && g_kit_fx[TILES_FX_TRACK_REVERB] == 0.0f);

    /* a version 3 record that ends sooner: the rest as new */
    uint8_t v3[4 + TILES_DRUM_KIT_V2_BYTES + 40] = {5, TILES_SCALE_DORIAN, 1, 7, 4};
    v3[4 + TILES_DRUM_KIT_V2_BYTES + 8] = 3;                      /* the kit after it, drum 1, tune */
    memset(g_mem, 0xFF, sizeof(g_mem));
    tiles_log_init(&log, &OPS);
    assert(tiles_log_append(&log, v3, sizeof(v3), 3, false) == TILES_LOG_OK);
    power_cycle();
    assert(g_instrument == 3u && g_source[5] == 3u && tiles_drum_kit_tune(3, 0) == 3 && tiles_drum_kit_mix(0) == first);
    assert(tiles_drum_kit_step_velocity(2) == TILES_DRUM_KIT_STEP_VELOCITY && g_drum_fx[1][0] == TILES_DRUM_FX_KIT);

    /* a version 2 record (two kits) still loads, the later kits as made */
    memset(g_mem, 0xFF, sizeof(g_mem));
    tiles_log_init(&log, &OPS);
    uint8_t v2[4 + TILES_DRUM_KIT_V2_BYTES] = {5, TILES_SCALE_DORIAN, 1, 7, 2};
    v2[4 + 1 + 2 * (TILES_DRUM_KIT_DRUMS + 3)] = 4;               /* the drum machine's drum 3, tune */
    assert(tiles_log_append(&log, v2, sizeof(v2), 2, false) == TILES_LOG_OK);
    power_cycle();
    assert(g_instrument == TILES_DRUMS_MACHINE && tiles_drum_kit_tune(TILES_DRUMS_MACHINE, 3) == 4);
    assert(tiles_drum_kit_tune(last, 7) == 0 && tiles_note_map_get_scale() == TILES_SCALE_DORIAN);

    /* 9. a version 1 record still loads; the kit stays as it is */
    tiles_drum_kit_load_bytes((const uint8_t[TILES_DRUM_KIT_BYTES]){0});
    memset(g_mem, 0xFF, sizeof(g_mem));
    tiles_log_init(&log, &OPS);
    const uint8_t v1[4] = {5, TILES_SCALE_DORIAN, 1, 7};
    assert(tiles_log_append(&log, v1, 4, 1, false) == TILES_LOG_OK);
    power_cycle();
    assert(tiles_play_state_boot_mode(&mode) && mode == 5 && tiles_note_map_get_key_offset() == 7);
    assert(g_instrument == TILES_DRUMS_SAMPLER && tiles_drum_kit_tune(TILES_DRUMS_MACHINE, 3) == 0);
    g_programs = 0;
    tiles_play_state_service(t += 100, 5, false, true);
    tiles_play_state_service(t += 2100, 5, false, true);
    assert(g_programs == 1 && !tiles_play_state_get_info().pending); /* once, with what it lacked */
    tiles_play_state_service(t += 2500, 5, false, true);
    assert(g_programs == 1);

    /* a new unit (nothing saved) keeps the instrument it starts on, then saves it */
    memset(g_mem, 0xFF, sizeof(g_mem));
    tiles_usb_audio_set_drum_instrument(TILES_DRUMS_MACHINE);
    tiles_play_state_init(&OPS, false);
    assert(g_instrument == TILES_DRUMS_MACHINE);
    tiles_play_state_service(t += 100, 0, false, true);
    tiles_play_state_service(t += 2100, 0, false, true);
    power_cycle();
    assert(g_instrument == TILES_DRUMS_MACHINE);

    /* 9. each track's sound and effects, read before the sound starts */
    memset(g_mem, 0xFF, sizeof(g_mem));
    assert(tiles_play_state_sounds(&OPS) == NULL && tiles_play_state_sounds(NULL) == NULL);
    power_cycle();
    for (uint8_t s = 0; s < TILES_AUDIO_TRACKS; s++) {
        for (uint8_t k = 0; k < TILES_AUDIO_KEPT_BYTES; k++) g_kept[s][k] = (uint8_t)(10u * s + k + 1u);
    }
    tiles_play_state_service(t += 100, 0, false, true);
    tiles_play_state_service(t += 2100, 0, false, true);
    const uint8_t *sounds = tiles_play_state_sounds(&OPS);
    assert(sounds != NULL && memcmp(sounds, g_kept, sizeof(g_kept)) == 0);
    power_cycle();
    g_programs = 0;
    tiles_play_state_service(t += 100, 0, false, true);
    tiles_play_state_service(t += 2100, 0, false, true);
    assert(g_programs == 0);                                      /* back as saved: nothing new */
    /* controller mode has no sound: a mode saved there keeps the sounds */
    memset(g_kept_off, 1, sizeof(g_kept_off));
    power_cycle();
    tiles_note_map_set_scale(TILES_SCALE_DORIAN);
    tiles_play_state_service(t += 100, 6, false, true);
    tiles_play_state_service(t += 2100, 6, false, true);
    assert(tiles_play_state_get_info().mode == 6);
    sounds = tiles_play_state_sounds(&OPS);
    assert(sounds != NULL && memcmp(sounds, g_kept, sizeof(g_kept)) == 0);
    /* one track on a sound no slot holds: its last one stays, the others are saved */
    memset(g_kept_off, 0, sizeof(g_kept_off));
    power_cycle();
    g_kept_off[1] = true;
    g_kept[3][0] = 77u;
    tiles_play_state_service(t += 100, 6, false, true);
    tiles_play_state_service(t += 2100, 6, false, true);
    sounds = tiles_play_state_sounds(&OPS);
    assert(sounds != NULL && memcmp(sounds, g_kept, sizeof(g_kept)) == 0 && sounds[3u * TILES_AUDIO_KEPT_BYTES] == 77u);
    g_kept_off[1] = false;
    /* a record from before the sounds: the rest loads, the tracks start on their first sounds */
    memset(g_mem, 0xFF, sizeof(g_mem));
    tiles_log_init(&log, &OPS);
    uint8_t before[4u + TILES_DRUM_KIT_BYTES] = {6, TILES_SCALE_DORIAN, 1, 2};
    assert(tiles_log_append(&log, before, sizeof(before), 3, false) == TILES_LOG_OK);
    sounds = tiles_play_state_sounds(&OPS);
    for (uint32_t k = 0; k < sizeof(g_kept); k++) assert(sounds != NULL && sounds[k] == 0u);
    power_cycle();
    assert(tiles_play_state_boot_mode(&mode) && mode == 6 && tiles_note_map_get_scale() == TILES_SCALE_DORIAN);

    /* the volumes and the tempo: that record has none, so they stay as they are */
    fresh_mix();
    tiles_play_state_start_mix();
    assert(g_level[0] == 100u && g_level[4] == 100u && g_bpm == 120.0f);
    static const uint8_t MIX[TILES_DECK_TRACKS] = {25u, 75u, 0u, 100u, 50u};
    memcpy(g_level, MIX, sizeof(MIX));
    g_bpm = 128.3f;
    tiles_play_state_service(t += 100, 6, false, true);
    tiles_play_state_service(t += 2100, 6, false, true);
    fresh_mix();
    power_cycle();
    tiles_play_state_start_mix();
    assert(memcmp(g_level, MIX, sizeof(MIX)) == 0 && fabsf(g_bpm - 128.3f) < 0.01f);
    g_programs = 0;
    tiles_play_state_service(t += 100, 6, false, true);
    tiles_play_state_service(t += 2100, 6, false, true);
    assert(g_programs == 0);                                      /* back as saved: nothing new */
    g_bpm = 5000.0f;                                              /* tapped far too fast */
    tiles_play_state_service(t += 100, 6, false, true);
    tiles_play_state_service(t += 2100, 6, false, true);
    fresh_mix();
    tiles_play_state_init(&OPS, true);                            /* a crash: nothing else holds them */
    tiles_play_state_start_mix();
    assert(g_level[0] == 25u && fabsf(g_bpm - 300.0f) < 0.01f);
    fresh_mix();

    /* 10. no storage: nothing restored or saved */
    tiles_note_map_init(false);
    tiles_play_state_init(NULL, false);
    g_programs = 0;
    tiles_note_map_set_scale(TILES_SCALE_DORIAN);
    tiles_play_state_service(t += 5000, 0, false, true);
    assert(g_programs == 0 && !tiles_play_state_get_info().storage);

    printf("play_state: all tests pass\n");
    return 0;
}
