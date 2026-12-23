#pragma once

/* Pico 2 GPIO map and bus/device addresses, per board: Rev A0 (the
 * pre-production units; docs/hardware/sentia_tiles_board_map_v1.json) or,
 * built with TILES_BOARD_FIRST_EDITION, the First Edition
 * (docs/hardware/first-edition.md, sentia_tiles_board_map_first_edition.json).
 * A transcription: change those first. */

#include <stdint.h>

#ifndef TILES_BOARD_FIRST_EDITION
#define TILES_BOARD_FIRST_EDITION 0
#endif

/* ---- DIN MIDI --------------------------------------------------------- */

#define TILES_GPIO_DIN_MIDI_OUT_A 0u    /* drive high before enabling MIDI OUT */
#define TILES_GPIO_DIN_MIDI_IN_RX 1u
#define TILES_GPIO_DIN_MIDI_OUT_B 2u    /* drive high before enabling MIDI OUT */

/* ---- Pad LEDs / underglow --------------------------------------------- */

#define TILES_GPIO_PAD_LED_DATA 3u      /* boot: low */
#define TILES_GPIO_UNDERGLOW_DATA 8u    /* boot: low */

/* ---- I2C buses ---------------------------------------------------------
 * I2C0: Hall muxes + touch controllers.
 * I2C1: haptic PWM controllers + LED mux controller.
 */

#define TILES_GPIO_I2C0_SDA 4u
#define TILES_GPIO_I2C0_SCL 5u
#define TILES_GPIO_I2C1_SDA 6u
#define TILES_GPIO_I2C1_SCL 7u

#define TILES_I2C_DETECT_HZ 100000u
#define TILES_I2C_RUN_HZ 400000u

/* ---- CV / gate (DAC80502 over SPI) ------------------------------------- */

#define TILES_GPIO_DAC_SCLK 10u
#define TILES_GPIO_DAC_MOSI 11u
#define TILES_GPIO_GATE_PWM 12u         /* boot: low */
#define TILES_GPIO_DAC_SYNC_N 13u       /* active-low chip select; boot: high (deselected) */

#if TILES_BOARD_FIRST_EDITION
/* ---- First Edition: the controls, the stereo out ------------------------
 * The five keys, the encoder's push, the wheel's click and the jack sense
 * are on the TCA9555 (TILES_I2C1_ADDR_KEYS_TCA9555, port 0). */

#define TILES_BOARD_NAME "first-edition"
#define TILES_GPIO_SHIFT_A 14u   /* the encoder's phases (PIO, B the next GPIO) */
#define TILES_GPIO_SCROLL_A 16u  /* the wheel's phases (B the next GPIO); not read */
#define TILES_GPIO_I2S_DIN 9u
#define TILES_GPIO_I2S_BCK 18u   /* LRCK the next GPIO */
#define TILES_GPIO_I2S_LRCK 19u
#define TILES_GPIO_DAC_XSMT 28u  /* DAC mute + amp enable: low = off; hardware pull-down */
#define TILES_GPIO_VOLUME_ADC 27u
#define TILES_VOLUME_ADC_CHANNEL 1u

/* Port 0 bits (active low; INT not wired: read once a pass). "-" is the
 * left key, SW1, on the net named BTN_PLUS_LED; "+" is SW2. */
#define TILES_KEYS_BIT_MINUS 1u
#define TILES_KEYS_BIT_PLUS 0u
#define TILES_KEYS_BIT_TRIANGLE 2u
#define TILES_KEYS_BIT_DIAMOND 3u
#define TILES_KEYS_BIT_SENTIA 4u  /* the square key */
#define TILES_KEYS_BIT_SHIFT 5u   /* the encoder's push (net BTN_CIRCLE_LED) */
#define TILES_KEYS_BIT_WHEEL 6u   /* not read */
#define TILES_KEYS_BIT_JACK 7u    /* the phones jack's switched contact; polarity to verify */
#else
#define TILES_BOARD_NAME "rev-a0"
/* ---- Function buttons (active low, hardware pullups) ------------------- */

#define TILES_GPIO_SW6_CIRCLE 14u
#define TILES_GPIO_SW5_SQUARE 15u
#define TILES_GPIO_SW3_TRIANGLE 16u
#define TILES_GPIO_SW4_DIAMOND 17u
#define TILES_GPIO_SW2_RIGHT_CAPSULE 18u
#define TILES_GPIO_SW1_LEFT_CAPSULE 19u
#endif

/* ---- Hazard / status pins ----------------------------------------------- */

/* PCA9685 shared OE (pin 23 on both chips, active low; netlist NET_25), not
 * an address strap. Only a 10k pull-up on the net. High-Z at boot (outputs
 * off) until board_pca9685_enable_outputs(), which must run only once every
 * channel is configured. */
#define TILES_GPIO_PCA9685_OE 20u

#define TILES_GPIO_TOUCH_IRQ_N 21u      /* shared MPR121 IRQ, active low */

/* TPS2121 ST power-source status. Low means external 12V (IN2) is
 * selected; high means USB (IN1) or the mux output is high-impedance. */
#define TILES_GPIO_POWER_SOURCE_STATUS 22u

/* ---- Pedal --------------------------------------------------------------- */

#define TILES_GPIO_PEDAL_ADC 26u
#define TILES_PEDAL_ADC_CHANNEL 0u

#if !TILES_BOARD_FIRST_EDITION
/* ---- Unused pins (input, no pull) ---------------------------------------- */

#define TILES_GPIO_UNUSED_9 9u
#define TILES_GPIO_UNUSED_27 27u
#define TILES_GPIO_UNUSED_28 28u
#endif

/* ---- I2C0 device addresses (Hall muxes + touch) -------------------------- */

#define TILES_I2C0_ADDR_HALL_MUX1 0x70u
#define TILES_I2C0_ADDR_HALL_MUX2 0x71u
#define TILES_I2C0_ADDR_HALL_MUX3 0x72u

/* All 24 TMAG5273A1 sensors share this address behind their mux channel;
 * only one mux channel across all three muxes may be enabled at a time. */
#define TILES_I2C0_ADDR_HALL_SENSOR 0x35u

#define TILES_I2C0_ADDR_TOUCH1 0x5Au
#define TILES_I2C0_ADDR_TOUCH2 0x5Bu

/* ---- I2C1 device addresses (haptics + LED mux control) -------------------- */

/* 0x40/0x41, not the 0x60/0x61 first documented: the flying-probe netlist
 * shows A1-A5 grounded on both chips and only U_HAPTIC2's A0 high.
 * Confirmed on hardware 2026-08-21. */
#define TILES_I2C1_ADDR_HAPTIC_PCA9685_1 0x40u
#define TILES_I2C1_ADDR_HAPTIC_PCA9685_2 0x41u
#define TILES_I2C1_ADDR_LED_MUX_TCA9554 0x20u
#define TILES_I2C1_ADDR_KEYS_TCA9555 0x21u /* First Edition only */

/* ---- Counts ---------------------------------------------------------------- */

#define TILES_NUM_PADS 24u
#define TILES_NUM_HALL_MUXES 3u
#define TILES_NUM_TOUCH_CONTROLLERS 2u
#define TILES_NUM_HAPTIC_PWM_CONTROLLERS 2u
#define TILES_NUM_LED_MUXES 3u
#define TILES_NUM_FUNCTION_BUTTONS 6u /* the First Edition's sixth is the encoder's push, unlit */
/* Underglow pixels: the First Edition adds the shift light after the four. */
#if TILES_BOARD_FIRST_EDITION
#define TILES_NUM_UNDERGLOW_CHAIN_PIXELS 5u
#else
#define TILES_NUM_UNDERGLOW_CHAIN_PIXELS 4u
#endif
