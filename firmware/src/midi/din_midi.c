#include "din_midi.h"

#include "board_pins.h"
#include "din_midi_queue.h"
#include "din_midi_tx.pio.h"

#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/pio.h"
#include "hardware/uart.h"

#include "pico/time.h"

#define DIN_MIDI_BAUD 31250u
#define DIN_UART uart0
#define DIN_UART_IRQ UART0_IRQ
/* PIO cycles per bit in din_midi_tx.pio. */
#define DIN_TX_CYCLES_PER_BIT 8u

static bool s_ready;
static PIO s_pio;
static uint s_sm;
static uint s_offset;
static tiles_din_midi_trs_type_t s_type;

/* Active Sensing (0xFE): standard for DIN transmitters. Sent whenever the
 * line has been idle, at least every 300 ms, so a receiver can tell a dead
 * link (cable pulled, board crashed mid-note) from silence and release its
 * notes. Optional for receivers, so harmless to ones that ignore it. Not
 * sent on USB, where the host knows the connection state. */
#define DIN_ACTIVE_SENSE_INTERVAL_MS 250u /* under the spec's 300 ms, with margin for loop jitter */
static uint32_t s_din_last_activity_ms;

static void din_note_activity(uint32_t now_ms) {
    s_din_last_activity_ms = now_ms;
}

/* The GPIO carrying data for a TRS type (why Type A = GP0: din_midi.h). */
static uint signal_gpio(tiles_din_midi_trs_type_t type) {
    return (type == TILES_DIN_MIDI_TRS_TYPE_B) ? TILES_GPIO_DIN_MIDI_OUT_B : TILES_GPIO_DIN_MIDI_OUT_A;
}

/* ---- TX: interrupt-fed PIO transmitter ---- */

static void tx_irq_source(bool enabled) {
    pio_set_irqn_source_enabled(s_pio, 0, pio_get_tx_fifo_not_full_interrupt_source(s_sm), enabled);
}

/* Runs while the PIO TX FIFO has room, moving bytes from the queue. When
 * the queue is empty it disables its own (level-triggered) source; the
 * has_data re-check catches a byte queued between "empty" and the disable. */
static void din_tx_irq_handler(void) {
    while (!pio_sm_is_tx_fifo_full(s_pio, s_sm)) {
        uint8_t byte;
        if (!tiles_din_queue_pop_tx_byte(&byte)) {
            tx_irq_source(false);
            if (tiles_din_queue_tx_has_data()) {
                tx_irq_source(true);
            }
            return;
        }
        pio_sm_put(s_pio, s_sm, (uint32_t)byte);
    }
}

/* Points the transmitter at `type`'s GPIO and parks the other high. Order
 * matters: no current flows while both lines are equal, so the pin taken
 * over is driven high via SIO first and handed to PIO already high, and
 * the released pin ends SIO-high. Neither line is ever pulled low, so the
 * receiver never sees a false start bit. */
static void tx_configure_type(tiles_din_midi_trs_type_t type) {
    uint signal = signal_gpio(type);
    uint idle = signal_gpio(type == TILES_DIN_MIDI_TRS_TYPE_A ? TILES_DIN_MIDI_TRS_TYPE_B : TILES_DIN_MIDI_TRS_TYPE_A);

    pio_sm_set_enabled(s_pio, s_sm, false);
    pio_sm_clear_fifos(s_pio, s_sm);

    gpio_put(idle, 1);
    gpio_set_dir(idle, GPIO_OUT);
    gpio_set_function(idle, GPIO_FUNC_SIO);
    gpio_put(signal, 1);
    gpio_set_dir(signal, GPIO_OUT);

    /* Same order as Raspberry Pi's uart_tx example: level and direction first
     * (the pin reaches PIO high), then the state machine config. */
    pio_sm_set_pins_with_mask(s_pio, s_sm, 1u << signal, 1u << signal);
    pio_sm_set_pindirs_with_mask(s_pio, s_sm, 1u << signal, 1u << signal);
    pio_gpio_init(s_pio, signal);

    pio_sm_config c = din_uart_tx_program_get_default_config(s_offset);
    sm_config_set_out_pins(&c, signal, 1);
    sm_config_set_sideset_pins(&c, signal);
    /* LSB first, no autopull (the program's `pull` fetches each byte). */
    sm_config_set_out_shift(&c, true, false, 32);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (float)(DIN_TX_CYCLES_PER_BIT * DIN_MIDI_BAUD));
    pio_sm_init(s_pio, s_sm, s_offset, &c);
    pio_sm_set_enabled(s_pio, s_sm, true);
    s_type = type;
}

/* ---- RX: UART0 RX interrupt into a ring ---- */

static void din_uart_irq_handler(void) {
    uart_hw_t *hw = uart_get_hw(DIN_UART);
    while (uart_is_readable(DIN_UART)) {
        uint32_t dr = hw->dr;
        if ((dr & (UART_UARTDR_OE_BITS | UART_UARTDR_BE_BITS | UART_UARTDR_PE_BITS | UART_UARTDR_FE_BITS)) != 0u) {
            /* Framing error / break / overrun: drop the byte and flag the gap. */
            tiles_din_queue_rx_flag_loss();
            continue;
        }
        (void)tiles_din_queue_rx_push((uint8_t)(dr & 0xFFu));
    }
}

bool tiles_din_midi_init(void) {
    s_ready = false;
    tiles_din_queue_init();

    /* Any PIO block with a free state machine and room will do (the SK6805
     * chains use some of pio0). The program must reach GP0..GP2. */
    if (!pio_claim_free_sm_and_add_program_for_gpio_range(&din_uart_tx_program, &s_pio, &s_sm, &s_offset,
                                                          TILES_GPIO_DIN_MIDI_OUT_A, 3u, true)) {
        return false;
    }

    tx_configure_type(TILES_DIN_MIDI_OUT_DEFAULT_TYPE);
    int irq = pio_get_irq_num(s_pio, 0);
    irq_set_exclusive_handler((uint)irq, din_tx_irq_handler);
    irq_set_enabled((uint)irq, true);

    /* RX only. uart_init() enables TX too, but its pin function is never
     * selected, so it drives nothing. */
    uart_init(DIN_UART, DIN_MIDI_BAUD);
    gpio_set_function(TILES_GPIO_DIN_MIDI_IN_RX, GPIO_FUNC_UART);
    uart_set_hw_flow(DIN_UART, false, false);
    uart_set_format(DIN_UART, 8u, 1u, UART_PARITY_NONE);
    uart_set_fifo_enabled(DIN_UART, true);
    /* RX interrupt at 1/8 full (4 bytes), not the 1/2 default: shorter bursts
     * (a 3-byte Note-On) otherwise wait for the ~1 ms receive timeout. The
     * FIFO still gives ~10 ms of slack while interrupts are off (flash writes). */
    uart_get_hw(DIN_UART)->ifls = (0u << UART_UARTIFLS_TXIFLSEL_LSB) | (0u << UART_UARTIFLS_RXIFLSEL_LSB);
    while (uart_is_readable(DIN_UART)) {
        (void)uart_get_hw(DIN_UART)->dr; /* discard what arrived while unconfigured */
    }
    irq_set_exclusive_handler(DIN_UART_IRQ, din_uart_irq_handler);
    irq_set_enabled(DIN_UART_IRQ, true);
    uart_set_irq_enables(DIN_UART, true, false); /* RX data (+ receive timeout), no TX interrupt */

    din_note_activity(to_ms_since_boot(get_absolute_time()));
    s_ready = true;
    return true;
}

bool tiles_din_midi_is_ready(void) {
    return s_ready;
}

void tiles_din_midi_set_trs_type(tiles_din_midi_trs_type_t type) {
    if (!s_ready || type == s_type) {
        return;
    }
    tx_irq_source(false);
    tx_configure_type(type);
    if (tiles_din_queue_tx_has_data()) {
        tx_irq_source(true);
    }
}

tiles_din_midi_trs_type_t tiles_din_midi_get_trs_type(void) {
    return s_type;
}

static void tx_kick(void) {
    if (tiles_din_queue_tx_has_data()) {
        tx_irq_source(true);
    }
}

void tiles_din_midi_send(const uint8_t *msg, uint8_t len) {
    if (!s_ready) {
        return;
    }
    if (tiles_din_queue_push_message(msg, len)) {
        din_note_activity(to_ms_since_boot(get_absolute_time()));
    }
    tx_kick();
}

/* A SysEx from the computer with nothing more for this long is over. */
#define DIN_SYSEX_TIMEOUT_MS 300u
static uint32_t s_packet_ms;

bool tiles_din_midi_send_packet(const uint8_t packet[4]) {
    if (!s_ready) {
        return true;
    }
    if (!tiles_din_queue_push_packet(packet)) {
        return false;
    }
    s_packet_ms = to_ms_since_boot(get_absolute_time());
    din_note_activity(s_packet_ms);
    tx_kick();
    return true;
}

void tiles_din_midi_service(void) {
    if (!s_ready) {
        return;
    }
    uint32_t now_ms = to_ms_since_boot(get_absolute_time());
    if (tiles_din_queue_sysex_open() && now_ms - s_packet_ms >= DIN_SYSEX_TIMEOUT_MS) {
        tiles_din_queue_end_sysex();
    }
    if (tiles_din_queue_service()) {
        din_note_activity(now_ms);
    } else if ((uint32_t)(now_ms - s_din_last_activity_ms) >= DIN_ACTIVE_SENSE_INTERVAL_MS) {
        /* Can't fail for a single Real-Time byte, and a dropped one is harmless:
         * the timer isn't reset, so it retries next pass. */
        uint8_t active_sense = 0xFEu;
        if (tiles_din_queue_push_message(&active_sense, 1u)) {
            din_note_activity(now_ms);
        }
    }
    tx_kick();
}

bool tiles_din_midi_rx_read_byte(uint8_t *byte) {
    return s_ready && tiles_din_queue_rx_pop(byte);
}

bool tiles_din_midi_rx_take_loss(void) {
    return s_ready && tiles_din_queue_rx_take_overflow();
}
