#include "master.h"

#include "audio_hot.h"
#include "synth_dsp.h"

#include <math.h>
#include <string.h>

#define FS 48000.0f
#define STEP 8u /* the compressor's gain and the limiter's block */

/* Compressor: on the mix before the makeup. A single note's loudest 50 ms
 * is -25 dBFS (the median), -14 for the loudest basses, 2-4 dB more
 * pressed: the threshold sits above them, so a note keeps its dynamics
 * and a full arrangement is glued (measured over every factory sound,
 * 2026-11-29; the rest first guesses, test/test_master.c). */
#define THRESH_DB (-12.0f)
#define RATIO 2.0f
#define KNEE_DB 6.0f
#define ATTACK_MS 10.0f
#define RELEASE_MS 200.0f
#define DETECT_MS 5.0f   /* the detector's power, smoothed */
#define SIDECHAIN_HZ 90.0f /* the detector's high-pass: the kick doesn't pump the mix */
#define MAKEUP 2.0f       /* +6 dB */
/* Saturation y = x - c x^3: 3rd harmonic c A^2 / 4 of a sine of peak A
 * (0.3 % at full level after the makeup, 0.08 % at -6 dB). */
#define SAT_C 0.04f
#define SAT_LIMIT 2.5f /* where the curve would turn back: clamped before */
/* Limiter: blocks of STEP; the gain a block needs is held over the
 * look-ahead, then let go over LIMIT_RELEASE_MS. */
#define LIMIT_BLOCKS (TILES_MASTER_LOOKAHEAD / STEP)
#define LIMIT_RELEASE_MS 80.0f

static float s_sc_x, s_sc_y, s_sc_a; /* detector high-pass (one pole) */
static float s_pow, s_pow_a;
static float s_gr_db, s_att_a, s_rel_a;
static float s_gain; /* the compressor's and makeup's gain now */
static float s_delay[2][TILES_MASTER_LOOKAHEAD];
static uint32_t s_wp;
static float s_need[LIMIT_BLOCKS + 1u]; /* the gain each of the last blocks needs */
static uint32_t s_need_at;
static float s_hold, s_lim_rel_a; /* the limiter's gain at the last block's end */
static uint32_t s_limited;

TILES_AUDIO_COLD static float coef(float ms, float per_s) {
    return 1.0f - expf(-1.0f / (ms * 0.001f * per_s));
}

TILES_AUDIO_COLD void tiles_master_init(void) {
    s_sc_x = s_sc_y = 0.0f;
    s_sc_a = 1.0f / (1.0f + 2.0f * 3.14159265f * SIDECHAIN_HZ / FS);
    s_pow = 0.0f;
    s_pow_a = coef(DETECT_MS, FS);
    s_gr_db = 0.0f;
    s_att_a = coef(ATTACK_MS, FS / (float)STEP);
    s_rel_a = coef(RELEASE_MS, FS / (float)STEP);
    s_gain = MAKEUP;
    memset(s_delay, 0, sizeof(s_delay));
    s_wp = 0;
    for (uint32_t i = 0; i <= LIMIT_BLOCKS; i++) {
        s_need[i] = 1.0f;
    }
    s_need_at = 0;
    s_hold = 1.0f;
    s_lim_rel_a = coef(LIMIT_RELEASE_MS, FS / (float)STEP);
    s_limited = 0;
}

/* dB of a power, fast enough for a control step (to ~0.01 dB). */
static float power_db(float p) {
    return 10.0f * log10f(p + 1e-12f);
}

void TILES_AUDIO_HOT(tiles_master_process)(float *l, float *r, uint32_t n) {
    for (uint32_t b = 0; b + STEP <= n; b += STEP) {
        float *bl = &l[b], *br = &r[b];
        /* The compressor's gain for this step, from the detector so far. */
        float over = power_db(s_pow) - THRESH_DB, gr = 0.0f;
        if (over >= 0.5f * KNEE_DB) {
            gr = (1.0f - 1.0f / RATIO) * over;
        } else if (over > -0.5f * KNEE_DB) {
            float k = over + 0.5f * KNEE_DB;
            gr = (1.0f - 1.0f / RATIO) * k * k / (2.0f * KNEE_DB);
        }
        s_gr_db += (gr - s_gr_db) * (gr > s_gr_db ? s_att_a : s_rel_a);
        float to = MAKEUP * synth_exp2(-s_gr_db * (1.0f / 6.0206f));
        float g = s_gain, dg = (to - s_gain) * (1.0f / (float)STEP);
        s_gain = to;
        float need = 1.0f;
        for (uint32_t i = 0; i < STEP; i++) {
            /* detector: the mono sum without its lowest bass */
            float m = 0.5f * (bl[i] + br[i]);
            s_sc_y = s_sc_a * (s_sc_y + m - s_sc_x);
            s_sc_x = m;
            s_pow += (s_sc_y * s_sc_y - s_pow) * s_pow_a;
            float x = synth_clamp(bl[i] * g, -SAT_LIMIT, SAT_LIMIT);
            float y = synth_clamp(br[i] * g, -SAT_LIMIT, SAT_LIMIT);
            g += dg;
            x -= SAT_C * x * x * x;
            y -= SAT_C * y * y * y;
            bl[i] = x;
            br[i] = y;
            float a = __builtin_fmaxf(__builtin_fabsf(x), __builtin_fabsf(y));
            if (a > TILES_MASTER_CEILING) {
                need = __builtin_fminf(need, TILES_MASTER_CEILING / a);
            }
        }
        /* The limiter: this block's need joins the look-ahead window; the
         * gain is the window's least, let go slowly after, and moves in a
         * straight line across the block, so the delayed peak meets a gain
         * already down to it. */
        s_need[s_need_at] = need;
        s_need_at = s_need_at == LIMIT_BLOCKS ? 0u : s_need_at + 1u;
        float least = 1.0f;
        for (uint32_t i = 0; i <= LIMIT_BLOCKS; i++) {
            least = __builtin_fminf(least, s_need[i]);
        }
        float released = s_hold + (1.0f - s_hold) * s_lim_rel_a;
        float h = __builtin_fminf(least, released);
        float lg = s_hold, dl = (h - s_hold) * (1.0f / (float)STEP);
        s_hold = h;
        for (uint32_t i = 0; i < STEP; i++) {
            float dx = s_delay[0][s_wp], dy = s_delay[1][s_wp];
            s_delay[0][s_wp] = bl[i];
            s_delay[1][s_wp] = br[i];
            s_wp = s_wp + 1u == TILES_MASTER_LOOKAHEAD ? 0u : s_wp + 1u;
            lg += dl;
            s_limited += lg < 1.0f ? 1u : 0u;
            bl[i] = synth_clamp(dx * lg, -TILES_MASTER_CEILING, TILES_MASTER_CEILING);
            br[i] = synth_clamp(dy * lg, -TILES_MASTER_CEILING, TILES_MASTER_CEILING);
        }
    }
}

float tiles_master_comp_gr_db(void) {
    return s_gr_db;
}

float tiles_master_limit_gr_db(void) {
    return -20.0f * log10f(s_hold > 1e-6f ? s_hold : 1e-6f);
}

uint32_t tiles_master_limited(void) {
    return s_limited;
}
