/* Packs a mono recording for a granular sound at 4 bits a sample
 * (firmware/src/audio/grain_tape.c plays it): blocks of 128, each with the
 * four samples before it, a scale every 16 and one of the recording's own
 * 16 predictors. Same sums as the player, so what it hears is what was
 * weighed here; the same recording always gives the same bytes. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK 128
#define SUB 16
#define PAST 4
#define K 16
#define HEAD 160
#define BLOCK_BYTES 80
#define TRAIN 256        /* samples a training frame */
#define TRAIN_MAX 1500   /* frames, spread over the recording */
#define ROUNDS 12

/* a (4 x 4, symmetric) x = b */
static int solve(double a[PAST][PAST], double b[PAST], double *x) {
    for (int i = 0; i < PAST; i++) {
        int p = i;
        for (int j = i + 1; j < PAST; j++) {
            p = fabs(a[j][i]) > fabs(a[p][i]) ? j : p;
        }
        if (fabs(a[p][i]) < 1e-12) {
            return 0;
        }
        for (int c = 0; c < PAST; c++) {
            double t = a[i][c];
            a[i][c] = a[p][c];
            a[p][c] = t;
        }
        double t = b[i];
        b[i] = b[p];
        b[p] = t;
        for (int j = i + 1; j < PAST; j++) {
            double m = a[j][i] / a[i][i];
            for (int c = i; c < PAST; c++) {
                a[j][c] -= m * a[i][c];
            }
            b[j] -= m * b[i];
        }
    }
    for (int i = PAST - 1; i >= 0; i--) {
        double s = b[i];
        for (int c = i + 1; c < PAST; c++) {
            s -= a[i][c] * x[c];
        }
        x[i] = s / a[i][i];
    }
    return 1;
}

/* A frame's sums: what any predictor's error on it can be told from. */
typedef struct {
    double r[PAST + 1][PAST + 1]; /* sum of x[i - a] x[i - b] / energy */
} sums_t;

static double error_of(const sums_t *s, const double *p) {
    double e = s->r[0][0];
    for (int a = 0; a < PAST; a++) {
        e -= 2 * p[a] * s->r[0][a + 1];
        for (int b = 0; b < PAST; b++) {
            e += p[a] * p[b] * s->r[a + 1][b + 1];
        }
    }
    return e;
}

static int best_fit(const sums_t *frames, const int *in, int k, int n, double *p) {
    double a[PAST][PAST] = {{0}}, b[PAST] = {0};
    int count = 0;
    for (int f = 0; f < n; f++) {
        if (in[f] != k) {
            continue;
        }
        count++;
        /* by share of each frame's own error, so quiet frames count too */
        for (int i = 0; i < PAST; i++) {
            b[i] += frames[f].r[0][i + 1];
            for (int j = 0; j < PAST; j++) {
                a[i][j] += frames[f].r[i + 1][j + 1];
            }
        }
    }
    for (int i = 0; i < PAST; i++) {
        a[i][i] += 1e-6 * count;
    }
    return count > 0 && solve(a, b, p);
}

static void train(const int16_t *x, int n, int16_t out[K][PAST]) {
    memset(out, 0, sizeof(int16_t) * K * PAST);
    int all = (n - PAST) / TRAIN, step = all / TRAIN_MAX + 1, count = 0;
    sums_t *s = calloc((size_t)(all / step + 2), sizeof(*s));
    int *in = calloc((size_t)(all / step + 2), sizeof(*in));
    for (int f = 0; f < all; f += step) {
        const int16_t *d = x + PAST + f * TRAIN;
        double e = 0;
        for (int i = 0; i < TRAIN; i++) {
            e += (double)d[i] * d[i];
        }
        if (e < TRAIN * 100.0) {
            continue;
        }
        for (int a = 0; a <= PAST; a++) {
            for (int b = 0; b <= PAST; b++) {
                double t = 0;
                for (int i = 0; i < TRAIN; i++) {
                    t += (double)d[i - a] * d[i - b];
                }
                s[count].r[a][b] = t / e;
            }
        }
        in[count] = count;
        count++;
    }
    double p[K][PAST] = {{0}};
    for (int k = 0; k < K && count > 0; k++) { /* from frames spread along the recording */
        int f = (int)((long)k * count / K);
        in[f] = -1;
        best_fit(s, in, -1, count, p[k]);
        in[f] = f;
    }
    for (int round = 0; round < ROUNDS; round++) {
        for (int f = 0; f < count; f++) {
            double least = 1e30;
            for (int k = 0; k < K; k++) {
                double e = error_of(&s[f], p[k]);
                if (e < least) {
                    least = e;
                    in[f] = k;
                }
            }
        }
        for (int k = 0; k < K; k++) {
            best_fit(s, in, k, count, p[k]);
        }
    }
    for (int k = 0; k < K; k++) {
        for (int j = 0; j < PAST; j++) {
            double q = floor(p[k][j] * 4096 + .5);
            out[k][j] = (int16_t)(q > 32767 ? 32767 : q < -32768 ? -32768 : q);
        }
    }
    free(s);
    free(in);
}

static int32_t scale_of(int s) {
    return (int32_t)(s & 1 ? 1448 : 1024) << (s / 2);
}

/* SUB samples at one scale, the first `real` of them the recording's. The
 * squared error; past, code and the scale set to the best. */
static double run(const int16_t *x, int real, const int16_t *p, int32_t *past, int *scale, int *code) {
    double least = 1e30;
    int32_t kept[PAST] = {0};
    double most = 1;
    int32_t u[PAST];
    memcpy(u, past, sizeof(u));
    for (int i = 0; i < real; i++) {
        double q = 0;
        for (int j = 0; j < PAST; j++) {
            q += (double)p[j] * u[j] / 4096;
        }
        most = fmax(most, fabs(x[i] - q));
        memmove(u + 1, u, sizeof(int32_t) * (PAST - 1));
        u[0] = x[i];
    }
    int near = (int)ceil(2 * log2(most / (7.5 * .5)));
    for (int t = near - 5; t <= near + 2; t++) {
        int step = t < 0 ? 0 : t > 31 ? 31 : t, c[SUB], i;
        int64_t scale_q = scale_of(step);
        double e = 0;
        memcpy(u, past, sizeof(u));
        for (i = 0; i < SUB; i++) {
            int64_t q = 2048;
            for (int j = 0; j < PAST; j++) {
                q += (int64_t)p[j] * u[j];
            }
            int64_t want = (int64_t)x[i] * 4096 + 2048 - q; /* = (2c + 1) scale */
            int got = (int)floor((double)want / (2.0 * (double)scale_q));
            got = got < -8 ? -8 : got > 7 ? 7 : got;
            int64_t sum = q + (2 * got + 1) * scale_q;
            if (sum > INT32_MAX || sum < INT32_MIN) {
                break; /* the player's sum would wrap */
            }
            int32_t y = (int32_t)(sum >> 12);
            y = y > 32767 ? 32767 : y < -32768 ? -32768 : y;
            double d = i < real ? x[i] - y : 0;
            e += d * d;
            if (e >= least) {
                break;
            }
            c[i] = got;
            memmove(u + 1, u, sizeof(int32_t) * (PAST - 1));
            u[0] = y;
        }
        if (i == SUB) {
            least = e;
            *scale = step;
            memcpy(code, c, sizeof(c));
            memcpy(kept, u, sizeof(u));
        }
        if (step == 31) {
            break;
        }
    }
    memcpy(past, kept, sizeof(kept));
    return least;
}

int packed_bytes(int n) {
    return HEAD + (n + BLOCK - 1) / BLOCK * BLOCK_BYTES;
}

static void put32(uint8_t *o, uint32_t v) {
    for (int i = 0; i < 4; i++) {
        o[i] = (uint8_t)(v >> (8 * i));
    }
}

/* n samples of x into packed_bytes(n) bytes of out. Signal over noise, dB. */
double pack(const int16_t *x, int n, uint8_t *out) {
    int16_t p[K][PAST];
    train(x, n, p);
    double energy = 0, noise = 0;
    for (int i = 0; i < n; i++) {
        energy += (double)x[i] * x[i];
    }
    memset(out, 0, HEAD);
    for (int k = 0; k < K; k++) {
        put32(out + 8 * k, (uint16_t)p[k][3] | (uint32_t)(uint16_t)p[k][2] << 16);
        put32(out + 8 * k + 4, (uint16_t)p[k][1] | (uint32_t)(uint16_t)p[k][0] << 16);
    }
    int rms = (int)(sqrt(energy / n) + .5);
    out[8 * K] = (uint8_t)rms;
    out[8 * K + 1] = (uint8_t)(rms >> 8);
    int32_t past[PAST] = {0};
    for (int at = 0; at < n; at += BLOCK) {
        int16_t in[BLOCK] = {0};
        int real = n - at < BLOCK ? n - at : BLOCK;
        memcpy(in, x + at, sizeof(int16_t) * (size_t)real);
        double least = 1e30;
        int32_t next[PAST] = {0};
        int scale[BLOCK / SUB] = {0}, code[BLOCK] = {0}, which = 0;
        for (int k = 0; k < K; k++) {
            int32_t u[PAST];
            int s[BLOCK / SUB], c[BLOCK];
            double e = 0;
            memcpy(u, past, sizeof(u));
            for (int b = 0; b < BLOCK / SUB && e < least; b++) {
                int left = real - b * SUB;
                e += run(in + b * SUB, left < 0 ? 0 : left < SUB ? left : SUB, p[k], u, &s[b], c + b * SUB);
            }
            if (e < least) {
                least = e;
                which = k;
                memcpy(next, u, sizeof(u));
                memcpy(scale, s, sizeof(s));
                memcpy(code, c, sizeof(c));
            }
        }
        noise += least;
        uint8_t *o = out + HEAD + at / BLOCK * BLOCK_BYTES;
        put32(o, (uint16_t)past[1] | (uint32_t)(uint16_t)past[0] << 16);
        put32(o + 4, (uint16_t)past[3] | (uint32_t)(uint16_t)past[2] << 16);
        uint32_t low = 0, high = (uint32_t)which << 28;
        for (int b = 0; b < BLOCK / SUB; b++) {
            low |= b < 6 ? (uint32_t)scale[b] << (5 * b) : 0;
            high |= b < 6 ? 0 : (uint32_t)scale[b] << (5 * (b - 6));
        }
        put32(o + 8, low);
        put32(o + 12, high);
        for (int w = 0; w < BLOCK / 8; w++) {
            uint32_t v = 0;
            for (int i = 0; i < 8; i++) {
                v |= (uint32_t)(code[8 * w + i] & 15) << (4 * i);
            }
            put32(o + 16 + 4 * w, v);
        }
        memcpy(past, next, sizeof(past));
    }
    return noise > 0 ? 10 * log10(energy / noise) : 200;
}
