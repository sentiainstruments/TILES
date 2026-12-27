/* The piano's codec, the slow half (firmware/src/audio/piano_voice.c plays
 * it): blocks of 32 samples, each a byte (5 bits of scale in 3 dB steps, 3
 * bits of predictor) and 12 bytes at 3 bits a sample. Every predictor and
 * the scales near the right one are tried; the least error wins. */
#include <math.h>
#include <string.h>

#define BLOCK 32
#define PAST 4
#define PREDICTORS 8

static float scale_of(int s) {
    return 0.5f * powf(2.0f, 0.5f * (float)s);
}

static float predict(const float *p, const float *past) {
    float q = 0;
    for (int j = 0; j < PAST; j++) {
        q += p[j] * past[j];
    }
    return q;
}

static void push(float *past, float x) {
    for (int j = PAST - 1; j > 0; j--) {
        past[j] = past[j - 1];
    }
    past[0] = x;
}

static double block(const float *x, const float *predictors, const float *past, int *best_k, int *best_s,
                    float *best_past, float *best_y, signed char *best_code) {
    double best = 1e30;
    for (int k = 0; k < PREDICTORS; k++) {
        const float *p = predictors + k * PAST;
        float most = 0, u[PAST];
        memcpy(u, past, sizeof(u));
        for (int i = 0; i < BLOCK; i++) {
            float r = fabsf(x[i] - predict(p, u));
            most = r > most ? r : most;
            push(u, x[i]);
        }
        int near = (int)ceilf(2 * log2f(most / (3.5f * .5f) + 1e-6f));
        for (int s = near - 3; s <= near + 3; s++) {
            int step = s < 0 ? 0 : s > 31 ? 31 : s;
            float scale = scale_of(step), inverse = 1 / scale, y[BLOCK];
            signed char code[BLOCK];
            double e = 0;
            int i;
            memcpy(u, past, sizeof(u));
            for (i = 0; i < BLOCK; i++) {
                float q = predict(p, u);
                int c = (int)floorf((x[i] - q) * inverse);
                c = c < -4 ? -4 : c > 3 ? 3 : c;
                float out = q + ((float)c + .5f) * scale, d = x[i] - out;
                e += (double)d * d;
                if (e > best) {
                    break;
                }
                push(u, out);
                y[i] = out;
                code[i] = (signed char)c;
            }
            if (i == BLOCK && e < best) {
                best = e;
                *best_k = k;
                *best_s = step;
                memcpy(best_past, u, sizeof(u));
                memcpy(best_y, y, sizeof(y));
                memcpy(best_code, code, sizeof(code));
            }
        }
    }
    return best;
}

/* n samples of x (16-bit units) to 13 bytes a block in out; chosen: each
 * block's predictor. Returns the squared error. */
double encode(const float *x, int n, const float *predictors, int *chosen, unsigned char *out) {
    float past[PAST] = {0};
    double total = 0;
    for (int b = 0; b * BLOCK < n; b++) {
        int k = 0, s = 0;
        float next[PAST] = {0}, y[BLOCK];
        signed char c[BLOCK];
        total += block(x + b * BLOCK, predictors, past, &k, &s, next, y, c);
        memcpy(past, next, sizeof(past));
        chosen[b] = k;
        unsigned char *o = out + b * 13;
        o[0] = (unsigned char)(s << 3 | k);
        for (int g = 0; g < 4; g++) {
            unsigned v = 0;
            for (int i = 0; i < 8; i++) {
                v |= (unsigned)(c[g * 8 + i] + 4) << (3 * i);
            }
            o[1 + g * 3] = v & 255;
            o[2 + g * 3] = v >> 8 & 255;
            o[3 + g * 3] = v >> 16 & 255;
        }
    }
    return total;
}
