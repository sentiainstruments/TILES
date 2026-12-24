#include "quadrature.h"

#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "quadrature.pio.h"

/* Gray-code steps: previous state << 2 | new state -> -1, 0 or +1 (a jump
 * of two, a missed edge, counts nothing). */
static const int8_t k_step[16] = {0, +1, -1, 0, -1, 0, 0, +1, +1, 0, 0, -1, 0, -1, +1, 0};

bool tiles_quadrature_init(tiles_quadrature_t *q, uint pin_a, uint8_t quarters_per_detent, int8_t sign) {
    uint offset;
    if (!pio_claim_free_sm_and_add_program_for_gpio_range(&tiles_quadrature_program, &q->pio, &q->sm, &offset, pin_a,
                                                          2u, true)) {
        return false;
    }
    pio_sm_config c = tiles_quadrature_program_get_default_config(offset);
    sm_config_set_in_pins(&c, pin_a);
    sm_config_set_in_shift(&c, false, false, 32u);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / 20000.0f); /* a sample every 0.2 ms: few of a contact's bounces */
    pio_sm_set_consecutive_pindirs(q->pio, q->sm, pin_a, 2u, false);
    pio_sm_init(q->pio, q->sm, offset + tiles_quadrature_wrap_target, &c);
    /* X starts as the pins are (read as plain inputs: PIO reads them
     * without owning them), so the first change is a real one. */
    uint8_t now = (uint8_t)((gpio_get(pin_a) ? 1u : 0u) | (gpio_get(pin_a + 1u) ? 2u : 0u));
    pio_sm_exec(q->pio, q->sm, pio_encode_set(pio_x, now));
    q->last = now;
    q->quarters = 0;
    q->per_detent = quarters_per_detent ? quarters_per_detent : 1u;
    q->sign = sign < 0 ? -1 : 1;
    pio_sm_set_enabled(q->pio, q->sm, true);
    return true;
}

int16_t tiles_quadrature_take(tiles_quadrature_t *q) {
    if (q->pio == NULL) {
        return 0;
    }
    while (!pio_sm_is_rx_fifo_empty(q->pio, q->sm)) {
        uint8_t now = (uint8_t)(pio_sm_get(q->pio, q->sm) & 3u);
        q->quarters = (int16_t)(q->quarters + k_step[(q->last << 2) | now]);
        q->last = now;
    }
    int16_t detents = (int16_t)(q->quarters / (int16_t)q->per_detent);
    q->quarters = (int16_t)(q->quarters - detents * (int16_t)q->per_detent);
    return (int16_t)(detents * q->sign);
}
