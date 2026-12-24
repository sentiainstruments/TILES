#include "arp.h"

#include "arp_core.h"
#include "cv_gate.h"
#include "light_effects.h"
#include "midi_out.h"

#include "pico/time.h"

static bool s_on;
static tiles_arp_t s_arp;
static uint8_t s_channel[TILES_ARP_PADS];
static uint32_t s_mine; /* a bit a pad: its note is this layout's until let go */
/* Its own pulses while the clock is stopped, from the first press. */
static bool s_was_running;
static uint32_t s_free_pulse, s_free_us;
static float s_free_part;

static void end(uint8_t pad) {
    tiles_midi_note_off(s_channel[pad - 1u], s_arp.note[pad - 1u], 0u);
    tiles_cv_gate_note_off(s_arp.note[pad - 1u]);
}

void tiles_arp_set_on(bool on) {
    if (!on) {
        if (s_arp.sounding != 0u) {
            end(s_arp.sounding);
        }
        s_arp = (tiles_arp_t){0}; /* s_mine stays: those fingers' lifts end nothing */
    }
    s_on = on;
}

bool tiles_arp_is_on(void) {
    return s_on;
}

bool tiles_arp_note_on(uint8_t pad, uint8_t channel, uint8_t note, uint8_t velocity) {
    if (!s_on || pad < 1u || pad > TILES_ARP_PADS) {
        return true;
    }
    s_mine |= 1u << (pad - 1u);
    s_channel[pad - 1u] = channel;
    return tiles_arp_press(&s_arp, pad, note, velocity);
}

bool tiles_arp_note_off(uint8_t pad) {
    if (pad < 1u || pad > TILES_ARP_PADS || ((s_mine >> (pad - 1u)) & 1u) == 0u) {
        return true;
    }
    s_mine &= ~(1u << (pad - 1u));
    return tiles_arp_release(&s_arp, pad);
}

/* The pulse now: the song's, or its own while the clock is stopped. */
static uint32_t pulse_now(const tiles_midi_clock_state_t *clock) {
    uint32_t now = time_us_32();
    uint32_t us = now - s_free_us;
    s_free_us = now;
    if (clock->running) {
        return clock->song_pulse;
    }
    if (s_arp.held == 0u) {
        s_free_pulse = 0u;
        s_free_part = 0.0f;
        return 0u;
    }
    if (s_was_running) { /* stopped under held notes: on from there */
        s_free_pulse = s_arp.last_at;
        s_free_part = 0.0f;
    }
    s_free_part += (float)us * 24.0f / (1000.0f * tiles_midi_clock_get_ms_per_beat());
    uint32_t whole = (uint32_t)s_free_part;
    s_free_part -= (float)whole;
    s_free_pulse += whole;
    return s_free_pulse;
}

void tiles_arp_play(tiles_midi_clock_state_t clock) {
    if (!s_on) {
        return;
    }
    uint32_t at = pulse_now(&clock);
    bool jumped = (clock.running && !s_was_running) || clock.start_edge ||
                  at - s_arp.last_at > TILES_ARP_STEP_PULSES; /* back, or the song moved */
    s_was_running = clock.running;
    tiles_arp_step_t step = tiles_arp_advance(&s_arp, at, jumped);
    if (step.off != 0u) {
        end(step.off);
    }
    if (step.on != 0u) {
        uint8_t i = (uint8_t)(step.on - 1u);
        tiles_midi_note_on(s_channel[i], s_arp.note[i], s_arp.velocity[i]);
        tiles_cv_gate_note_on(s_arp.note[i], s_arp.velocity[i]);
        tiles_fx_playback_hit(step.on, s_arp.velocity[i], to_ms_since_boot(get_absolute_time()));
    }
}

uint8_t tiles_arp_sounding_pad(void) {
    return s_on ? s_arp.sounding : 0u;
}
