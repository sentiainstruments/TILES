#pragma once

/* The drum machine's kits, for drum_synth.c only: a drum is two sines swept
 * down together, a layer of noise and metal through a filter (to the sides
 * too, with a room of its own) and a click, then drive, a second filter and
 * the grain of a coarse sample. Times are
 * decay time constants; a field left out is off. Levels are set by
 * tools/drum_kit/levels.py: every kit's beat as loud as the first's. */

#include <stdint.h>

enum { F_OFF = 0, F_LP, F_HP, F_BP, F_HP1 /* one pole */ };

typedef struct {
    float hz, ratio;         /* the first sine's pitch at rest; the second's against it */
    float tone, tone2;       /* their levels */
    float tone_ms, tone2_ms;
    float body_ms;           /* they stay up this long first */
    float sweep, sweep_ms;   /* they start this many times their pitch over it */
    float noise, metal;      /* the layer's levels */
    float up;                /* the metal's pitch, x its table */
    uint8_t from, squares;   /* which of the metal's six (0: all) */
    uint8_t bursts;          /* a clap: this many first, burst_gap apart, then the tail */
    float burst_gap, burst_ms;
    float hold_ms, noise_ms; /* the layer stays up, then falls */
    float tail;              /* its level after the bursts */
    float wide;              /* how much of it goes to the sides (0: all in the middle) */
    float room, room_ms;     /* its room: a quieter, slower fall, wide */
    uint8_t f1, f2;
    float f1_hz, f1_q, f2_hz, f2_q; /* the layer's filter; the whole drum's */
    float click, click_ms;
    float drive;             /* into a soft clip (0: clean) */
    uint8_t bits, coarse;    /* the grain: this many bits, each held 1, 2, 4 or 8 samples */
    uint8_t chokes;          /* a hit cuts this drum (1-8) */
    float gain, pan;         /* -1 left .. 1 right */
} drum_t;

/* The metal: six squares at inharmonic ratios. The last two alone are a bell.
 * In RAM (not const): read every block. */
#define METALS 6u
static float s_metal_hz[METALS] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};

static const drum_t k_kits[TILES_DRUM_SYNTH_KITS][TILES_DRUM_MODELS] = {
    [TILES_DRUM_KIT_MACHINE] = {
        {.hz = 46.0f, .tone = 1.0f, .tone_ms = 340.0f, .sweep = 2.261f, .sweep_ms = 24.0f, .click = 0.35f, .click_ms = 2.0f,
         .drive = 2.4f, .gain = 1.15f},
        {.hz = 180.0f, .ratio = 1.8333f, .tone = 0.65f, .tone2 = 0.39f, .tone_ms = 60.0f, .tone2_ms = 60.0f, .noise = 1.0f,
         .noise_ms = 150.0f, .f1 = F_HP1, .f1_hz = 1400.0f, .gain = 0.4f},
        {.noise = 0.35f, .metal = 1.0f, .up = 1.0f, .noise_ms = 42.0f, .f1 = F_HP, .f1_hz = 7000.0f, .f1_q = 0.9f,
         .gain = 0.9f, .pan = 0.15f},
        {.noise = 1.0f, .bursts = 3, .burst_gap = 10.0f, .burst_ms = 3.0f, .tail = 0.75f, .noise_ms = 190.0f, .f1 = F_BP,
         .f1_hz = 1150.0f, .f1_q = 1.3f, .gain = 2.2f},
        {.hz = 98.0f, .tone = 1.0f, .tone_ms = 280.0f, .sweep = 0.3776f, .sweep_ms = 70.0f, .click = 0.25f, .click_ms = 2.0f,
         .gain = 0.64f},
        {.hz = 470.0f, .ratio = 3.617f, .tone = 0.31f, .tone2 = 0.28f, .tone_ms = 24.0f, .tone2_ms = 7.0f, .noise = 0.25f,
         .hold_ms = 1.0f, .f1 = F_HP1, .f1_hz = 2500.0f, .gain = 1.0f},
        {.noise = 0.5f, .metal = 1.0f, .up = 1.5f, .noise_ms = 950.0f, .f1 = F_HP, .f1_hz = 5200.0f, .f1_q = 0.7f,
         .gain = 0.45f, .pan = -0.15f},
        {.hz = 70.0f, .tone = 1.0f, .tone_ms = 150.0f, .sweep = 36.14f, .sweep_ms = 28.0f, .gain = 0.6f},
    },
    /* A long round boom that shakes, a papery snare, ringing metal, a bell. */
    [TILES_DRUM_KIT_DEEP] = {
        {.hz = 49.5f, .tone = 1.0f, .tone_ms = 430.0f, .body_ms = 30.0f, .sweep = 1.5f, .sweep_ms = 7.0f, .click = 0.12f,
         .click_ms = 1.5f, .drive = 1.6f, .gain = 1.52f},
        {.hz = 238.0f, .ratio = 2.0f, .tone = 0.7f, .tone2 = 0.4f, .tone_ms = 52.0f, .tone2_ms = 30.0f, .noise = 0.8f,
         .noise_ms = 70.0f, .f1 = F_HP, .f1_hz = 1900.0f, .f1_q = 0.7f, .wide = 0.45f, .room = 0.1f, .room_ms = 150.0f,
         .drive = 0.9f, .gain = 0.741f},
        {.metal = 1.0f, .up = 1.0f, .noise_ms = 30.0f, .f1 = F_BP, .f1_hz = 7100.0f, .f1_q = 2.2f, .wide = 0.25f, .chokes = 5,
         .gain = 4.22f, .pan = 0.15f},
        {.noise = 1.0f, .bursts = 3, .burst_gap = 11.0f, .burst_ms = 3.5f, .tail = 0.6f, .noise_ms = 80.0f, .f1 = F_BP,
         .f1_hz = 950.0f, .f1_q = 1.8f, .wide = 0.35f, .room = 0.22f, .room_ms = 210.0f, .drive = 1.2f, .gain = 2.77f},
        {.metal = 1.0f, .up = 1.0f, .noise_ms = 210.0f, .f1 = F_BP, .f1_hz = 7100.0f, .f1_q = 2.2f, .wide = 0.3f, .gain = 2.83f,
         .pan = 0.15f},
        {.metal = 1.0f, .up = 1.0f, .from = 4, .squares = 2, .bursts = 1, .burst_gap = 14.0f, .burst_ms = 12.0f, .tail = 0.45f,
         .noise_ms = 130.0f, .f1 = F_BP, .f1_hz = 1000.0f, .f1_q = 0.9f, .wide = 0.12f, .drive = 0.8f, .gain = 0.912f, .pan = -0.1f},
        {.metal = 1.0f, .up = 1.0f, .noise_ms = 750.0f, .f1 = F_HP, .f1_hz = 3440.0f, .f1_q = 1.4f, .wide = 0.5f, .gain = 0.896f,
         .pan = -0.15f},
        {.hz = 84.0f, .tone = 1.0f, .tone_ms = 270.0f, .body_ms = 20.0f, .sweep = 0.3f, .sweep_ms = 90.0f, .noise = 0.2f,
         .noise_ms = 60.0f, .f1 = F_LP, .f1_hz = 700.0f, .f1_q = 0.7f, .wide = 0.8f, .room = 0.1f, .room_ms = 220.0f,
         .drive = 1.2f, .gain = 1.15f},
    },
    /* A hard knock in the chest, a cracking snare, wide hissing hats, a ride. */
    [TILES_DRUM_KIT_CLUB] = {
        {.hz = 55.0f, .ratio = 2.0f, .tone = 1.0f, .tone2 = 0.35f, .tone_ms = 130.0f, .tone2_ms = 45.0f, .body_ms = 45.0f,
         .sweep = 5.0f, .sweep_ms = 21.0f, .click = 0.7f, .click_ms = 4.0f, .drive = 2.8f, .f2 = F_LP, .f2_hz = 9000.0f,
         .f2_q = 0.6f, .gain = 1.24f},
        {.hz = 185.0f, .ratio = 1.8333f, .tone = 0.85f, .tone2 = 0.55f, .tone_ms = 62.0f, .tone2_ms = 40.0f, .sweep = 0.8f,
         .sweep_ms = 16.0f, .noise = 0.75f, .hold_ms = 12.0f, .noise_ms = 105.0f, .f1 = F_HP, .f1_hz = 3200.0f, .f1_q = 0.6f,
         .wide = 0.6f, .room = 0.12f, .room_ms = 190.0f, .drive = 1.8f, .gain = 0.554f},
        {.noise = 1.0f, .metal = 0.35f, .up = 3.3f, .noise_ms = 36.0f, .f1 = F_HP, .f1_hz = 10500.0f, .f1_q = 0.9f, .wide = 0.55f,
         .bits = 6, .chokes = 5, .gain = 0.428f, .pan = 0.15f},
        {.noise = 1.0f, .bursts = 4, .burst_gap = 9.0f, .burst_ms = 3.0f, .tail = 0.75f, .noise_ms = 85.0f, .f1 = F_BP,
         .f1_hz = 1700.0f, .f1_q = 0.8f, .wide = 0.75f, .room = 0.28f, .room_ms = 170.0f, .f2 = F_HP, .f2_hz = 800.0f,
         .f2_q = 0.7f, .drive = 1.5f, .gain = 0.994f},
        {.noise = 1.0f, .metal = 0.35f, .up = 3.3f, .hold_ms = 80.0f, .noise_ms = 150.0f, .f1 = F_HP, .f1_hz = 9500.0f,
         .f1_q = 0.9f, .wide = 0.6f, .bits = 6, .gain = 0.26f, .pan = 0.15f},
        {.hz = 500.0f, .ratio = 2.1f, .tone = 0.8f, .tone2 = 0.7f, .tone_ms = 10.0f, .tone2_ms = 6.0f, .noise = 0.3f,
         .hold_ms = 1.0f, .f1 = F_BP, .f1_hz = 2600.0f, .f1_q = 0.8f, .room = 0.12f, .room_ms = 90.0f, .drive = 3.0f, .f2 = F_HP,
         .f2_hz = 350.0f, .f2_q = 0.7f, .gain = 0.688f, .pan = -0.1f},
        {.hz = 3150.0f, .ratio = 1.47f, .tone = 0.16f, .tone2 = 0.1f, .tone_ms = 330.0f, .tone2_ms = 220.0f, .noise = 0.35f,
         .metal = 0.8f, .up = 2.6f, .bursts = 1, .burst_gap = 20.0f, .burst_ms = 16.0f, .tail = 0.35f, .noise_ms = 480.0f,
         .f1 = F_HP, .f1_hz = 7000.0f, .f1_q = 0.8f, .wide = 0.6f, .bits = 6, .gain = 0.922f, .pan = -0.15f},
        {.hz = 98.0f, .ratio = 1.5f, .tone = 1.0f, .tone2 = 0.5f, .tone_ms = 180.0f, .tone2_ms = 130.0f, .body_ms = 15.0f,
         .sweep = 1.0f, .sweep_ms = 75.0f, .noise = 0.4f, .noise_ms = 26.0f, .f1 = F_BP, .f1_hz = 1800.0f, .f1_q = 0.7f,
         .wide = 0.5f, .room = 0.08f, .room_ms = 170.0f, .drive = 1.8f, .gain = 1.03f},
    },
    /* Small coarse samples, shut off early: thwack, crunch, a tambourine. Dry. */
    [TILES_DRUM_KIT_CRISP] = {
        {.hz = 60.0f, .ratio = 2.9f, .tone = 1.0f, .tone2 = 0.5f, .tone_ms = 40.0f, .tone2_ms = 16.0f, .body_ms = 75.0f,
         .sweep = 1.6f, .sweep_ms = 8.0f, .click = 0.7f, .click_ms = 5.0f, .drive = 3.5f, .f2 = F_LP, .f2_hz = 6500.0f,
         .f2_q = 0.7f, .bits = 7, .coarse = 2, .gain = 1.21f},
        {.hz = 225.0f, .ratio = 1.72f, .tone = 0.9f, .tone2 = 0.5f, .tone_ms = 30.0f, .tone2_ms = 22.0f, .body_ms = 25.0f,
         .sweep = 0.3f, .sweep_ms = 8.0f, .noise = 1.2f, .hold_ms = 75.0f, .noise_ms = 18.0f, .f1 = F_BP, .f1_hz = 3300.0f,
         .f1_q = 0.6f, .wide = 0.15f, .drive = 2.2f, .bits = 6, .coarse = 2, .gain = 0.674f},
        {.noise = 1.0f, .metal = 0.6f, .up = 1.9f, .hold_ms = 22.0f, .noise_ms = 7.0f, .f1 = F_BP, .f1_hz = 5200.0f, .f1_q = 0.8f,
         .drive = 1.5f, .bits = 5, .coarse = 4, .chokes = 5, .gain = 0.733f, .pan = 0.15f},
        {.noise = 1.0f, .bursts = 3, .burst_gap = 8.5f, .burst_ms = 4.0f, .tail = 0.9f, .noise_ms = 30.0f, .f1 = F_BP,
         .f1_hz = 2300.0f, .f1_q = 1.0f, .wide = 0.15f, .drive = 2.0f, .bits = 6, .coarse = 2, .gain = 1.24f},
        {.noise = 1.0f, .metal = 0.6f, .up = 1.9f, .hold_ms = 150.0f, .noise_ms = 28.0f, .f1 = F_BP, .f1_hz = 5200.0f,
         .f1_q = 0.8f, .drive = 1.5f, .bits = 5, .coarse = 4, .gain = 0.565f, .pan = 0.15f},
        {.metal = 1.0f, .up = 1.04f, .from = 4, .squares = 2, .hold_ms = 35.0f, .noise_ms = 22.0f, .f1 = F_BP, .f1_hz = 3200.0f,
         .f1_q = 0.9f, .bits = 6, .coarse = 2, .gain = 0.509f, .pan = -0.1f},
        {.noise = 0.35f, .metal = 1.0f, .up = 6.3f, .bursts = 2, .burst_gap = 24.0f, .burst_ms = 9.0f, .tail = 0.8f,
         .noise_ms = 60.0f, .f1 = F_HP, .f1_hz = 6500.0f, .f1_q = 1.2f, .wide = 0.2f, .bits = 6, .coarse = 2, .gain = 0.948f,
         .pan = -0.15f},
        {.hz = 138.0f, .ratio = 1.59f, .tone = 1.0f, .tone2 = 0.4f, .tone_ms = 45.0f, .tone2_ms = 25.0f, .body_ms = 70.0f,
         .sweep = 0.4f, .sweep_ms = 25.0f, .noise = 0.4f, .noise_ms = 18.0f, .f1 = F_BP, .f1_hz = 2400.0f, .f1_q = 0.7f,
         .drive = 2.4f, .bits = 7, .coarse = 2, .gain = 1.06f},
    },
    /* A played kit in a room: a thud, a low fat snare, dark hats, a shaker, a
     * hand drum. */
    [TILES_DRUM_KIT_STUDIO] = {
        {.hz = 57.0f, .ratio = 1.59f, .tone = 1.0f, .tone2 = 0.5f, .tone_ms = 95.0f, .tone2_ms = 45.0f, .body_ms = 40.0f,
         .sweep = 0.5f, .sweep_ms = 16.0f, .noise = 0.6f, .noise_ms = 11.0f, .f1 = F_BP, .f1_hz = 2100.0f, .f1_q = 0.6f,
         .wide = 0.4f, .room = 0.12f, .room_ms = 130.0f, .drive = 4.0f, .bits = 9, .gain = 0.974f},
        {.hz = 142.0f, .ratio = 1.73f, .tone = 1.0f, .tone2 = 0.6f, .tone_ms = 95.0f, .tone2_ms = 70.0f, .sweep = 0.25f,
         .sweep_ms = 18.0f, .noise = 0.9f, .hold_ms = 25.0f, .noise_ms = 95.0f, .f1 = F_HP, .f1_hz = 650.0f, .f1_q = 0.6f,
         .wide = 0.55f, .room = 0.3f, .room_ms = 230.0f, .f2 = F_LP, .f2_hz = 6500.0f, .f2_q = 0.7f, .drive = 1.8f, .bits = 9,
         .gain = 0.764f},
        {.noise = 1.0f, .metal = 0.7f, .up = 1.55f, .bursts = 1, .burst_gap = 6.0f, .burst_ms = 5.0f, .tail = 0.45f,
         .noise_ms = 48.0f, .f1 = F_BP, .f1_hz = 4300.0f, .f1_q = 0.55f, .wide = 0.45f, .f2 = F_HP, .f2_hz = 2500.0f, .f2_q = 0.7f,
         .bits = 8, .chokes = 5, .gain = 1.23f, .pan = 0.2f},
        {.noise = 1.0f, .bursts = 4, .burst_gap = 14.5f, .burst_ms = 6.0f, .tail = 0.55f, .noise_ms = 60.0f, .f1 = F_BP,
         .f1_hz = 1250.0f, .f1_q = 0.6f, .wide = 0.8f, .room = 0.4f, .room_ms = 260.0f, .drive = 1.3f, .bits = 9, .gain = 1.08f},
        {.noise = 1.0f, .metal = 0.7f, .up = 1.55f, .noise_ms = 270.0f, .f1 = F_BP, .f1_hz = 4700.0f, .f1_q = 0.55f, .wide = 0.5f,
         .f2 = F_HP, .f2_hz = 2800.0f, .f2_q = 0.7f, .bits = 8, .gain = 0.508f, .pan = 0.2f},
        {.hz = 395.0f, .ratio = 4.1f, .tone = 0.9f, .tone2 = 0.55f, .tone_ms = 18.0f, .tone2_ms = 9.0f, .noise = 0.8f,
         .hold_ms = 1.0f, .noise_ms = 3.0f, .f1 = F_BP, .f1_hz = 2400.0f, .f1_q = 0.7f, .wide = 0.4f, .room = 0.14f,
         .room_ms = 140.0f, .drive = 1.5f, .bits = 9, .gain = 0.682f, .pan = -0.15f},
        {.noise = 1.0f, .bursts = 2, .burst_gap = 30.0f, .burst_ms = 26.0f, .tail = 0.9f, .noise_ms = 26.0f, .f1 = F_BP,
         .f1_hz = 6200.0f, .f1_q = 1.3f, .wide = 0.5f, .bits = 8, .gain = 0.826f, .pan = -0.2f},
        {.hz = 196.0f, .ratio = 2.42f, .tone = 1.0f, .tone2 = 0.35f, .tone_ms = 140.0f, .tone2_ms = 28.0f, .sweep = 0.12f,
         .sweep_ms = 30.0f, .noise = 0.8f, .noise_ms = 9.0f, .f1 = F_BP, .f1_hz = 1500.0f, .f1_q = 0.6f, .wide = 0.4f, .room = 0.1f,
         .room_ms = 150.0f, .drive = 1.4f, .bits = 9, .gain = 1.3f},
    },
    /* Everything pushed: a clipped wall of a kick, a struck pipe for a snare,
     * scorched hats, a rumble for between. */
    [TILES_DRUM_KIT_HARD] = {
        {.hz = 47.0f, .ratio = 3.0f, .tone = 1.0f, .tone2 = 0.18f, .tone_ms = 80.0f, .tone2_ms = 60.0f, .body_ms = 110.0f,
         .sweep = 8.0f, .sweep_ms = 24.0f, .click = 0.8f, .click_ms = 3.0f, .drive = 14.0f, .f2 = F_LP, .f2_hz = 5200.0f,
         .f2_q = 0.9f, .gain = 0.766f},
        {.hz = 318.0f, .ratio = 2.83f, .tone = 0.8f, .tone2 = 0.7f, .tone_ms = 55.0f, .tone2_ms = 75.0f, .sweep = 0.6f,
         .sweep_ms = 9.0f, .noise = 1.0f, .hold_ms = 35.0f, .noise_ms = 60.0f, .f1 = F_HP, .f1_hz = 900.0f, .f1_q = 0.7f,
         .wide = 0.5f, .room = 0.3f, .room_ms = 170.0f, .drive = 8.0f, .f2 = F_HP, .f2_hz = 170.0f, .f2_q = 0.7f, .bits = 5,
         .coarse = 4, .gain = 0.308f},
        {.noise = 1.0f, .noise_ms = 13.0f, .f1 = F_HP, .f1_hz = 8000.0f, .f1_q = 1.2f, .wide = 0.35f, .drive = 6.0f, .bits = 4,
         .coarse = 2, .chokes = 5, .gain = 0.364f, .pan = 0.15f},
        {.noise = 1.0f, .bursts = 5, .burst_gap = 7.0f, .burst_ms = 4.0f, .tail = 0.9f, .noise_ms = 70.0f, .f1 = F_BP,
         .f1_hz = 1300.0f, .f1_q = 0.7f, .wide = 0.7f, .room = 0.45f, .room_ms = 190.0f, .drive = 10.0f, .f2 = F_HP,
         .f2_hz = 600.0f, .f2_q = 0.7f, .gain = 0.372f},
        {.noise = 1.0f, .metal = 1.0f, .up = 1.3f, .hold_ms = 90.0f, .noise_ms = 45.0f, .f1 = F_BP, .f1_hz = 3600.0f, .f1_q = 1.6f,
         .wide = 0.45f, .drive = 7.0f, .f2 = F_HP, .f2_hz = 2200.0f, .f2_q = 0.7f, .gain = 0.314f, .pan = 0.15f},
        {.hz = 610.0f, .ratio = 1.47f, .tone = 0.9f, .tone2 = 0.9f, .tone_ms = 90.0f, .tone2_ms = 120.0f, .noise = 0.5f,
         .noise_ms = 12.0f, .f1 = F_HP, .f1_hz = 2000.0f, .f1_q = 0.7f, .wide = 0.5f, .room = 0.15f, .room_ms = 200.0f,
         .drive = 6.0f, .f2 = F_HP, .f2_hz = 450.0f, .f2_q = 0.7f, .gain = 0.229f, .pan = -0.15f},
        {.noise = 1.0f, .metal = 0.6f, .up = 0.8f, .hold_ms = 60.0f, .noise_ms = 330.0f, .f1 = F_BP, .f1_hz = 2600.0f,
         .f1_q = 0.6f, .wide = 0.7f, .drive = 5.0f, .f2 = F_HP, .f2_hz = 900.0f, .f2_q = 0.7f, .bits = 5, .coarse = 4,
         .gain = 0.293f, .pan = -0.15f},
        {.hz = 47.0f, .tone = 0.7f, .tone_ms = 150.0f, .body_ms = 60.0f, .noise = 2.8f, .hold_ms = 90.0f, .noise_ms = 150.0f,
         .f1 = F_LP, .f1_hz = 110.0f, .f1_q = 1.6f, .wide = 0.15f, .drive = 5.0f, .f2 = F_LP, .f2_hz = 280.0f, .f2_q = 0.7f,
         .gain = 0.7f},
    },
};
