#include "midi_out.h"

#include "din_midi.h"
#include "usb_audio.h"
#include "usb_device.h"
#include "usb_midi_packet.h"

#include "tusb.h"

#include "pico/time.h"

#include <stdio.h>

/* USB writes wait for FIFO room (pumping tud_task()) up to
 * MIDI_SEND_RETRY_TIMEOUT_MS: bursts overflowed the 64-byte FIFO and stuck
 * the sustain. Whole USB-MIDI packets, so a message can drop but never
 * split or mix cables. */
#define MIDI_SEND_RETRY_TIMEOUT_MS 5u

/* Headroom over the largest SysEx this firmware sends (receive side:
 * midi_in.h's MIDI_IN_SYSEX_MAX). Longer input is clamped; it would be a
 * bug in the caller. */
#define SYSEX_SEND_BUF_MAX 32u

/* Batches: held and written to TinyUSB at once, so they leave in one USB
 * transfer (one by one, the rest trailed a pass behind). Channel messages
 * only; anything else flushes the batch first, so order holds. A stream
 * write cut by a stalled host disables the path until USB remounts. */
#define MIDI_BATCH_MAX_MESSAGES 16u /* one 64-byte transfer */
static uint8_t s_batch_depth;
static uint8_t s_batch_cable;
static uint8_t s_batch_bytes[MIDI_BATCH_MAX_MESSAGES * 3u];
static uint8_t s_batch_ends[MIDI_BATCH_MAX_MESSAGES]; /* where each message ends */
static uint8_t s_batch_count;
static bool s_stream_dirty;
static bool s_was_mounted;

static void batch_flush(void) {
    if (s_batch_count == 0u) {
        return;
    }
    uint32_t len = s_batch_ends[s_batch_count - 1u];
    uint32_t sent = 0u;
    uint32_t deadline_ms = to_ms_since_boot(get_absolute_time()) + MIDI_SEND_RETRY_TIMEOUT_MS;
    while (sent < len) {
        sent += tud_midi_n_stream_write(0, s_batch_cable, s_batch_bytes + sent, len - sent);
        if (sent >= len) {
            break;
        }
        if (to_ms_since_boot(get_absolute_time()) >= deadline_ms) {
            printf("[midi_out] batch dropped at byte %u/%u (host still not draining after %ums retry)\n",
                   (unsigned)sent, (unsigned)len, (unsigned)MIDI_SEND_RETRY_TIMEOUT_MS);
            bool on_boundary = sent == 0u;
            for (uint8_t i = 0; i < s_batch_count; i++) {
                on_boundary = on_boundary || s_batch_ends[i] == sent;
            }
            s_stream_dirty = !on_boundary;
            break;
        }
        tiles_usb_task();
    }
    s_batch_count = 0u;
}

void tiles_midi_out_batch_begin(void) {
    if (s_batch_depth < 255u) {
        s_batch_depth++;
    }
}

void tiles_midi_out_batch_end(void) {
    if (s_batch_depth > 0u && --s_batch_depth == 0u) {
        batch_flush();
    }
}

/* A complete channel message: status 0x80-0xEF with its data bytes. */
static bool is_channel_message(const uint8_t *msg, uint32_t len) {
    if (len < 2u || msg[0] < 0x80u || msg[0] > 0xEFu) {
        return false;
    }
    uint8_t kind = (uint8_t)(msg[0] & 0xF0u);
    return len == ((kind == 0xC0u || kind == 0xD0u) ? 2u : 3u);
}

/* The PARTS port: channels 10-16, plus sends wrapped in parts_begin/end.
 * Channel messages only. */
static bool s_parts_separate = true;
static uint8_t s_parts_depth;

void tiles_midi_out_set_parts_separate(bool separate) {
    s_parts_separate = separate;
}

bool tiles_midi_out_get_parts_separate(void) {
    return s_parts_separate;
}

void tiles_midi_out_parts_begin(void) {
    if (s_parts_depth < 255u) {
        s_parts_depth++;
    }
}

void tiles_midi_out_parts_end(void) {
    if (s_parts_depth > 0u) {
        s_parts_depth--;
    }
}

static uint8_t s_drums_depth;

void tiles_midi_out_drums_begin(void) {
    if (s_drums_depth < 255u) {
        s_drums_depth++;
    }
}

void tiles_midi_out_drums_end(void) {
    if (s_drums_depth > 0u) {
        s_drums_depth--;
    }
}

static uint8_t cable_for_channel_message(uint8_t status) {
    if (!s_parts_separate) {
        return TILES_USB_MIDI_CABLE_MAIN;
    }
    if (s_parts_depth > 0u || (status & 0x0Fu) >= TILES_MIDI_FIRST_PART_CHANNEL) {
        return TILES_USB_MIDI_CABLE_PARTS;
    }
    return TILES_USB_MIDI_CABLE_MAIN;
}

static void usb_write(uint8_t cable, const char *what, const uint8_t *msg, uint32_t len) {
    bool mounted = tud_midi_mounted();
    if (mounted && !s_was_mounted) {
        s_stream_dirty = false; /* a fresh mount resets TinyUSB's stream state */
    }
    s_was_mounted = mounted;
    if (!mounted) {
        s_batch_count = 0u;
        return;
    }
    if (s_batch_depth > 0u && !s_stream_dirty && is_channel_message(msg, len)) {
        if (s_batch_count > 0u && (cable != s_batch_cable || s_batch_count >= MIDI_BATCH_MAX_MESSAGES)) {
            batch_flush();
        }
        uint8_t start = s_batch_count > 0u ? s_batch_ends[s_batch_count - 1u] : 0u;
        for (uint32_t i = 0; i < len; i++) {
            s_batch_bytes[start + i] = msg[i];
        }
        s_batch_cable = cable;
        s_batch_ends[s_batch_count] = (uint8_t)(start + len);
        s_batch_count++;
        return;
    }
    batch_flush(); /* what's held goes first */
    uint8_t packets[TILES_USB_MIDI_MAX_PACKETS][4];
    size_t count = tiles_usb_midi_pack(cable, msg, len, packets, TILES_USB_MIDI_MAX_PACKETS);
    uint32_t deadline_ms = to_ms_since_boot(get_absolute_time()) + MIDI_SEND_RETRY_TIMEOUT_MS;
    for (size_t i = 0; i < count; i++) {
        while (!tud_midi_n_packet_write(0, packets[i])) {
            if (to_ms_since_boot(get_absolute_time()) >= deadline_ms) {
                printf("[midi_out] %s dropped at packet %u/%u (host still not draining after %ums retry)\n", what,
                       (unsigned)i, (unsigned)count, (unsigned)MIDI_SEND_RETRY_TIMEOUT_MS);
                return;
            }
            tiles_usb_task();
        }
    }
}

/* Two sinks: USB MAIN while mounted, and DIN whenever initialized. DIN
 * first: it only queues, while USB may wait. daw_cc is the exception.
 * TILES's own sound hears everything but drum hits, which wait for the
 * drum engine (Volca mode puts them on any channel). */
static void to_audio(uint8_t status, uint8_t data1, uint8_t data2) {
    if (s_drums_depth == 0u) {
        tiles_usb_audio_midi(status, data1, data2);
    }
}

static void send1(uint8_t status) {
    uint8_t msg[1] = {status};
    tiles_din_midi_send(msg, sizeof(msg));
    usb_write(TILES_USB_MIDI_CABLE_MAIN, "send1", msg, sizeof(msg));
}

static void send2(uint8_t status, uint8_t data1) {
    uint8_t msg[2] = {status, data1};
    tiles_din_midi_send(msg, sizeof(msg));
    to_audio(status, data1, 0u);
    usb_write(cable_for_channel_message(status), "send2", msg, sizeof(msg));
}

static void send3(uint8_t status, uint8_t data1, uint8_t data2) {
    uint8_t msg[3] = {status, data1, data2};
    tiles_din_midi_send(msg, sizeof(msg));
    to_audio(status, data1, data2);
    usb_write(cable_for_channel_message(status), "send3", msg, sizeof(msg));
}

void tiles_midi_send_main_only(uint8_t status, uint8_t data1, uint8_t data2) {
    uint8_t msg[3] = {status, data1, data2};
    usb_write(TILES_USB_MIDI_CABLE_MAIN, "main", msg, sizeof(msg));
}

static tiles_midi_live_note_hook_t s_live_hook;

void tiles_midi_out_set_live_note_hook(tiles_midi_live_note_hook_t hook) {
    s_live_hook = hook;
}

/* Channel 11 (status nibble 10): the physics modes, Bouncing notes and the
 * games; channel 12: Duet's chords and Prism. All sound live. */
#define LIVE_WORLD_CHANNEL 10u
#define LIVE_CHORD_CHANNEL 11u

static void live_note(bool on, uint8_t channel, uint8_t note, uint8_t velocity) {
    if (s_live_hook != NULL && s_parts_depth == 0u && s_drums_depth == 0u &&
        (channel < TILES_MIDI_FIRST_PART_CHANNEL || channel == LIVE_WORLD_CHANNEL || channel == LIVE_CHORD_CHANNEL)) {
        s_live_hook(on, channel, note, velocity);
    }
}

void tiles_midi_note_on(uint8_t channel, uint8_t note, uint8_t velocity) {
    send3((uint8_t)(0x90u | channel), note, velocity);
    live_note(velocity > 0u, channel, note, velocity);
}

void tiles_midi_note_off(uint8_t channel, uint8_t note, uint8_t release_velocity) {
    send3((uint8_t)(0x80u | channel), note, release_velocity);
    live_note(false, channel, note, 0u);
}

/* Last bend and pressure sent per channel, so note setup skips defaults.
 * UNKNOWN until sent and after every zone declaration. */
#define LAST_BEND_UNKNOWN 0xFFFFu
#define LAST_PRESSURE_UNKNOWN 0xFFu
#define PITCH_BEND_CENTER_14BIT 8192u
static uint16_t s_last_bend[16];
static uint8_t s_last_pressure[16];     /* USB and DIN */
static uint8_t s_last_own_pressure[16]; /* TILES's own sound */
static uint8_t s_last_slide[16]; /* CC74; only ever reset after a tilt sent it */

static void forget_channel_state(void) {
    for (uint8_t i = 0; i < 16u; i++) {
        s_last_bend[i] = LAST_BEND_UNKNOWN;
        s_last_pressure[i] = LAST_PRESSURE_UNKNOWN;
        s_last_own_pressure[i] = LAST_PRESSURE_UNKNOWN;
    }
}

void tiles_midi_send_channel_pressure(uint8_t channel, uint8_t pressure) {
    s_last_pressure[channel & 0x0Fu] = pressure;
    s_last_own_pressure[channel & 0x0Fu] = pressure;
    send2((uint8_t)(0xD0u | channel), pressure);
}

static bool pressure_changed(uint8_t *last, uint8_t now) {
    if (now == *last || (now == 0u && *last == LAST_PRESSURE_UNKNOWN)) {
        return false;
    }
    *last = now;
    return true;
}

void tiles_midi_send_pressure(uint8_t channel, uint8_t own_sound, uint8_t out) {
    out = out > 127u ? 127u : out;
    uint8_t msg[2] = {(uint8_t)(0xD0u | channel), out};
    if (pressure_changed(&s_last_own_pressure[channel & 0x0Fu], own_sound)) {
        to_audio(msg[0], own_sound > 127u ? 127u : own_sound, own_sound > 127u ? (uint8_t)(own_sound - 127u) : 0u);
    }
    if (pressure_changed(&s_last_pressure[channel & 0x0Fu], out)) {
        tiles_din_midi_send(msg, sizeof(msg));
        usb_write(cable_for_channel_message(msg[0]), "pressure", msg, sizeof(msg));
    }
}

void tiles_midi_send_note_setup(uint8_t channel) {
    if (s_last_bend[channel & 0x0Fu] != PITCH_BEND_CENTER_14BIT) {
        tiles_midi_send_pitch_bend(channel, PITCH_BEND_CENTER_14BIT);
    }
    if (s_last_pressure[channel & 0x0Fu] != 0u || s_last_own_pressure[channel & 0x0Fu] != 0u) {
        tiles_midi_send_channel_pressure(channel, 0u);
    }
    if (s_last_slide[channel & 0x0Fu] != 0u) {
        tiles_midi_send_cc(channel, 74u, 0u);
    }
}

void tiles_midi_send_cc(uint8_t channel, uint8_t controller, uint8_t value) {
    if (controller == 74u) {
        s_last_slide[channel & 0x0Fu] = value;
    }
    send3((uint8_t)(0xB0u | channel), controller, value);
}

void tiles_midi_send_daw_cc(uint8_t channel, uint8_t controller, uint8_t value) {
    uint8_t msg[3] = {(uint8_t)(0xB0u | channel), controller, value};
    usb_write(TILES_USB_MIDI_CABLE_DAW, "send_daw_cc", msg, sizeof(msg));
}

/* Channels 2-16: fixed by the MIDI spec, deliberately not the live zone
 * size from services/midi_channels.h (this file doesn't know the layout). */
#define MIDI_BROADCAST_CHANNEL_COUNT 15u

void tiles_midi_send_cc_broadcast(uint8_t controller, uint8_t value) {
    tiles_midi_out_batch_begin();
    tiles_midi_send_cc(TILES_MIDI_MPE_MASTER_CHANNEL, controller, value);
    for (uint8_t i = 0; i < MIDI_BROADCAST_CHANNEL_COUNT; i++) {
        tiles_midi_send_cc((uint8_t)(TILES_MIDI_MPE_FIRST_MEMBER_CHANNEL + i), controller, value);
    }
    tiles_midi_out_batch_end();
}

/* Panic: CC 123, then CC 120 as backup, on every channel, independent of
 * internal note tracking (it must work when that's wrong). */
void tiles_midi_send_panic(void) {
    /* Sustain off first: a receiver that thinks the pedal is down keeps notes
     * through 123/120 (seen on real hardware). */
    tiles_midi_send_cc_broadcast(64u, 0u); /* Damper Pedal (Sustain) off */
    tiles_midi_send_cc_broadcast(123u, 0u); /* All Notes Off */
    tiles_midi_send_cc_broadcast(120u, 0u); /* All Sound Off */
    if (s_parts_separate) {
        /* Song tracks and Volca play channels 1-9 on PARTS too (DIN gets the
         * panic twice; harmless). */
        tiles_midi_out_parts_begin();
        tiles_midi_send_cc_broadcast(123u, 0u);
        tiles_midi_send_cc_broadcast(120u, 0u);
        tiles_midi_out_parts_end();
    }
}

void tiles_midi_send_pitch_bend(uint8_t channel, uint16_t bend_14bit) {
    s_last_bend[channel & 0x0Fu] = bend_14bit;
    uint8_t lsb = (uint8_t)(bend_14bit & 0x7Fu);
    uint8_t msb = (uint8_t)((bend_14bit >> 7) & 0x7Fu);
    send3((uint8_t)(0xE0u | channel), lsb, msb);
}

/* RPN: select the parameter (CC 101/100), write the value (CC 6/38), then
 * select the null RPN (127/127) so a stray CC 6/38 later can't rewrite it. */
static void send_rpn(uint8_t channel, uint8_t param_msb, uint8_t param_lsb, uint8_t value_msb, uint8_t value_lsb) {
    tiles_midi_send_cc(channel, 101u, param_msb);
    tiles_midi_send_cc(channel, 100u, param_lsb);
    tiles_midi_send_cc(channel, 6u, value_msb);
    tiles_midi_send_cc(channel, 38u, value_lsb);
    tiles_midi_send_cc(channel, 101u, 127u);
    tiles_midi_send_cc(channel, 100u, 127u);
}

void tiles_midi_mpe_init(uint8_t member_channel_count) {
    /* MPE Configuration Message: RPN 6, value MSB = Member Channel count (0
     * withdraws the zone). On the Master Channel; how a receiver recognizes an
     * MPE Lower Zone. */
    send_rpn(TILES_MIDI_MPE_MASTER_CHANNEL, 0x00u, 0x06u, member_channel_count, 0x00u);
    forget_channel_state();
    if (member_channel_count == 0u) { /* zone withdrawn: channel 1 alone */
        send_rpn(TILES_MIDI_MPE_MASTER_CHANNEL, 0x00u, 0x00u, (uint8_t)TILES_MIDI_PITCH_BEND_RANGE_SEMITONES, 0x00u);
        return;
    }

    /* Pitch Bend Sensitivity: RPN 0, MSB = semitones, LSB = cents (0). On the
     * Master Channel and again on each Member Channel, since some receivers
     * only read it from the channel the note is on. */
    /* Always right after RPN 6: JUCE receivers (e.g. Equator) reset the bend
     * range to 48 semitones on every RPN 6. */
    send_rpn(TILES_MIDI_MPE_MASTER_CHANNEL, 0x00u, 0x00u, (uint8_t)TILES_MIDI_MPE_PITCH_BEND_RANGE_SEMITONES, 0x00u);
    for (uint8_t i = 0; i < member_channel_count; i++) {
        send_rpn((uint8_t)(TILES_MIDI_MPE_FIRST_MEMBER_CHANNEL + i), 0x00u, 0x00u,
                 (uint8_t)TILES_MIDI_MPE_PITCH_BEND_RANGE_SEMITONES, 0x00u);
    }
}

void tiles_midi_send_start(void) {
    send1(0xFAu);
}

void tiles_midi_send_stop(void) {
    send1(0xFCu);
}

void tiles_midi_send_sysex(tiles_midi_port_t port, const uint8_t *data, uint32_t len) {
    /* USB only: DIN OUT has no SysEx path (midi/din_midi_queue.h). */
    if (port == TILES_MIDI_PORT_DIN) {
        return;
    }
    if (len > SYSEX_SEND_BUF_MAX - 2u) {
        len = SYSEX_SEND_BUF_MAX - 2u;
    }
    uint8_t msg[SYSEX_SEND_BUF_MAX];
    msg[0] = 0xF0u;
    for (uint32_t i = 0; i < len; i++) {
        msg[1u + i] = data[i];
    }
    msg[1u + len] = 0xF7u;
    uint8_t cable = port == TILES_MIDI_PORT_DAW ? TILES_USB_MIDI_CABLE_DAW : TILES_USB_MIDI_CABLE_MAIN;
    usb_write(cable, "send_sysex", msg, len + 2u);
}
