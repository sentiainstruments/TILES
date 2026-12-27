#include "din_midi_queue.h"

#include "usb_midi_packet.h"

#include <stddef.h>

/* Ring indices are volatile and advanced only by their one owner (see the
 * header). The compiler barrier stops buffer accesses moving across the
 * index publish/check (volatile only orders volatile accesses). Single
 * core, so no hardware fence. */
#define DIN_COMPILER_BARRIER() __asm__ volatile("" ::: "memory")

#define TX_MASK (TILES_DIN_TX_RING_SIZE - 1u)
#define RT_MASK (TILES_DIN_TX_RT_RING_SIZE - 1u)
#define RX_MASK (TILES_DIN_RX_RING_SIZE - 1u)

static uint8_t s_tx_buf[TILES_DIN_TX_RING_SIZE];
static volatile uint16_t s_tx_head; /* written by main */
static volatile uint16_t s_tx_tail; /* written by ISR */

static uint8_t s_rt_buf[TILES_DIN_TX_RT_RING_SIZE];
static volatile uint16_t s_rt_head;
static volatile uint16_t s_rt_tail;

static uint8_t s_rx_buf[TILES_DIN_RX_RING_SIZE];
static volatile uint16_t s_rx_head; /* written by ISR */
static volatile uint16_t s_rx_tail; /* written by main */
static volatile bool s_rx_overflow;

static uint32_t s_tx_dropped;

/* Running status (DIN only; USB packets carry full status), applied as
 * wire bytes are queued. s_last_wire_status: 0 = none. Nothing reaching
 * tx_push() can cancel it. */
static uint8_t s_last_wire_status;

/* TILES's notes and CCs while a SysEx from the computer is on the wire:
 * length, then the message. */
#define HELD_MAX 32u
static uint8_t s_held[HELD_MAX][4];
static uint8_t s_held_count;
static bool s_sysex_open;
/* Bytes the computer sends one to a packet, outside a SysEx. */
static tiles_usb_midi_collector_t s_singles;

/* ---- coalescing slots ----
 * One per (channel, continuous kind); `dirty` = a value waits to go out.
 * Main context only. */
typedef enum {
    KIND_PITCH_BEND = 0,
    KIND_CHANNEL_PRESSURE,
    KIND_CC_MOD,        /* CC1  */
    KIND_CC_EXPRESSION, /* CC11 */
    KIND_CC_SLIDE,      /* CC74, MPE's Y dimension */
    KIND_COUNT
} continuous_kind_t;

#define NUM_CHANNELS 16u
#define NUM_SLOTS (NUM_CHANNELS * (uint8_t)KIND_COUNT)

typedef struct {
    uint8_t d1;
    uint8_t d2;
    bool dirty;
} slot_t;

static slot_t s_slots[NUM_CHANNELS][KIND_COUNT];
static uint8_t s_scan_pos;
/* Dirty slot count, so service() can return at once when nothing waits
 * instead of scanning all 80 slots. */
static uint8_t s_dirty_count;

void tiles_din_queue_init(void) {
    s_tx_head = 0u;
    s_tx_tail = 0u;
    s_rt_head = 0u;
    s_rt_tail = 0u;
    s_rx_head = 0u;
    s_rx_tail = 0u;
    s_rx_overflow = false;
    s_tx_dropped = 0u;
    s_scan_pos = 0u;
    s_dirty_count = 0u;
    s_last_wire_status = 0u;
    s_held_count = 0u;
    s_sysex_open = false;
    s_singles = (tiles_usb_midi_collector_t){0};
    for (uint8_t c = 0u; c < NUM_CHANNELS; c++) {
        for (uint8_t k = 0u; k < (uint8_t)KIND_COUNT; k++) {
            s_slots[c][k].dirty = false;
        }
    }
}

/* ---- TX ring (producer: main) ---- */

static uint16_t tx_count(void) {
    return (uint16_t)((s_tx_head - s_tx_tail) & TX_MASK);
}

static uint16_t tx_free(void) {
    /* One slot stays empty, so head == tail means empty. */
    return (uint16_t)(TILES_DIN_TX_RING_SIZE - 1u - tx_count());
}

/* All bytes or none (a drop is counted). The head is published once, after
 * the last byte, so the consumer never sees half a message. */
static bool tx_write(const uint8_t *bytes, uint8_t n) {
    if (tx_free() < n) {
        s_tx_dropped++;
        return false;
    }
    uint16_t head = s_tx_head;
    for (uint8_t i = 0u; i < n; i++) {
        s_tx_buf[(head + i) & TX_MASK] = bytes[i];
    }
    DIN_COMPILER_BARRIER();
    s_tx_head = (uint16_t)((head + n) & TX_MASK);
    return true;
}

/* Running status; see s_last_wire_status. */
static bool tx_push(const uint8_t *msg, uint8_t len) {
    bool compress = len > 1u && msg[0] == s_last_wire_status;
    const uint8_t *bytes = compress ? &msg[1] : msg;
    uint8_t n = compress ? (uint8_t)(len - 1u) : len;
    if (!tx_write(bytes, n)) {
        return false;
    }
    s_last_wire_status = msg[0]; /* only on success; a drop leaves it unchanged */
    return true;
}

static bool rt_push(uint8_t byte) {
    uint16_t head = s_rt_head;
    uint16_t next = (uint16_t)((head + 1u) & RT_MASK);
    if (next == s_rt_tail) {
        return false; /* full: drop the Real-Time byte, never block */
    }
    s_rt_buf[head] = byte;
    DIN_COMPILER_BARRIER();
    s_rt_head = next;
    return true;
}

/* ---- message classification ---- */

static bool classify_continuous(const uint8_t *msg, uint8_t len, continuous_kind_t *kind) {
    uint8_t type = (uint8_t)(msg[0] & 0xF0u);
    if (type == 0xE0u && len == 3u) {
        *kind = KIND_PITCH_BEND;
        return true;
    }
    if (type == 0xD0u && len == 2u) {
        *kind = KIND_CHANNEL_PRESSURE;
        return true;
    }
    if (type == 0xB0u && len == 3u) {
        switch (msg[1]) {
        case 1u:
            *kind = KIND_CC_MOD;
            return true;
        case 11u:
            *kind = KIND_CC_EXPRESSION;
            return true;
        case 74u:
            *kind = KIND_CC_SLIDE;
            return true;
        default:
            break;
        }
    }
    return false;
}

/* Builds the wire message for one slot into out[]; returns its length. */
static uint8_t slot_to_message(uint8_t channel, continuous_kind_t kind, const slot_t *s, uint8_t out[3]) {
    switch (kind) {
    case KIND_PITCH_BEND:
        out[0] = (uint8_t)(0xE0u | channel);
        out[1] = s->d1;
        out[2] = s->d2;
        return 3u;
    case KIND_CHANNEL_PRESSURE:
        out[0] = (uint8_t)(0xD0u | channel);
        out[1] = s->d1;
        return 2u;
    case KIND_CC_MOD:
        out[0] = (uint8_t)(0xB0u | channel);
        out[1] = 1u;
        out[2] = s->d1;
        return 3u;
    case KIND_CC_EXPRESSION:
        out[0] = (uint8_t)(0xB0u | channel);
        out[1] = 11u;
        out[2] = s->d1;
        return 3u;
    case KIND_CC_SLIDE:
    default:
        out[0] = (uint8_t)(0xB0u | channel);
        out[1] = 74u;
        out[2] = s->d1;
        return 3u;
    }
}

/* Pushes one slot's pending value if it fits; otherwise it stays dirty
 * and waits (never counted as dropped). */
static bool flush_slot(uint8_t channel, uint8_t kind) {
    slot_t *s = &s_slots[channel][kind];
    if (!s->dirty) {
        return false;
    }
    uint8_t msg[3];
    uint8_t len = slot_to_message(channel, (continuous_kind_t)kind, s, msg);
    /* No size pre-check: tx_push() decides, since running status can make the
     * message shorter than `len`. */
    if (!tx_push(msg, len)) {
        return false; /* try again next scan */
    }
    s->dirty = false;
    s_dirty_count--;
    return true;
}

static void flush_channel(uint8_t channel) {
    for (uint8_t k = 0u; k < (uint8_t)KIND_COUNT; k++) {
        (void)flush_slot(channel, k);
    }
}

bool tiles_din_queue_push_message(const uint8_t *msg, uint8_t len) {
    if (msg == NULL || len == 0u) {
        return false;
    }
    uint8_t status = msg[0];

    if (status >= 0xF8u) {
        return len == 1u && rt_push(status);
    }
    if (status < 0x80u || status >= 0xF0u || len > 3u) {
        return false; /* SysEx / System Common / malformed: not handled here */
    }

    uint8_t channel = (uint8_t)(status & 0x0Fu);
    continuous_kind_t kind;
    if (classify_continuous(msg, len, &kind)) {
        slot_t *s = &s_slots[channel][kind];
        /* CCs keep their value in d1; other kinds keep d1/d2 as sent. */
        if ((status & 0xF0u) == 0xB0u) {
            s->d1 = msg[2];
            s->d2 = 0u;
        } else {
            s->d1 = msg[1];
            s->d2 = (len == 3u) ? msg[2] : 0u;
        }
        if (!s->dirty) {
            s->dirty = true;
            s_dirty_count++;
        }
        return true;
    }

    if (s_sysex_open) {
        if (s_held_count < HELD_MAX) {
            uint8_t *held = s_held[s_held_count++];
            held[0] = len;
            for (uint8_t i = 0u; i < len; i++) {
                held[1u + i] = msg[i];
            }
            return true;
        }
        tiles_din_queue_end_sysex();
    }
    /* Reliable: this channel's pending values go first. */
    flush_channel(channel);
    return tx_push(msg, len);
}

/* ---- the computer's messages ---- */

/* System Common and pieces of SysEx: as they are, and no running status after. */
static void push_raw(const uint8_t *bytes, uint8_t n) {
    (void)tx_write(bytes, n);
    s_last_wire_status = 0u;
}

bool tiles_din_queue_sysex_open(void) {
    return s_sysex_open;
}

void tiles_din_queue_end_sysex(void) {
    if (!s_sysex_open) {
        return;
    }
    static const uint8_t end = 0xF7u;
    push_raw(&end, 1u);
    s_sysex_open = false;
    uint8_t held = s_held_count;
    s_held_count = 0u;
    for (uint8_t i = 0u; i < held; i++) {
        (void)tiles_din_queue_push_message(&s_held[i][1], s_held[i][0]);
    }
}

/* A packet that holds a whole message or a piece of a SysEx. */
static void push_whole(const uint8_t packet[4]) {
    uint8_t cin = packet[0] & 0x0Fu, first = packet[1];
    uint8_t n = tiles_usb_midi_cin_length(cin);
    bool sysex = cin >= 0x4u && cin <= 0x7u && !(cin == 0x5u && first == 0xF6u);
    bool ends = sysex && cin != 0x4u;
    if (n == 0u) {
        return;
    }
    if (!sysex || first == 0xF0u) {
        tiles_din_queue_end_sysex(); /* the one before was abandoned */
    }
    /* A status byte only where one belongs, or the packet is dropped. */
    bool well = sysex || (cin >= 0x8u ? first >> 4 == cin : first >= 0xF0u);
    for (uint8_t i = 0u; i < n; i++) {
        bool may = i == 0u && (!sysex || first == 0xF0u);
        may = may || (ends && i == n - 1u && packet[1u + i] == 0xF7u);
        well = well && (packet[1u + i] < 0x80u || may);
    }
    if (!well) {
        return;
    }
    if (cin >= 0x8u) {
        (void)tiles_din_queue_push_message(&packet[1], n);
    } else if (!sysex) {
        push_raw(&packet[1], n);
    } else if (s_sysex_open || first == 0xF0u) { /* else its start was lost, or it was cut */
        s_sysex_open = true;
        push_raw(&packet[1], ends ? (uint8_t)(n - 1u) : n);
        if (ends) {
            tiles_din_queue_end_sysex();
        }
    }
}

bool tiles_din_queue_push_packet(const uint8_t packet[4]) {
    uint8_t first = packet[1];
    bool single = (packet[0] & 0x0Fu) == 0xFu;
    if (single && first >= 0xF8u) {
        return rt_push(first);
    }
    if (tx_count() > TILES_DIN_TX_COMPUTER_BYTES) {
        return false;
    }
    if (!single) {
        s_singles.status = 0u;
        push_whole(packet);
        return true;
    }
    /* One byte alone: macOS sends what's left of a SysEx's chunk so. */
    uint8_t whole[4];
    if (s_sysex_open && first < 0x80u) {
        push_raw(&first, 1u);
    } else if (s_sysex_open && first == 0xF7u) {
        tiles_din_queue_end_sysex();
    } else if (tiles_usb_midi_collect(&s_singles, 0u, first, whole)) {
        push_whole(whole);
    }
    return true;
}

bool tiles_din_queue_service(void) {
    if (s_sysex_open || s_dirty_count == 0u || tx_count() > TILES_DIN_TX_FLUSH_THRESHOLD_BYTES) {
        return false;
    }
    bool queued = false;
    /* Visit each slot at most once per call, resuming where the last call
     * stopped so a busy channel can't starve the rest. Stop once the ring is
     * no longer shallow. */
    uint8_t start = s_scan_pos;
    for (uint8_t n = 0u; n < NUM_SLOTS; n++) {
        if (tx_count() > TILES_DIN_TX_FLUSH_THRESHOLD_BYTES) {
            break;
        }
        uint8_t pos = (uint8_t)((start + n) % NUM_SLOTS);
        uint8_t channel = (uint8_t)(pos / (uint8_t)KIND_COUNT);
        uint8_t kind = (uint8_t)(pos % (uint8_t)KIND_COUNT);
        if (flush_slot(channel, kind)) {
            queued = true;
            s_scan_pos = (uint8_t)((pos + 1u) % NUM_SLOTS);
        }
    }
    return queued;
}

/* ---- TX consumer (interrupt) ---- */

bool tiles_din_queue_pop_tx_byte(uint8_t *out) {
    uint16_t rt_tail = s_rt_tail;
    if (rt_tail != s_rt_head) {
        DIN_COMPILER_BARRIER();
        *out = s_rt_buf[rt_tail];
        DIN_COMPILER_BARRIER();
        s_rt_tail = (uint16_t)((rt_tail + 1u) & RT_MASK);
        return true;
    }
    uint16_t tail = s_tx_tail;
    if (tail != s_tx_head) {
        DIN_COMPILER_BARRIER();
        *out = s_tx_buf[tail];
        DIN_COMPILER_BARRIER();
        s_tx_tail = (uint16_t)((tail + 1u) & TX_MASK);
        return true;
    }
    return false;
}

bool tiles_din_queue_tx_has_data(void) {
    return s_rt_tail != s_rt_head || s_tx_tail != s_tx_head;
}

uint32_t tiles_din_queue_tx_pending_bytes(void) {
    return (uint32_t)tx_count() + (uint32_t)((s_rt_head - s_rt_tail) & RT_MASK);
}

uint32_t tiles_din_queue_tx_dropped(void) {
    return s_tx_dropped;
}

/* ---- RX ---- */

bool tiles_din_queue_rx_push(uint8_t byte) {
    uint16_t head = s_rx_head;
    uint16_t next = (uint16_t)((head + 1u) & RX_MASK);
    if (next == s_rx_tail) {
        s_rx_overflow = true;
        return false;
    }
    s_rx_buf[head] = byte;
    DIN_COMPILER_BARRIER();
    s_rx_head = next;
    return true;
}

bool tiles_din_queue_rx_pop(uint8_t *out) {
    uint16_t tail = s_rx_tail;
    if (tail == s_rx_head) {
        return false;
    }
    DIN_COMPILER_BARRIER();
    *out = s_rx_buf[tail];
    DIN_COMPILER_BARRIER();
    s_rx_tail = (uint16_t)((tail + 1u) & RX_MASK);
    return true;
}

void tiles_din_queue_rx_flag_loss(void) {
    s_rx_overflow = true;
}

bool tiles_din_queue_rx_take_overflow(void) {
    bool was = s_rx_overflow;
    s_rx_overflow = false;
    return was;
}
