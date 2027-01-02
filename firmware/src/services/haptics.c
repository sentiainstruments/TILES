#include "haptics.h"

#include "board_pins.h"
#include "buttons.h"
#include "feel_core.h"
#include "pad_config.h"
#include "power.h"

#include "audio_engine.h"
#include "pca9685.h"
#include "usb_audio.h"

#include "pico/time.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

/* Whole KICK phase, overdrive included: a jolt, not a buzz. Raised from
 * 30 ms when the kick felt too soft. Unmeasured. */
#define KICK_DURATION_MS 45u

/* Overdrive: full duty at the start of every kick, to beat static friction
 * so soft strikes start fast too. */
#define KICK_OVERDRIVE_MS 10u

/* The hard-zero "brake" after KICK (see haptics.h). */
#define KICK_GAP_MS 8u

/* Even the weakest strike gives a strong, felt kick (raised from 0.35,
 * which felt too soft); velocity still has room above it. */
#define MIN_KICK_DUTY 0.65f
#define MAX_KICK_DUTY 1.0f

/* Below the kick peak: sustain can run for seconds, where inrush and heat
 * matter more. Conservative, unmeasured. */
#define MAX_SUSTAIN_DUTY 0.6f

/* Sustain after the kick (velocity + pressure mix; see
 * sustain_target_duty()). Set to 0 for a single click per strike. */
#define TILES_HAPTICS_SUSTAIN_ENABLED 1

/* Sustain mix of velocity vs. pressure (both pre-scaled). Starting guess. */
#define SUSTAIN_VELOCITY_WEIGHT 0.3f

/* Slew on the applied sustain duty, every scan: fast attack (full swing
 * ~30 ms, so pressing harder is felt at once), slow release (~200 ms, so
 * easing off eases the motor). First guesses. */
#define SUSTAIN_ATTACK_PER_MS 0.020f
#define SUSTAIN_RELEASE_PER_MS 0.003f

/* Minimum spacing between kick starts (handoff: >= 15 ms) against
 * simultaneous inrush; only a near-simultaneous second kick waits. */
#define KICK_STAGGER_MIN_GAP_MS 15u
/* No kick waits longer: unbounded, a busy sequencer or physics mode queued
 * a strike past the tap that made it, which then never buzzed. */
#define KICK_STAGGER_MAX_WAIT_MS 30u
/* And past its place in the stagger, for a motor to be free. */
#define KICK_CROWDED_MS 30u

/* TOUCH_PULSE (see haptics.h): a finger's click has twice the drive of a
 * tick (duty x time). */
#define TICK_DURATION_MS 25u
#define TICK_DUTY 0.6f
#define TOUCH_PULSE_DURATION_MS 30u
#define TOUCH_PULSE_DUTY 1.0f

/* A pad following a sound: writes to the motors take 0.14 ms each on a bus
 * the loop waits for, so small changes go out one a pass. */
#define FOLLOW_WRITE_STEP 0.02f
#define FOLLOW_WRITE_NOW 0.2f
#define FOLLOW_SHARE_STEP 0.06f
/* A motor still for this long draws its full start-up current again: it
 * waits for a kick's place in the stagger. */
#define COLD_MS 80u
#define TURNING_DRIVE 0.2f
/* A beat on the pads (tiles_haptics_beat()): the motors start BEAT_APART_MS
 * apart (two at a time on the adapter), so that the middle of them is up to
 * speed on the beat. */
#define BEAT_MS 40u
#define BEAT_ACCENT_MS 75u
#define BEAT_APART_MS KICK_STAGGER_MIN_GAP_MS
#define BEAT_SPIN_MS 20u
#define BEAT_PADS_MAX 8u

typedef enum {
    HAPTIC_PHASE_IDLE = 0,
    HAPTIC_PHASE_PENDING, /* queued, waiting for its staggered start */
    HAPTIC_PHASE_TOUCH_PULSE,
    HAPTIC_PHASE_KICK,
    HAPTIC_PHASE_GAP,
    HAPTIC_PHASE_SUSTAIN,
} haptic_phase_t;

typedef struct {
    haptic_phase_t phase;
    uint32_t phase_start_ms; /* while PENDING: the scheduled start time */
    uint8_t kick_velocity_0_127; /* this kick's velocity (post-overdrive duty, and the sustain mix) */
    bool kick_overdrive_active;
    uint8_t sustain_target_aftertouch_0_127; /* latest pressure (key travel) */
    float sustain_current_duty;    /* applied (slewed) sustain duty */
    uint32_t sustain_last_update_ms; /* for time-based slew steps */
    bool one_shot;      /* a click: idle after its kick, no sustain */
    bool tick;          /* its pulse is a tick, not a finger's click */
    /* Small: 24 of them, in RAM the sound needs. */
    uint8_t follows;    /* FOLLOWS_* */
    uint8_t screen;     /* the one it was struck on (tiles_haptics_set_screen()) */
    uint8_t channel, note; /* the note, or the drum's number in `note` */
    bool falls;         /* its drum's tail: tiles_haptics_drum_replayed() */
    uint8_t knock_ms;   /* the kick's length, 0 none */
    uint8_t spin_ms;    /* its overdrive's */
    uint8_t knock_drive; /* past its overdrive, 255ths */
    uint8_t feel[3];    /* tiles_feel_t, 200ths */
    uint16_t level;     /* its drive, FULL_DRIVE the most; a beat plays over it */
    uint16_t wants;     /* a held note's, before share_power() */
    uint16_t turned_ms; /* when it last turned */
    tiles_feel_state_t follow;
} haptic_pad_state_t;
#define FULL_DRIVE 4095.0f
enum { FOLLOWS_HAND = 0, FOLLOWS_NOTE, FOLLOWS_DRUM };

static haptic_pad_state_t s_pads[TILES_NUM_PADS];

/* What the pads show. A strike takes it at the next scan, once the pass's
 * own screen change is in. */
#define SCREEN_NEXT 0xFFu
static uint8_t s_screen;

void tiles_haptics_set_screen(uint8_t screen) {
    s_screen = screen;
}

/* The beat being felt: its pads, when each starts, for how long. */
static struct {
    uint8_t count, pads[BEAT_PADS_MAX];
    uint32_t at[BEAT_PADS_MAX], ms;
    uint32_t on; /* a bit for each pad driven by it now */
    uint32_t spins; /* and for each still at full power, to get up to speed */
} s_beat;

static tiles_haptics_pad_stats_t s_stats[TILES_NUM_PADS];

tiles_haptics_pad_stats_t tiles_haptics_pad_stats(uint8_t logical_pad) {
    tiles_haptics_pad_stats_t st = {0};
    if (logical_pad >= 1u && logical_pad <= TILES_NUM_PADS) {
        st = s_stats[logical_pad - 1u];
        st.phase = (uint8_t)s_pads[logical_pad - 1u].phase;
    }
    return st;
}

float tiles_haptics_drive(uint8_t logical_pad) {
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS) {
        return 0.0f;
    }
    return ((s_beat.on >> (logical_pad - 1u)) & 1u) != 0u ? 1.0f : (float)s_pads[logical_pad - 1u].level / FULL_DRIVE;
}

void tiles_haptics_reset_stats(void) {
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        s_stats[i] = (tiles_haptics_pad_stats_t){0};
    }
}

/* Earliest start for the next kick. Chains PENDING kicks
 * KICK_STAGGER_MIN_GAP_MS apart. Global: staggering is about total inrush. */
static uint32_t s_next_kick_slot_ms;

/* Global intensity, applied in write_motor(); 0 = off. Not saved:
 * boots at 1.0. */
static float s_haptic_intensity = 1.0f;
#define HAPTIC_INTENSITY_MIN 0.0f
#define HAPTIC_INTENSITY_MAX 1.0f

void tiles_haptics_set_intensity(float level_0_to_1) {
    if (level_0_to_1 < HAPTIC_INTENSITY_MIN) {
        level_0_to_1 = HAPTIC_INTENSITY_MIN;
    }
    if (level_0_to_1 > HAPTIC_INTENSITY_MAX) {
        level_0_to_1 = HAPTIC_INTENSITY_MAX;
    }
    s_haptic_intensity = level_0_to_1;
}

float tiles_haptics_get_intensity(void) {
    return s_haptic_intensity;
}

/* Deep sleep's hard off, separate from intensity; checked at every entry
 * point so a decaying sustain stops at once. */
static bool s_haptic_sleep_silenced;

static bool haptics_should_be_silent(void) {
    return s_haptic_sleep_silenced;
}

bool tiles_haptics_is_silenced(void) {
    return s_haptic_sleep_silenced;
}

/* Drives one motor at level_0_to_1 as given (write_motor() applies the
 * haptic strength first), honoring active_level: motor channels are active
 * high (pin high = NMOS on). */
static void set_motor_level_raw(const tiles_pad_config_t *cfg, float level_0_to_1) {
    tiles_pca9685_t *pca = tiles_buttons_pca9685_for_addr(cfg->haptic.pca9685_i2c_addr);
    if (pca == NULL) {
        return;
    }
    if (level_0_to_1 < 0.0f) {
        level_0_to_1 = 0.0f;
    }
    if (level_0_to_1 > 1.0f) {
        level_0_to_1 = 1.0f;
    }

    bool active_high = (cfg->haptic.active_level == TILES_ACTIVE_HIGH);
    uint8_t channel = cfg->haptic.channel;

    if (level_0_to_1 <= 0.0f) {
        tiles_pca9685_set_channel_full(pca, channel, !active_high);
        return;
    }
    if (level_0_to_1 >= 1.0f) {
        tiles_pca9685_set_channel_full(pca, channel, active_high);
        return;
    }

    float on_fraction = active_high ? level_0_to_1 : (1.0f - level_0_to_1);
    uint16_t off_count = (uint16_t)(on_fraction * 4095.0f);
    if (off_count < 1u) {
        off_count = 1u;
    }
    if (off_count > 4094u) {
        off_count = 4094u;
    }
    tiles_pca9685_set_pwm(pca, channel, 0u, off_count);
}

/* A feel to try instead of every sound's own (TEST FEEL). */
static tiles_feel_t s_try;
static bool s_trying;

/* Starting, a motor gets full power whatever the strength: under it some
 * start late or barely, and feel softer than the others. */
static bool starting(uint8_t idx) {
    return ((s_beat.spins >> idx) & 1u) != 0u ||
           (s_pads[idx].phase == HAPTIC_PHASE_KICK && s_pads[idx].kick_overdrive_active);
}

static void write_motor(uint8_t idx) {
    const tiles_pad_config_t *cfg = board_pad_config((uint8_t)(idx + 1u));
    if (cfg != NULL) {
        float level = tiles_haptics_drive((uint8_t)(idx + 1u)) * s_haptic_intensity;
        set_motor_level_raw(cfg, level > 0.0f && starting(idx) ? 1.0f : level);
    }
}

static void drive(uint8_t idx, float level) {
    level = level < 0.0f ? 0.0f : level > 1.0f ? 1.0f : level;
    s_pads[idx].level = (uint16_t)(level * FULL_DRIVE + 0.5f);
    if (level >= TURNING_DRIVE) {
        s_pads[idx].turned_ms = (uint16_t)to_ms_since_boot(get_absolute_time());
    }
    if (((s_beat.on >> idx) & 1u) == 0u) {
        write_motor(idx);
    }
}

void tiles_haptics_set_sleep_silenced(bool silenced) {
    s_haptic_sleep_silenced = silenced;
    if (silenced) {
        uint32_t beat = s_beat.on;
        s_beat.on = s_beat.spins = 0u;
        s_beat.count = 0u;
        for (uint8_t pad = 1u; pad <= TILES_NUM_PADS; pad++) {
            tiles_haptics_stop(pad);
            if (((beat >> (pad - 1u)) & 1u) != 0u) {
                write_motor((uint8_t)(pad - 1u));
            }
        }
    }
}

/* Bench test state (tiles_haptics_test_motors()): pads 1..s_test_count run
 * until s_test_until_ms; or just s_test_pad (TEST MOTOR). */
static uint8_t s_test_count;
static uint8_t s_test_pad;
static uint32_t s_test_until_ms;

void tiles_haptics_test_stop(void) {
    for (uint8_t pad = 1u; pad <= s_test_count; pad++) {
        const tiles_pad_config_t *cfg = board_pad_config(pad);
        if (cfg != NULL) {
            set_motor_level_raw(cfg, 0.0f);
        }
    }
    if (s_test_pad != 0u) {
        const tiles_pad_config_t *cfg = board_pad_config(s_test_pad);
        if (cfg != NULL) {
            set_motor_level_raw(cfg, 0.0f);
        }
    }
    s_test_count = 0u;
    s_test_pad = 0u;
}

#define TEST_MOTOR_MS 1000u

void tiles_haptics_test_motor(uint8_t logical_pad, float duty_0_to_1) {
    tiles_haptics_test_stop();
    const tiles_pad_config_t *cfg = board_pad_config(logical_pad);
    if (cfg == NULL) {
        return;
    }
    set_motor_level_raw(cfg, duty_0_to_1);
    s_test_pad = logical_pad;
    s_test_until_ms = to_ms_since_boot(get_absolute_time()) + TEST_MOTOR_MS;
}

uint8_t tiles_haptics_test_motors(uint8_t count, float duty_0_to_1) {
    tiles_haptics_test_stop();
    uint8_t ceiling = tiles_power_get_state().max_haptic_voices;
    if (count > ceiling) {
        count = ceiling;
    }
    if (count > TILES_NUM_PADS) {
        count = TILES_NUM_PADS;
    }
    for (uint8_t pad = 1u; pad <= count; pad++) {
        const tiles_pad_config_t *cfg = board_pad_config(pad);
        if (cfg != NULL) {
            set_motor_level_raw(cfg, duty_0_to_1);
        }
    }
    s_test_count = count;
    s_test_until_ms = to_ms_since_boot(get_absolute_time()) + TILES_HAPTICS_TEST_MAX_MS;
    return count;
}

static float kick_duty_from_velocity(uint8_t velocity_0_127) {
    float v = (float)velocity_0_127 / 127.0f;
    return MIN_KICK_DUTY + (MAX_KICK_DUTY - MIN_KICK_DUTY) * v;
}

static float sustain_duty_from_aftertouch(uint8_t aftertouch_0_127) {
    aftertouch_0_127 = aftertouch_0_127 > 127u ? 127u : aftertouch_0_127; /* past a full press */
    return MAX_SUSTAIN_DUTY * ((float)aftertouch_0_127 / 127.0f);
}

/* Velocity's share of the sustain mix, on the same [0, MAX_SUSTAIN_DUTY]
 * scale as pressure. Not kick_duty_from_velocity(), whose high floor would
 * inflate every sustain. */
static float sustain_base_from_velocity(uint8_t velocity_0_127) {
    return MAX_SUSTAIN_DUTY * ((float)velocity_0_127 / 127.0f);
}

/* The target the sustain slew chases (see SUSTAIN_VELOCITY_WEIGHT). */
static float sustain_target_duty(const haptic_pad_state_t *s) {
    float from_velocity = sustain_base_from_velocity(s->kick_velocity_0_127);
    float from_pressure = sustain_duty_from_aftertouch(s->sustain_target_aftertouch_0_127);
    float mixed = SUSTAIN_VELOCITY_WEIGHT * from_velocity + (1.0f - SUSTAIN_VELOCITY_WEIGHT) * from_pressure;
    if (mixed < 0.0f) {
        mixed = 0.0f;
    }
    if (mixed > MAX_SUSTAIN_DUTY) {
        mixed = MAX_SUSTAIN_DUTY;
    }
    return mixed;
}

/* Motors at full power, a bit each: a beat's, and struck ones; `queued`: and
 * those about to be. */
static uint32_t motors_taken(bool queued) {
    uint32_t taken = s_beat.on;
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        haptic_phase_t phase = s_pads[i].phase;
        taken |= phase == HAPTIC_PHASE_KICK || (queued && phase == HAPTIC_PHASE_PENDING) ? 1u << i : 0u;
    }
    return taken;
}
/* Is one free for this pad too? */
static bool motor_free(uint8_t idx, bool queued) {
    return (uint8_t)__builtin_popcount(motors_taken(queued) | (1u << idx)) <= tiles_power_get_state().max_haptic_voices;
}

/* The power mode's motors at full power, less those starting: what is left
 * for the held notes, which all get the same share of what they want. So
 * none goes still for another, and the supply sees no more than before. */
static float s_share = 1.0f;
static void share_power(void) {
    float left = (float)tiles_power_get_state().max_haptic_voices, wants = 0.0f;
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        haptic_phase_t phase = s_pads[i].phase;
        if (((s_beat.on >> i) & 1u) != 0u || phase == HAPTIC_PHASE_KICK || phase == HAPTIC_PHASE_TOUCH_PULSE) {
            left -= 1.0f;
        } else if (phase == HAPTIC_PHASE_SUSTAIN) {
            wants += (float)s_pads[i].wants / FULL_DRIVE * s_haptic_intensity;
        }
    }
    left = left > 0.0f ? left : 0.0f;
    s_share = wants > left ? left / wants : 1.0f;
}

/* A held note's drive, out of its share, from what it `wants` now. */
static float shared(haptic_pad_state_t *s, float wants) {
    uint16_t w = (uint16_t)(wants * FULL_DRIVE + 0.5f), was = s->wants;
    s->wants = w;
    if (w > was) {
        share_power(); /* before it rises, not a pass later */
    }
    return wants * s_share;
}

/* Before a motor starts: the held ones down first, if they must. */
static void make_room(void) {
    float was = s_share;
    share_power();
    for (uint8_t i = 0; i < TILES_NUM_PADS && s_share < was; i++) {
        if (s_pads[i].phase == HAPTIC_PHASE_SUSTAIN && s_pads[i].level != 0u) {
            drive(i, (float)s_pads[i].wants / FULL_DRIVE * s_share);
        }
    }
}

/* A strike with every motor taken: the beat lets go of its last pads. */
static void beat_gives_way(uint8_t idx) {
    for (uint8_t k = s_beat.count; k > 0u && !motor_free(idx, true); k--) {
        uint8_t i = (uint8_t)(s_beat.pads[k - 1u] - 1u);
        if (i != idx && ((s_beat.on >> i) & 1u) != 0u) {
            s_beat.on &= ~(1u << i);
            s_beat.spins &= ~(1u << i);
            s_beat.at[k - 1u] -= s_beat.ms; /* over */
            write_motor(i);
        }
    }
}

void tiles_haptics_init(void) {
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        s_pads[i] = (haptic_pad_state_t){0};
        s_pads[i].phase = HAPTIC_PHASE_IDLE;
    }
    memset(&s_beat, 0, sizeof(s_beat));
    s_next_kick_slot_ms = 0u;
    s_share = 1.0f;
    s_haptic_sleep_silenced = false;
}

static void keep_feel(haptic_pad_state_t *s, const tiles_feel_t *f) {
    s->feel[TILES_FEEL_STRIKE] = (uint8_t)(f->strike * 200.0f + 0.5f);
    s->feel[TILES_FEEL_FOLLOW] = (uint8_t)(f->follow * 200.0f + 0.5f);
    s->feel[TILES_FEEL_EDGE] = (uint8_t)(f->edge * 200.0f + 0.5f);
}

static void start_sustain(uint8_t idx, uint32_t now_ms) {
    s_pads[idx].phase = HAPTIC_PHASE_SUSTAIN;
    s_pads[idx].sustain_current_duty = 0.0f;
    s_pads[idx].wants = 0u;
    s_pads[idx].sustain_last_update_ms = now_ms;
    tiles_feel_start(&s_pads[idx].follow);
}

/* Starts driving the motor with the overdrive spike. Called from
 * tiles_haptics_trigger_kick() or, for a staggered kick, from scan. */
static void start_kick_now(uint8_t idx, uint32_t now_ms) {
    s_stats[idx].started++;
    s_pads[idx].phase = HAPTIC_PHASE_KICK;
    s_pads[idx].phase_start_ms = now_ms;
    s_pads[idx].kick_overdrive_active = true;
    s_pads[idx].sustain_target_aftertouch_0_127 = 0u;
    make_room();
    drive(idx, MAX_KICK_DUTY);
}

/* A kick on a pad, and what it follows after. */
static void begin(uint8_t logical_pad, uint8_t velocity_0_127, uint8_t follows, uint8_t channel, uint8_t note,
                  const tiles_feel_t *feel) {
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS) {
        return;
    }
    uint8_t idx = (uint8_t)(logical_pad - 1u);
    haptic_pad_state_t *s = &s_pads[idx];
    s_stats[idx].asked++;
    if (haptics_should_be_silent()) {
        s_stats[idx].dropped++;
        return;
    }

    if (tiles_power_get_state().max_haptic_voices == 0u) { /* power FAULT */
        s_stats[idx].dropped++;
        return;
    }
    beat_gives_way(idx);

    s->one_shot = false;
    s->screen = SCREEN_NEXT;
    s->kick_velocity_0_127 = velocity_0_127;
    s->follows = follows;
    s->channel = channel;
    s->note = note;
    tiles_feel_t f = s_trying && follows == FOLLOWS_NOTE ? s_try : feel != NULL ? *feel : (tiles_feel_t){1.0f, 0.0f, 0.0f};
    keep_feel(s, &f);
    float ms, knock;
    tiles_feel_knock(f.strike, (float)KICK_DURATION_MS, kick_duty_from_velocity(velocity_0_127), &ms, &knock);
    s->knock_ms = (uint8_t)(ms + 0.5f);
    s->knock_drive = (uint8_t)(knock * 255.0f + 0.5f);
    s->spin_ms = KICK_OVERDRIVE_MS;

    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    if (s->knock_ms == 0u) { /* no knock: it comes up with the sound */
        s_stats[idx].started++;
        s->sustain_target_aftertouch_0_127 = 0u;
        start_sustain(idx, now_ms);
        drive(idx, 0.0f);
        return;
    }
    uint32_t earliest = (int32_t)(s_next_kick_slot_ms - now_ms) > 0 ? s_next_kick_slot_ms : now_ms;
    if (earliest - now_ms > KICK_STAGGER_MAX_WAIT_MS) {
        earliest = now_ms + KICK_STAGGER_MAX_WAIT_MS;
    }

    if (earliest <= now_ms && motor_free(idx, true)) {
        start_kick_now(idx, now_ms);
        s_next_kick_slot_ms = now_ms + KICK_STAGGER_MIN_GAP_MS;
    } else {
        /* The next stagger window or every motor is taken: queue (chains
         * correctly when several pads trigger before any starts). */
        s->phase = HAPTIC_PHASE_PENDING;
        s->phase_start_ms = earliest;
        s_next_kick_slot_ms = earliest + KICK_STAGGER_MIN_GAP_MS;
    }
}

void tiles_haptics_trigger_kick(uint8_t logical_pad, uint8_t velocity_0_127) {
    begin(logical_pad, velocity_0_127, FOLLOWS_HAND, 0u, 0u, NULL);
}

void tiles_haptics_trigger_note(uint8_t logical_pad, uint8_t velocity_0_127, uint8_t channel, uint8_t note) {
    if (!tiles_usb_audio_started()) { /* the sound is made elsewhere: the hand's */
        tiles_haptics_trigger_kick(logical_pad, velocity_0_127);
        return;
    }
    tiles_feel_t feel = tiles_audio_engine_feel_sound(channel);
    begin(logical_pad, velocity_0_127, FOLLOWS_NOTE, channel, note, &feel);
}

void tiles_haptics_try_feel(const tiles_feel_t *feel) {
    s_trying = feel != NULL;
    if (feel != NULL) {
        s_try = *feel;
        for (uint8_t i = 0; i < TILES_NUM_PADS; i++) { /* the notes held now too */
            if (s_pads[i].follows == FOLLOWS_NOTE) {
                keep_feel(&s_pads[i], &s_try);
            }
        }
    }
}

/* ---- A beat on the pads ---- */

void tiles_haptics_beat(uint32_t touched_pads, uint32_t in_ms, bool accent) {
    uint8_t most = tiles_power_get_state().max_haptic_voices;
    if (haptics_should_be_silent() || most == 0u || s_beat.on != 0u) {
        return;
    }
    uint32_t sounds = 0u;
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        sounds |= s_pads[i].phase != HAPTIC_PHASE_IDLE ? 1u << i : 0u;
    }
    uint8_t n = most > BEAT_PADS_MAX ? BEAT_PADS_MAX : most;
    s_beat.count = tiles_feel_beat_pads(touched_pads, sounds, n, s_beat.pads);
    s_beat.ms = accent ? BEAT_ACCENT_MS : BEAT_MS;
    uint32_t together = s_beat.count > 4u ? 2u : 1u, starts = (s_beat.count + together - 1u) / together;
    uint32_t ahead = BEAT_SPIN_MS + (starts > 0u ? (starts - 1u) * BEAT_APART_MS / 2u : 0u);
    uint32_t first = to_ms_since_boot(get_absolute_time()) + (in_ms > ahead ? in_ms - ahead : 0u);
    for (uint8_t k = 0; k < s_beat.count; k++) {
        s_beat.at[k] = first + k / together * BEAT_APART_MS;
    }
}

static void beat_scan(uint32_t now_ms) {
    bool left = false;
    uint32_t spin_ms = s_beat.count != 0u ? (uint32_t)tiles_feel_spin_ms(s_haptic_intensity) : 0u;
    for (uint8_t k = 0; k < s_beat.count; k++) {
        uint8_t idx = (uint8_t)(s_beat.pads[k] - 1u);
        uint32_t bit = 1u << idx;
        if ((int32_t)(now_ms - s_beat.at[k]) < 0) {
            left = true;
        } else if (now_ms - s_beat.at[k] >= s_beat.ms) {
            if ((s_beat.on & bit) != 0u) {
                s_beat.on &= ~bit;
                s_beat.spins &= ~bit;
                write_motor(idx); /* back to its note */
            }
        } else {
            left = true;
            /* With no motor free by then it's left out: late, it's no beat. */
            if ((s_beat.on & bit) == 0u && now_ms - s_beat.at[k] < BEAT_APART_MS && motor_free(idx, true)) {
                s_beat.at[k] = now_ms; /* as long as the others, if a little late */
                s_beat.on |= bit;
                s_beat.spins |= bit;
                make_room();
                s_pads[idx].turned_ms = (uint16_t)now_ms;
                if ((int32_t)(s_next_kick_slot_ms - (now_ms + BEAT_APART_MS)) < 0) {
                    s_next_kick_slot_ms = now_ms + BEAT_APART_MS;
                }
                write_motor(idx);
            } else if ((s_beat.spins & bit) != 0u && now_ms - s_beat.at[k] >= spin_ms) {
                s_beat.spins &= ~bit; /* up to speed: the strength set */
                write_motor(idx);
            }
        }
    }
    s_beat.count = left ? s_beat.count : 0u;
}

void tiles_haptics_trigger_click(uint8_t logical_pad, uint8_t velocity_0_127) {
    tiles_haptics_trigger_kick(logical_pad, velocity_0_127);
    if (logical_pad >= 1u && logical_pad <= TILES_NUM_PADS && s_pads[logical_pad - 1u].phase != HAPTIC_PHASE_IDLE) {
        s_pads[logical_pad - 1u].one_shot = true;
    }
}

void tiles_haptics_trigger_drum(uint8_t logical_pad, uint8_t velocity_0_127, uint8_t drum) {
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS) {
        return;
    }
    begin(logical_pad, velocity_0_127, FOLLOWS_DRUM, 0u, drum, NULL);
    haptic_pad_state_t *s = &s_pads[logical_pad - 1u]; /* at full power until up to speed */
    s->spin_ms = (uint8_t)tiles_feel_spin_ms((float)s->knock_drive / 255.0f * s_haptic_intensity);
    s->follow = (tiles_feel_state_t){0};
    s->falls = false;
    s->one_shot = !tiles_usb_audio_started();
    s->sustain_last_update_ms = to_ms_since_boot(get_absolute_time());
}

void tiles_haptics_drum_replayed(uint8_t logical_pad) {
    if (logical_pad >= 1u && logical_pad <= TILES_NUM_PADS) {
        s_pads[logical_pad - 1u].falls = true;
    }
}

void tiles_haptics_drum_over(uint8_t logical_pad) {
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS || s_pads[logical_pad - 1u].follows != FOLLOWS_DRUM) {
        return;
    }
    haptic_pad_state_t *s = &s_pads[logical_pad - 1u];
    s->one_shot = true;
    if (s->phase == HAPTIC_PHASE_SUSTAIN) {
        s->phase = HAPTIC_PHASE_IDLE;
        drive((uint8_t)(logical_pad - 1u), 0.0f);
    }
}

/* Soft tick on touch alone, no ceiling; a pad already giving strike
 * feedback is left alone. */
static void start_pulse(uint8_t logical_pad, bool click) {
    if (haptics_should_be_silent()) {
        return;
    }
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS) {
        return;
    }
    uint8_t idx = (uint8_t)(logical_pad - 1u);
    if (s_pads[idx].phase != HAPTIC_PHASE_IDLE) {
        /* Already giving strike feedback: don't interrupt it. */
        return;
    }
    s_stats[idx].pulses++;
    s_pads[idx].phase = HAPTIC_PHASE_TOUCH_PULSE;
    s_pads[idx].phase_start_ms = to_ms_since_boot(get_absolute_time());
    s_pads[idx].tick = !click;
    make_room();
    drive(idx, click ? TOUCH_PULSE_DUTY : TICK_DUTY);
}

static bool s_touch_silent;
void tiles_haptics_touch_clicks(bool on) {
    s_touch_silent = !on;
}

void tiles_haptics_trigger_touch_pulse(uint8_t logical_pad) {
    if (s_touch_silent) {
        return;
    }
    /* Many fingers landing at once: past the motors there are, ticks. */
    uint8_t busy = (uint8_t)__builtin_popcount(motors_taken(true));
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        busy += s_pads[i].phase == HAPTIC_PHASE_TOUCH_PULSE ? 1u : 0u;
    }
    start_pulse(logical_pad, busy < tiles_power_get_state().max_haptic_voices);
}

void tiles_haptics_trigger_tick(uint8_t logical_pad) {
    start_pulse(logical_pad, false);
}

void tiles_haptics_set_sustain_level(uint8_t logical_pad, uint8_t aftertouch_0_127) {
    if (haptics_should_be_silent()) {
        return;
    }
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS) {
        return;
    }
    /* Target only; scan does every sustain write so the slew progresses in
     * real time. */
    s_pads[logical_pad - 1u].sustain_target_aftertouch_0_127 = aftertouch_0_127;
}

void tiles_haptics_stop(uint8_t logical_pad) {
    if (logical_pad < 1u || logical_pad > TILES_NUM_PADS) {
        return;
    }
    uint8_t idx = (uint8_t)(logical_pad - 1u);
    if (s_pads[idx].phase == HAPTIC_PHASE_IDLE) {
        return;
    }
    s_stats[idx].stops++;
    if (s_pads[idx].phase == HAPTIC_PHASE_PENDING) {
        s_stats[idx].cancelled++;
    }
    s_pads[idx].phase = HAPTIC_PHASE_IDLE;
    drive(idx, 0.0f);
}

void tiles_haptics_resync_hardware(void) {
    for (uint8_t i = 0; i < TILES_NUM_PADS; i++) {
        if (s_pads[i].phase != HAPTIC_PHASE_IDLE || ((s_beat.on >> i) & 1u) != 0u) {
            write_motor(i);
        }
    }
}

/* The hand's own sustain, its slew worked out every scan. */
static void sustain_hand(uint8_t idx, uint32_t elapsed) {
    haptic_pad_state_t *s = &s_pads[idx];
    float target = sustain_target_duty(s);
    if (target > s->sustain_current_duty) {
        s->sustain_current_duty += SUSTAIN_ATTACK_PER_MS * (float)elapsed;
        if (s->sustain_current_duty > target) {
            s->sustain_current_duty = target;
        }
    } else if (target < s->sustain_current_duty) {
        s->sustain_current_duty -= SUSTAIN_RELEASE_PER_MS * (float)elapsed;
        if (s->sustain_current_duty < target) {
            s->sustain_current_duty = target;
        }
    }
    float to = shared(s, s->sustain_current_duty);
    /* Skip the I2C write once settled; steady pressure is the common case. */
    if (fabsf(to - (float)s->level / FULL_DRIVE) > 0.001f) {
        drive(idx, to);
    }
}

/* On to `to`, in as few writes as are felt. `budget`: small ones left this pass. */
static void follow_to(uint8_t idx, float to, uint32_t now_ms, uint8_t *budget) {
    haptic_pad_state_t *s = &s_pads[idx];
    float at = (float)s->level / FULL_DRIVE;
    uint16_t still_ms = (uint16_t)(now_ms - s->turned_ms);
    float by = fabsf(to - at);
    /* To 0, or down to its share, now: another motor takes it. */
    bool stops = (to == 0.0f && at != 0.0f) || (s_share < 1.0f && at - to >= FOLLOW_SHARE_STEP);
    if (!(by >= FOLLOW_WRITE_NOW || stops || (by >= FOLLOW_WRITE_STEP && *budget > 0u))) {
        return;
    }
    if (at < TURNING_DRIVE && to >= TURNING_DRIVE && still_ms > COLD_MS) {
        if ((int32_t)(s_next_kick_slot_ms - now_ms) > 0) {
            return; /* another motor is starting: next pass */
        }
        s_next_kick_slot_ms = now_ms + KICK_STAGGER_MIN_GAP_MS;
    }
    *budget -= by < FOLLOW_WRITE_NOW && !stops ? 1u : 0u;
    drive(idx, to);
}

/* The sound's: what its note does now (feel_core.h). */
static void sustain_sound(uint8_t idx, uint32_t elapsed, uint32_t now_ms, uint8_t *budget) {
    haptic_pad_state_t *s = &s_pads[idx];
    float energy = 0.0f, routes = 0.0f, hand = sustain_target_duty(s) / MAX_SUSTAIN_DUTY;
    (void)tiles_audio_engine_feel(s->channel, s->note, &energy, &routes);
    const tiles_feel_t f = {(float)s->feel[0] * 0.005f, (float)s->feel[1] * 0.005f, (float)s->feel[2] * 0.005f};
    follow_to(idx, shared(s, tiles_feel_step(&s->follow, &f, energy, routes, hand, (float)elapsed)), now_ms, budget);
}

/* A drum's: as loud as it rings. */
static float drum_now(haptic_pad_state_t *s, uint32_t now_ms) {
    float elapsed = (float)(now_ms - s->sustain_last_update_ms);
    s->sustain_last_update_ms = now_ms;
    return tiles_feel_drum(&s->follow, tiles_audio_engine_feel_drum(s->note), s->falls, elapsed);
}
static void sustain_drum(uint8_t idx, uint32_t now_ms, uint8_t *budget) {
    haptic_pad_state_t *s = &s_pads[idx];
    float to = drum_now(s, now_ms) * kick_duty_from_velocity(s->kick_velocity_0_127);
    follow_to(idx, shared(s, to), now_ms, budget);
}

/* Another screen is on the pads: a drum is over, a held note waits for its
 * own to come back. */
static void quiet_elsewhere(uint8_t idx) {
    haptic_pad_state_t *s = &s_pads[idx];
    s->wants = 0u;
    s->sustain_current_duty = 0.0f;
    if (s->follows == FOLLOWS_DRUM) {
        s->phase = HAPTIC_PHASE_IDLE;
    }
    if (s->level != 0u) {
        drive(idx, 0.0f);
    }
}

void tiles_haptics_scan(void) {
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());

    if ((s_test_count != 0u || s_test_pad != 0u) && (int32_t)(now_ms - s_test_until_ms) >= 0) {
        tiles_haptics_test_stop(); /* bench test timed out */
    }
    beat_scan(now_ms);
    share_power();

    static uint8_t s_first; /* takes its turn at the small writes */
    s_first = (uint8_t)((s_first + 1u) % TILES_NUM_PADS);
    uint8_t budget = 1u;
    for (uint8_t k = 0; k < TILES_NUM_PADS; k++) {
        uint8_t i = (uint8_t)((s_first + k) % TILES_NUM_PADS);
        haptic_pad_state_t *s = &s_pads[i];
        uint32_t in_phase = now_ms - s->phase_start_ms;
        s->screen = s->screen == SCREEN_NEXT ? s_screen : s->screen;

        if (s->phase == HAPTIC_PHASE_PENDING && now_ms >= s->phase_start_ms) {
            if (motor_free(i, false)) {
                start_kick_now(i, now_ms);
            } else if (in_phase >= KICK_CROWDED_MS) { /* too late for a knock: its note alone */
                s_stats[i].crowded++;
                start_sustain(i, now_ms);
                s->phase = s->one_shot ? HAPTIC_PHASE_IDLE : s->phase;
            }
        } else if (s->phase == HAPTIC_PHASE_TOUCH_PULSE) {
            if (in_phase >= (s->tick ? TICK_DURATION_MS : TOUCH_PULSE_DURATION_MS)) {
                s->phase = HAPTIC_PHASE_IDLE;
                drive(i, 0.0f);
            }
        } else if (s->phase == HAPTIC_PHASE_KICK) {
            if (s->follows == FOLLOWS_DRUM) {
                (void)drum_now(s, now_ms); /* its loudest, for the tail */
            }
            if (in_phase >= s->knock_ms && s->follows == FOLLOWS_DRUM && !s->one_shot) {
                s->phase = HAPTIC_PHASE_SUSTAIN; /* straight into it */
                s->wants = 0u;
            } else if (in_phase >= s->knock_ms) {
                s->phase = HAPTIC_PHASE_GAP;
                s->phase_start_ms = now_ms;
                drive(i, 0.0f);
            } else if (s->kick_overdrive_active && in_phase >= s->spin_ms) {
                s->kick_overdrive_active = false;
                drive(i, (float)s->knock_drive / 255.0f);
            }
        } else if (s->phase == HAPTIC_PHASE_GAP && in_phase >= KICK_GAP_MS) {
            if (s->one_shot || !TILES_HAPTICS_SUSTAIN_ENABLED) {
                s->phase = HAPTIC_PHASE_IDLE; /* a click: the motor is already 0 */
            } else {
                start_sustain(i, now_ms);
            }
        } else if (s->phase == HAPTIC_PHASE_SUSTAIN) {
            /* Every scan, so the release keeps moving while pressure is steady. */
            uint32_t elapsed = now_ms - s->sustain_last_update_ms;
            if (s->screen == s_screen && s->follows == FOLLOWS_DRUM) {
                if (elapsed != 0u) {
                    sustain_drum(i, now_ms, &budget);
                }
                continue;
            }
            s->sustain_last_update_ms = now_ms;
            if (s->screen != s_screen) {
                quiet_elsewhere(i);
            } else if (s->follows == FOLLOWS_HAND) {
                sustain_hand(i, elapsed);
            } else if (elapsed != 0u) {
                sustain_sound(i, elapsed, now_ms, &budget);
            }
        }
    }
}
