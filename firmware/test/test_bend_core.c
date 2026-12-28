/*
 * services/bend_core.c -- pitch bend from tilt, in every mode: centred until
 * the baseline settles, a straight on-axis press never bends, a held tilt
 * bends one way or the other and saturates at the declared range, small
 * tilts stay in the deadzone, and letting go returns to centre. Then PATH:
 * learning a pad's press path from strokes, a misaligned magnet's straight
 * press staying centred, and a held tilt keeping its bend under pressure.
 * With slide on, the tilt along the key slides instead. Run with
 * test/run.sh.
 */

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "bend_core.h"

/* The defaults with Alpha 6.9's additions off (fixed settle, no field-aware
 * deadzone, no release hold): the basics below were written against these. */
static tiles_bend_tuning_t s_plain;
static const tiles_bend_config_t CFG = {0.065f, 12.0f, &s_plain, NULL, false, NULL, 0.0f, 0.0f};
#define RANGE 2047 /* 12 of the receiver's 48 semitones: 8191 / 4 */

/* Runs `ms` of 2 ms samples at a fixed reading; returns the last bend (or
 * the centre if none came out). */
static uint16_t hold(tiles_bend_t *b, int16_t x, int16_t y, int16_t z, float depth, uint32_t *t, uint32_t ms) {
    uint16_t bend = b->center, out;
    for (uint32_t end = *t + ms; *t < end; *t += 2u) {
        if (tiles_bend_step(b, &CFG, x, y, z, depth, *t, &out)) {
            bend = out;
        }
    }
    return bend;
}

static tiles_bend_mode_t s_mode;

static void start(tiles_bend_t *b, int16_t x, int16_t y, int16_t z, float depth, uint16_t center, uint32_t t) {
    tiles_bend_start(b, s_mode, NULL, x, y, z, depth, center, t);
}

/* The basics, the same in every mode. */
static void test_basics(void) {
    tiles_bend_t b;
    uint16_t out;
    uint32_t t;

    /* 1. nothing comes out until the baseline has settled (120 ms) */
    t = 1000u;
    start(&b, 0, 0, 1000, 0.0f, TILES_BEND_CENTER, t);
    assert(!tiles_bend_step(&b, &CFG, 0, 0, 1000, 0.0f, 1100u, &out));
    assert(tiles_bend_step(&b, &CFG, 0, 0, 1000, 0.0f, 1120u, &out) == false); /* the baseline is taken */
    assert(tiles_bend_step(&b, &CFG, 0, 0, 1000, 0.0f, 1122u, &out) && out == TILES_BEND_CENTER);

    /* 2. a straight press on axis never bends, however deep */
    t = 0u;
    start(&b, 0, 0, 800, 0.0f, TILES_BEND_CENTER, t);
    hold(&b, 0, 0, 800, 0.0f, &t, 200u);
    for (int z = 800; z < 3000; z += 20) {
        assert(hold(&b, 0, 0, (int16_t)z, (float)(z - 800), &t, 4u) == TILES_BEND_CENTER);
    }

    /* 3. a held tilt bends; +X and -X go opposite ways */
    t = 0u;
    start(&b, 0, 0, 1000, 300.0f, TILES_BEND_CENTER, t);
    hold(&b, 0, 0, 1000, 300.0f, &t, 300u);
    uint16_t plus = hold(&b, 45, 0, 1000, 300.0f, &t, 400u);
    assert(plus < TILES_BEND_CENTER - 300u);
    start(&b, 0, 0, 1000, 300.0f, TILES_BEND_CENTER, t);
    hold(&b, 0, 0, 1000, 300.0f, &t, 300u);
    uint16_t minus = hold(&b, -45, 0, 1000, 300.0f, &t, 400u);
    assert(minus > TILES_BEND_CENTER + 300u);
    assert(abs((int)plus - (int)TILES_BEND_CENTER) - abs((int)minus - (int)TILES_BEND_CENTER) <= 2);

    /* 4. a big tilt saturates at the declared range, never beyond */
    t = 0u;
    start(&b, 0, 0, 1000, 300.0f, TILES_BEND_CENTER, t);
    hold(&b, 0, 0, 1000, 300.0f, &t, 300u);
    uint16_t full = hold(&b, 400, 0, 1000, 300.0f, &t, 600u);
    assert(full == TILES_BEND_CENTER - RANGE);

    /* 5. a tilt inside the deadzone (0.015 of |B|) stays centred */
    t = 0u;
    start(&b, 0, 0, 1000, 300.0f, TILES_BEND_CENTER, t);
    hold(&b, 0, 0, 1000, 300.0f, &t, 300u);
    assert(hold(&b, 15, 0, 1000, 300.0f, &t, 400u) == TILES_BEND_CENTER);

    /* 6. coming back from a tilt returns to centre */
    t = 0u;
    start(&b, 0, 0, 1000, 300.0f, TILES_BEND_CENTER, t);
    hold(&b, 0, 0, 1000, 300.0f, &t, 300u);
    assert(hold(&b, 60, 0, 1000, 300.0f, &t, 400u) != TILES_BEND_CENTER);
    assert(hold(&b, 0, 0, 1000, 300.0f, &t, 600u) == TILES_BEND_CENTER);

    /* 7. a quarter-tone note bends around its own centre */
    t = 0u;
    start(&b, 0, 0, 1000, 300.0f, 8277u, t);
    assert(hold(&b, 0, 0, 1000, 300.0f, &t, 300u) == 8277u);
    assert(hold(&b, 400, 0, 1000, 300.0f, &t, 600u) == 8277u - RANGE);

}

/* A misaligned magnet: on a straight press X and Y follow a line in Z. */
#define PATH_A 30.0f
#define PATH_BX 0.12f
#define PATH_BY (-0.05f)
static int16_t path_x(float z) {
    return (int16_t)lrintf(PATH_A + PATH_BX * z);
}
static int16_t path_y(float z) {
    return (int16_t)lrintf(PATH_BY * z);
}

/* Small deterministic noise, +/- amp. */
static unsigned s_seed = 12345u;
static float noise(float amp) {
    s_seed = s_seed * 1103515245u + 12345u;
    return amp * ((float)((s_seed >> 8) & 0xFFFFu) / 32768.0f - 1.0f);
}

/* A strike from rest (Z 1000) to `z_end` in `samples` reads along the path. */
static bool stroke(tiles_press_path_t *p, float z_end, int samples, float wobble) {
    tiles_press_path_stroke_begin(p);
    for (int i = 0; i <= samples; i++) {
        float z = 1000.0f + (z_end - 1000.0f) * (float)i / (float)samples;
        float rock = wobble * sinf(3.0f * (float)i / (float)samples * 3.14159f);
        tiles_press_path_stroke_sample(p, (int16_t)(path_x(z) + noise(40.0f) + rock),
                                       (int16_t)(path_y(z) + noise(40.0f)), (int16_t)(z + noise(20.0f)));
    }
    return tiles_press_path_stroke_end(p, NULL);
}

/* Holds a note on the path at depth `z`, with `tilt` (sin of the lean)
 * adding tilt x |B| to X; returns the last bend. */
static uint16_t hold_on_path(tiles_bend_t *b, float z, float tilt, uint32_t *t, uint32_t ms) {
    float mag = sqrtf(z * z);
    return hold(b, (int16_t)lrintf(PATH_A + PATH_BX * z + tilt * mag), path_y(z), (int16_t)lrintf(z), z - 1000.0f, t,
                ms);
}

static void test_path(void) {
    tiles_press_path_t p;
    tiles_bend_t b;
    uint32_t t;

    /* 8. strokes along the path teach its slope; bad strokes are refused */
    tiles_press_path_reset(&p);
    assert(!stroke(&p, 1100.0f, 8, 0.0f));  /* too shallow (Z range 100) */
    assert(!stroke(&p, 2500.0f, 2, 0.0f));  /* too few samples */
    assert(!stroke(&p, 2500.0f, 12, 400.0f)); /* rocking: far off a line */
    assert(p.strokes == 0u);
    for (int i = 0; i < 16; i++) {
        assert(stroke(&p, 1800.0f + 50.0f * (float)i, 10, 0.0f));
    }
    assert(p.strokes == 16u);
    assert(fabsf(p.bx - PATH_BX) < 0.01f && fabsf(p.by - PATH_BY) < 0.01f);
    /* a few tilted strikes barely move a learned slope */
    tiles_press_path_t tilted = p;
    tiles_press_path_stroke_begin(&tilted);
    for (int i = 0; i <= 10; i++) {
        float z = 1000.0f + 150.0f * (float)i;
        tiles_press_path_stroke_sample(&tilted, (int16_t)(path_x(z) + 0.3f * (z - 1000.0f)), path_y(z), (int16_t)z);
    }
    assert(tiles_press_path_stroke_end(&tilted, NULL));
    assert(fabsf(tilted.bx - PATH_BX) < 0.03f);

    /* 9. straight presses on the misaligned magnet. A slow swell to 2.5x the
     * rest field and a fast release, then rocking while pressing deeper:
     * PATH stays centred, and comes back to it. */
    {
        const int mode = TILES_BEND_MODE_PATH;
        uint16_t worst = 0u;
        t = 0u;
        tiles_bend_start(&b, (tiles_bend_mode_t)mode, &p, path_x(1300.0f), path_y(1300.0f), 1300, 300.0f,
                         TILES_BEND_CENTER, t);
        hold_on_path(&b, 1300.0f, 0.0f, &t, 200u);
        for (float z = 1300.0f; z < 2500.0f; z += 1.0f) { /* slow: 2.4 s */
            uint16_t out = hold_on_path(&b, z, 0.0f, &t, 2u);
            uint16_t off = (uint16_t)abs((int)out - (int)TILES_BEND_CENTER);
            worst = off > worst ? off : worst;
        }
        for (float z = 2500.0f; z > 1300.0f; z -= 60.0f) { /* fast: 40 ms back */
            uint16_t out = hold_on_path(&b, z, 0.0f, &t, 2u);
            uint16_t off = (uint16_t)abs((int)out - (int)TILES_BEND_CENTER);
            worst = off > worst ? off : worst;
        }
        assert(worst == 0u);

        t = 0u;
        tiles_bend_start(&b, (tiles_bend_mode_t)mode, &p, path_x(1300.0f), path_y(1300.0f), 1300, 300.0f,
                         TILES_BEND_CENTER, t);
        hold_on_path(&b, 1300.0f, 0.0f, &t, 200u);
        for (float z = 1300.0f; z < 2500.0f; z += 20.0f) { /* rocks while pressing deeper */
            hold_on_path(&b, z, 0.06f, &t, 2u);
        }
        assert(hold_on_path(&b, 2500.0f, 0.0f, &t, 400u) == TILES_BEND_CENTER); /* then straight */
    }

    /* 10. a held tilt, then the player presses harder: PATH keeps the bend
     * within the report's 20% (what's left is the learned slope's error);
     * LEGACY's frozen |B| adds the press to it (+70% here), the Alpha 6.6
     * problem */
    for (int mode = TILES_BEND_MODE_LEGACY; mode <= TILES_BEND_MODE_PATH; mode += 2) {
        t = 0u;
        tiles_bend_start(&b, (tiles_bend_mode_t)mode, &p, path_x(1300.0f), path_y(1300.0f), 1300, 300.0f,
                         TILES_BEND_CENTER, t);
        hold_on_path(&b, 1300.0f, 0.0f, &t, 200u);
        uint16_t held = hold_on_path(&b, 1300.0f, 0.05f, &t, 400u);
        int held_off = abs((int)held - (int)TILES_BEND_CENTER);
        assert(held_off > 300);
        for (float z = 1300.0f; z < 2400.0f; z += 4.0f) {
            hold_on_path(&b, z, 0.05f, &t, 2u);
        }
        uint16_t pressed = hold_on_path(&b, 2400.0f, 0.05f, &t, 300u);
        int change = (int)pressed - (int)held;
        if (mode == TILES_BEND_MODE_PATH) {
            assert(abs(change) * 5 <= held_off);
        } else {
            assert(abs(change) * 5 > held_off * 2);
        }
    }

    /* 11. too few strokes: the note falls back to its own direction, which
     * still holds a constant-direction field */
    tiles_press_path_t fresh;
    tiles_press_path_reset(&fresh);
    t = 0u;
    tiles_bend_start(&b, TILES_BEND_MODE_PATH, &fresh, 120, -60, 1000, 300.0f, TILES_BEND_CENTER, t);
    hold(&b, 120, -60, 1000, 300.0f, &t, 200u);
    assert(!b.path_learned);
    for (int z = 1000; z < 2500; z += 10) {
        assert(hold(&b, (int16_t)(z * 12 / 100), (int16_t)(-z * 6 / 100), (int16_t)z, (float)(z - 1000), &t, 2u) ==
               TILES_BEND_CENTER);
    }
}

/* 12. vibrato energy reads the same in raw units in every mode, so its
 * thresholds carry over */
static void test_wiggle_scale(void) {
    float energy[TILES_BEND_MODE_COUNT];
    for (int mode = 0; mode < TILES_BEND_MODE_COUNT; mode++) {
        tiles_bend_t b;
        uint32_t t = 0u;
        tiles_bend_start(&b, (tiles_bend_mode_t)mode, NULL, 0, 0, 4000, 300.0f, TILES_BEND_CENTER, t);
        uint16_t out;
        for (int i = 0; i < 1000; i++, t += 2u) {
            int16_t x = (int16_t)lrintf(150.0f * sinf(2.0f * 3.14159f * 6.0f * (float)t / 1000.0f));
            tiles_bend_step(&b, &CFG, x, 0, 4000, 300.0f, t, &out);
        }
        energy[mode] = b.wiggle_energy;
    }
    assert(energy[0] > 8.0f);
    for (int mode = 1; mode < TILES_BEND_MODE_COUNT; mode++) {
        assert(fabsf(energy[mode] - energy[0]) < 0.1f * energy[0]);
    }
}

/* 13. live tuning reaches the bend: a wider deadzone swallows a tilt the
 * default bends on, and vibrato depth 0 turns the vibrato off */
static void test_tuning(void) {
    tiles_bend_tuning_t wide = TILES_BEND_TUNING_DEFAULT;
    wide.deadzone = 0.06f;
    const tiles_bend_config_t cfg = {0.1f, 12.0f, &wide, NULL, false, NULL};
    tiles_bend_t b;
    uint16_t out = 0u;
    uint32_t t = 0u;
    tiles_bend_start(&b, TILES_BEND_MODE_PATH, NULL, 0, 0, 1000, 300.0f, TILES_BEND_CENTER, t);
    for (; t < 700u; t += 2u) {
        int16_t x = t < 300u ? 0 : 45;
        tiles_bend_step(&b, &cfg, x, 0, 1000, 300.0f, t, &out);
    }
    assert(out == TILES_BEND_CENTER);
    assert(hold(&b, 45, 0, 1000, 300.0f, &t, 10u) != TILES_BEND_CENTER); /* default deadzone */

    tiles_bend_tuning_t still = TILES_BEND_TUNING_DEFAULT;
    still.vibrato_depth = 0.0f;
    const tiles_bend_config_t quiet = {0.065f, 12.0f, &still, NULL, false, NULL};
    t = 0u;
    tiles_bend_start(&b, TILES_BEND_MODE_PATH, NULL, 0, 0, 4000, 300.0f, TILES_BEND_CENTER, t);
    for (int i = 0; i < 1000; i++, t += 2u) {
        int16_t x = (int16_t)lrintf(60.0f * sinf(2.0f * 3.14159f * 6.0f * (float)t / 1000.0f));
        if (tiles_bend_step(&b, &quiet, x, 0, 4000, 300.0f, t, &out)) {
            assert(out == TILES_BEND_CENTER); /* within the deadzone, no vibrato added */
        }
    }
    assert(b.wiggle_energy > 8.0f);
}

/* 14. COSINE/PATH settle once the key is still: a landing that rocks for
 * 250 ms moves the baseline past it, and a settle at 120 ms would have left
 * a held bend. 15. a weak field needs a bigger lean (the deadzone widens by
 * noise_xy / |B|). 16. coming up near rest holds the bend. */
static void test_onset_release(void) {
    const tiles_bend_config_t cfg = {0.065f, 12.0f, NULL, NULL, false, NULL}; /* the full defaults */
    tiles_bend_t b;
    uint16_t out = 0u;

    /* 14: x rocks from 160 to 0 over 250 ms (|B| ~1000), then stays */
    uint32_t t = 0u;
    tiles_bend_start(&b, TILES_BEND_MODE_PATH, NULL, 160, 0, 1000, 600.0f, TILES_BEND_CENTER, t);
    for (; t < 1200u; t += 2u) {
        int16_t x = t < 250u ? (int16_t)(160 - (int)(t * 160u / 250u)) : 0;
        tiles_bend_step(&b, &cfg, x, 0, 1000, 600.0f, t, &out);
    }
    assert(b.settled && out == TILES_BEND_CENTER);
    tiles_bend_t fixed;
    tiles_bend_config_t at120 = {0.065f, 12.0f, &s_plain, NULL, false, NULL};
    t = 0u;
    tiles_bend_start(&fixed, TILES_BEND_MODE_PATH, NULL, 160, 0, 1000, 600.0f, TILES_BEND_CENTER, t);
    for (; t < 1200u; t += 2u) {
        int16_t x = t < 250u ? (int16_t)(160 - (int)(t * 160u / 250u)) : 0;
        tiles_bend_step(&fixed, &at120, x, 0, 1000, 600.0f, t, &out);
    }
    assert(out != TILES_BEND_CENTER); /* the old fixed settle keeps a bend */

    /* 15: the same 0.04 lean bends at |B| 3000, not at |B| 600 */
    tiles_bend_tuning_t noisy = TILES_BEND_TUNING_DEFAULT;
    noisy.noise_xy = 20.0f;
    noisy.release_depth = 0.0f;
    const tiles_bend_config_t ncfg = {0.065f, 12.0f, &noisy, NULL, false, NULL};
    for (int strong = 0; strong <= 1; strong++) {
        int16_t z = strong ? 3000 : 600;
        t = 0u;
        tiles_bend_start(&b, TILES_BEND_MODE_PATH, NULL, 0, 0, z, 600.0f, TILES_BEND_CENTER, t);
        for (; t < 1200u; t += 2u) {
            int16_t x = t < 500u ? 0 : (int16_t)(0.04f * z);
            tiles_bend_step(&b, &ncfg, x, 0, z, 600.0f, t, &out);
        }
        assert(strong ? out != TILES_BEND_CENTER : out == TILES_BEND_CENTER);
    }

    /* 16: a held lean, then the key comes up to rest while the lean swings */
    t = 0u;
    tiles_bend_start(&b, TILES_BEND_MODE_PATH, NULL, 0, 0, 2000, 800.0f, TILES_BEND_CENTER, t);
    float depth = 800.0f;
    uint16_t held = TILES_BEND_CENTER;
    for (; t < 1500u; t += 2u) {
        held = tiles_bend_step(&b, &cfg, t < 500u ? 0 : 120, 0, 2000, depth, t, &out) ? out : held;
    }
    assert(held != TILES_BEND_CENTER);
    uint16_t at_hold = 0u;
    for (; depth > 50.0f; t += 2u, depth -= 4.0f) {
        int16_t swing = depth < 240.0f ? (int16_t)(-300 + (int)(t % 7u) * 100) : 120;
        tiles_bend_step(&b, &cfg, swing, 0, (int16_t)(1200 + depth), depth, t, &out);
        if (at_hold == 0u && depth < 248.0f) {
            at_hold = out;
        }
        if (depth < 240.0f) {
            assert(out == at_hold); /* the swings near rest never reach the output */
        }
    }
    assert(at_hold != TILES_BEND_CENTER);
}

/* 17. the response curve: a gentle curve bends less at a half tilt and
 * the same at full tilt; NULL and the straight line bend alike. */
static uint16_t tilt_with(const tiles_bend_config_t *cfg, int16_t x) {
    tiles_bend_t b;
    uint16_t out, bend = TILES_BEND_CENTER;
    uint32_t t = 0u;
    tiles_bend_start(&b, TILES_BEND_MODE_COSINE, NULL, 0, 0, 1000, 0.0f, TILES_BEND_CENTER, t);
    for (; t < 1500u; t += 2u) {
        if (tiles_bend_step(&b, cfg, t < 300u ? 0 : x, 0, 1000, 0.0f, t, &out)) {
            bend = out;
        }
    }
    return bend;
}

static void test_curve(void) {
    const tiles_curve_t gentle = {0.16f, 0.47f}, straight = {TILES_CURVE_LINEAR_LOW, TILES_CURVE_LINEAR_HIGH};
    tiles_bend_config_t lin = CFG, cur = CFG, line = CFG;
    cur.curve = &gentle;
    line.curve = &straight;
    int part_lin = abs((int)tilt_with(&lin, 45) - (int)TILES_BEND_CENTER);
    int part_cur = abs((int)tilt_with(&cur, 45) - (int)TILES_BEND_CENTER);
    assert(part_lin > RANGE / 5 && part_lin < RANGE);
    assert(part_cur > 0 && part_cur < part_lin * 3 / 4);
    assert(tilt_with(&line, 45) == tilt_with(&lin, 45));
    assert(tilt_with(&cur, 200) == tilt_with(&lin, 200));
    assert(abs(abs((int)tilt_with(&cur, -45) - (int)TILES_BEND_CENTER) - part_cur) <= 1); /* the same both ways */
}

/* 18. a full tilt bends as many semitones as asked, whatever a full-scale
 * bend means to the receiver; the vibrato's depth is its own. */
static void test_range(void) {
    static const float k_wire[] = {48.0f, 12.0f};
    for (int w = 0; w < 2; w++) {
        float low = 1e9f, high = 0.0f;
        for (int n = 1; n <= 12; n++) {
            tiles_bend_config_t cfg = CFG;
            cfg.semitones = (float)n;
            cfg.wire_semitones = k_wire[w];
            float down = ((float)tilt_with(&cfg, 400) - 8192.0f) / 8191.0f * k_wire[w];
            float up = ((float)tilt_with(&cfg, -400) - 8192.0f) / 8191.0f * k_wire[w];
            assert(fabsf(down + (float)n) < 0.01f && fabsf(up - (float)n) < 0.01f);

            tiles_bend_config_t shake = {0.065f, (float)n, NULL, NULL, false, NULL, 0.0f, 0.0f, k_wire[w]};
            tiles_bend_t b;
            uint16_t out = TILES_BEND_CENTER;
            float most = 0.0f;
            tiles_bend_start(&b, TILES_BEND_MODE_PATH, NULL, 0, 0, 4000, 300.0f, TILES_BEND_CENTER, 0u);
            for (uint32_t t = 0u; t < 2000u; t += 2u) {
                int16_t x = (int16_t)lrintf(60.0f * sinf(2.0f * 3.14159f * 6.0f * (float)t / 1000.0f));
                if (tiles_bend_step(&b, &shake, x, 0, 4000, 300.0f, t, &out)) {
                    most = fmaxf(most, fabsf((float)out - 8192.0f) / 8191.0f * k_wire[w]);
                }
            }
            low = fminf(low, most);
            high = fmaxf(high, most);
        }
        assert(low > 0.05f && high < 0.23f && high - low < 0.01f);
    }
}

/* Slide on (COSINE, PATH): the side tilt bends; a tilt away slides without
 * bending and springs back to 0; a tilt towards does nothing, held or let
 * go; a straight press does neither. */
static void test_slide(void) {
    tiles_bend_config_t cfg = CFG;
    cfg.slide = true;
    for (int mode = TILES_BEND_MODE_COSINE; mode < TILES_BEND_MODE_COUNT; mode++) {
        tiles_bend_t b;
        uint16_t out = TILES_BEND_CENTER;
        uint32_t t = 0u;
        tiles_bend_start(&b, (tiles_bend_mode_t)mode, NULL, 0, 0, 1000, 300.0f, TILES_BEND_CENTER, t);
        for (; t < 300u; t += 2u) {
            tiles_bend_step(&b, &cfg, 0, 0, 1000, 300.0f, t, &out);
        }
        assert(b.slide == 0.0f && out == TILES_BEND_CENTER);
        for (; t < 700u; t += 2u) {
            tiles_bend_step(&b, &cfg, 0, 45, 1000, 300.0f, t, &out);
        }
        float forward = b.slide;
        assert(forward > 0.2f && out == TILES_BEND_CENTER);
        /* The slide's own range moves it, never the bend. */
        cfg.slide_max_deviation = 0.045f;
        tiles_bend_step(&b, &cfg, 0, 45, 1000, 300.0f, t, &out);
        assert(b.slide > 1.5f * forward && out == TILES_BEND_CENTER);
        cfg.slide_max_deviation = 0.0f;
        cfg.slide_away_gain = 1.4f;
        tiles_bend_step(&b, &cfg, 0, 45, 1000, 300.0f, t, &out);
        assert(b.slide > 1.4f * forward && out == TILES_BEND_CENTER);
        cfg.slide_away_gain = 0.0f;
        /* Its own deadzone: the bend's doesn't move it, nor it the bend. */
        tiles_bend_tuning_t own = s_plain;
        cfg.tuning = &own;
        own.deadzone = 0.0f;
        tiles_bend_step(&b, &cfg, 0, 45, 1000, 300.0f, t, &out);
        assert(fabsf(b.slide - forward) < 0.01f);
        own.slide_deadzone = 0.044f;
        tiles_bend_step(&b, &cfg, 0, 45, 1000, 300.0f, t, &out);
        assert(b.slide < 0.5f * forward);
        cfg.tuning = &s_plain;
        for (; t < 1000u; t += 2u) {
            tiles_bend_step(&b, &cfg, 0, 0, 1000, 300.0f, t, &out);
        }
        assert(b.slide == 0.0f);
        uint32_t pull_end = t + 3000u; /* long: the baseline mustn't follow */
        for (; t < pull_end + 1000u; t += 2u) {
            tiles_bend_step(&b, &cfg, 0, t < pull_end ? -60 : 0, 1000, 300.0f, t, &out);
            if (t > pull_end - 2900u) {
                assert(b.slide == 0.0f);
            }
        }
        for (uint32_t end = t + 400u; t < end; t += 2u) {
            tiles_bend_step(&b, &cfg, 45, 0, 1000, 300.0f, t, &out);
        }
        assert(b.slide == 0.0f && out < TILES_BEND_CENTER - 300u);
        for (uint32_t end = t + 500u; t < end; t += 2u) {
            tiles_bend_step(&b, &cfg, 0, 400, 1000, 300.0f, t, &out);
        }
        assert(b.slide == 1.0f);
    }
}

int main(void) {
    s_plain = TILES_BEND_TUNING_DEFAULT;
    s_plain.settle_max_ms = s_plain.settle_ms;
    s_plain.noise_xy = 0.0f;
    s_plain.release_depth = 0.0f;
    test_slide();
    test_onset_release();
    test_curve();
    test_range();
    test_tuning();
    for (int mode = 0; mode < TILES_BEND_MODE_COUNT; mode++) {
        s_mode = (tiles_bend_mode_t)mode;
        test_basics();
    }
    test_path();
    test_wiggle_scale();
    printf("bend_core: all tests pass\n");
    return 0;
}
