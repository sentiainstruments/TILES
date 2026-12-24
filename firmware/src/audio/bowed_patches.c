#include "bowed_voice.h"

/* The bowed factory sounds' strings and bows (first guesses, tuned by
 * render and held to the expression rule by test/test_mpe.c: pressure +3
 * to +6.5 dB and brighter, slide brighter at its level; the sounds
 * themselves in factory_presets.c). */
const tiles_bowed_params_t g_bowed_params[TILES_BOWED_SOUNDS] = {
    /* A cello: a warm string, its body's air at 93 Hz. */
    [TILES_BOWED_CELLO] = {.material = TILES_BOWED_STRING, .modes = 22, .stiffness = 0.0002f, .position = 0.13f,
                           .position_slide = -0.004f, .position_pressure = -0.018f, .decay_s = 3.0f, .brightness = 0.55f,
                           .force = 0.30f, .force_pressure = 0.55f, .force_slide = 0.05f, .speed = 0.5f, .speed_pressure = 0.12f, .noise = 0.3f,
                           .body_hz = 93.0f, .body_res = 0.5f, .body_mix = 1.0f, .pulse = 0.45f, .pulse_pressure = 16.0f, .pulse_slide = 14.0f,
                           .attack_ms = 60.0f, .release_ms = 180.0f},
    /* A violin: brighter, bowed nearer the bridge, its body's air at 275 Hz. */
    [TILES_BOWED_VIOLIN] = {.material = TILES_BOWED_STRING, .modes = 22, .stiffness = 0.0001f, .position = 0.12f,
                            .position_slide = -0.022f, .position_pressure = -0.017f, .decay_s = 2.0f, .brightness = 0.7f,
                            .force = 0.40f, .force_pressure = 0.55f, .force_slide = 0.30f, .speed = 0.5f, .speed_pressure = 0.2f, .noise = 0.25f,
                            .body_hz = 275.0f, .body_res = 0.5f, .body_mix = 1.0f, .pulse = 0.5f, .pulse_pressure = 16.0f, .pulse_slide = 8.0f,
                            .attack_ms = 40.0f, .release_ms = 140.0f},
    /* A double bass: heavy bow, slow, a long ring, its body's air near 60 Hz. */
    [TILES_BOWED_BASS] = {.material = TILES_BOWED_STRING, .modes = 22, .stiffness = 0.0004f, .position = 0.15f,
                          .position_slide = -0.005f, .position_pressure = -0.021f, .decay_s = 4.5f, .brightness = 0.4f,
                          .force = 0.20f, .force_pressure = 0.25f, .force_slide = 0.05f, .speed = 0.5f, .speed_pressure = 0.15f, .noise = 0.35f,
                          .body_hz = 60.0f, .body_res = 0.5f, .body_mix = 1.0f, .pulse = 0.7f, .pulse_pressure = 10.0f, .pulse_slide = 12.0f,
                          .attack_ms = 90.0f, .release_ms = 260.0f},
    /* A vibraphone bar under a bow: inharmonic, it rings long. */
    [TILES_BOWED_VIBES] = {.material = TILES_BOWED_BAR, .modes = 6, .position = 0.22f, .position_slide = 0.0f,
                           .position_pressure = 0.0f, .decay_s = 6.0f, .brightness = 0.05f, .force = 0.5f,
                           .force_pressure = 0.3f, .speed = 0.5f, .speed_pressure = 0.2f, .noise = 0.05f,
                           .body_hz = 900.0f, .body_res = 0.3f, .body_mix = 0.2f, .pulse = 0.1f, .pulse_pressure = 8.0f, .pulse_slide = 5.0f,
                           .attack_ms = 220.0f, .release_ms = 400.0f},
    /* A rubbed glass's rim: pure, high, slow to speak. */
    [TILES_BOWED_GLASSES] = {.material = TILES_BOWED_GLASS, .modes = 6, .position = 0.25f, .position_slide = 0.0f,
                             .position_pressure = 0.0f, .decay_s = 8.0f, .brightness = 0.15f, .force = 0.5f,
                             .force_pressure = 0.3f, .speed = 0.5f, .speed_pressure = 0.3f, .noise = 0.02f,
                             .body_hz = 1500.0f, .body_res = 0.2f, .body_mix = 0.1f, .pulse = 0.05f, .pulse_pressure = 8.0f, .pulse_slide = 8.0f,
                             .attack_ms = 400.0f, .release_ms = 400.0f},
    /* A drone string: a very long ring, bowed slow. */
    [TILES_BOWED_DRONE] = {.material = TILES_BOWED_STRING, .modes = 22, .stiffness = 0.0003f, .position = 0.18f,
                           .position_slide = -0.02f, .position_pressure = -0.025f, .decay_s = 9.0f, .brightness = 0.5f,
                           .force = 0.38f, .force_pressure = 0.35f, .force_slide = 0.2f, .speed = 0.5f, .speed_pressure = 0.12f, .noise = 0.25f,
                           .body_hz = 180.0f, .body_res = 0.5f, .body_mix = 0.9f, .pulse = 0.4f, .pulse_pressure = 16.0f, .pulse_slide = 12.0f,
                           .attack_ms = 300.0f, .release_ms = 600.0f},
};
