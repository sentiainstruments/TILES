/* TILES's factory sounds as audio files, played by the board's own engine
 * (firmware/src/audio) on the computer: a short phrase each, fitted to its
 * group (bass a riff, keys chords, pads and textures held chords, the rest
 * a melody), with pressure and bend, the sound's effects on. Writes <out>/NN-name.wav (48 kHz, 24-bit stereo).
 * README.md has the how and why. */

#include "audio_engine.h"
#include "presets.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE TILES_AUDIO_RATE_HZ
#define BLOCK 32u                 /* frames a render call (a multiple of 8) */
#define BEND_RANGE 12u            /* TILES_MIDI_MPE_PITCH_BEND_RANGE_SEMITONES */
#define CONTROL_S 0.01            /* pressure and bend are sent every 10 ms */
#define TAIL_MAX_S 4.0            /* after the last note, at most */
#define SILENT 0.00003            /* -90 dB: the tail has ended */
#define BPM 120.0

typedef struct {
    double at, len;  /* beats */
    uint8_t pitch, velocity;
    float pressure;  /* the swell's peak, 0-1 (half way through the note) */
    float bend;      /* semitones reached by the note's end (0: none) */
} note_t;

/* A phrase a kind of sound: what it is for. C minor throughout. */
static const note_t k_bass[] = {
    {0.0, 0.7, 36, 110, 0.3f, 0}, {1.0, 0.4, 36, 90, 0.2f, 0}, {1.5, 0.4, 39, 100, 0.3f, 0},
    {2.0, 0.9, 43, 115, 0.7f, 0}, {3.0, 0.4, 41, 90, 0.2f, 0}, {3.5, 0.4, 39, 95, 0.3f, 0},
    {4.0, 1.8, 36, 120, 0.9f, 0}, {6.0, 1.5, 34, 100, 0.6f, 2},
};
static const note_t k_chords[] = {
    {0.0, 0.5, 60, 100, 0.1f, 0},  {0.0, 0.5, 63, 95, 0.1f, 0},  {0.0, 0.5, 67, 95, 0.1f, 0},  {0.0, 0.5, 70, 90, 0.1f, 0},
    {1.5, 0.5, 60, 85, 0.1f, 0},   {1.5, 0.5, 63, 80, 0.1f, 0},  {1.5, 0.5, 67, 80, 0.1f, 0},  {1.5, 0.5, 70, 80, 0.1f, 0},
    {3.0, 4.5, 58, 100, 0.9f, 0},  {3.0, 4.5, 62, 95, 0.9f, 0},  {3.0, 4.5, 65, 95, 0.9f, 0},  {3.0, 4.5, 68, 90, 0.9f, 0},
};
static const note_t k_lead[] = {
    {0.0, 0.45, 60, 100, 0.2f, 0}, {0.5, 0.45, 63, 95, 0.2f, 0}, {1.0, 0.45, 67, 105, 0.3f, 0},
    {1.5, 0.9, 70, 110, 0.5f, 0},  {2.5, 0.45, 72, 100, 0.3f, 0}, {3.0, 0.45, 70, 90, 0.2f, 0},
    {3.5, 0.45, 67, 95, 0.3f, 0},  {4.0, 2.5, 72, 120, 0.9f, 2},
};
static const note_t k_pad[] = {
    {0.0, 7.5, 48, 90, 0.9f, 0},   {0.0, 7.5, 51, 85, 0.9f, 0},  {0.0, 7.5, 55, 85, 0.9f, 0},
    {0.0, 7.5, 58, 80, 0.9f, 0},   {8.0, 5.5, 44, 90, 0.6f, 0},  {8.0, 5.5, 48, 85, 0.6f, 0},
    {8.0, 5.5, 51, 85, 0.6f, 0},   {8.0, 5.5, 55, 80, 0.6f, 0},
};

typedef struct {
    const note_t *notes;
    size_t count;
    const char *kind;
} phrase_t;

static const phrase_t k_phrases[4] = {
    {k_bass, sizeof(k_bass) / sizeof(k_bass[0]), "bass"},
    {k_chords, sizeof(k_chords) / sizeof(k_chords[0]), "chords"},
    {k_lead, sizeof(k_lead) / sizeof(k_lead[0]), "lead"},
    {k_pad, sizeof(k_pad) / sizeof(k_pad[0]), "air"},
};

static FILE *s_wav;
static uint32_t s_frames;
static double s_peak;

static void put_u32(uint32_t v) {
    fputc((int)(v & 0xFFu), s_wav);
    fputc((int)((v >> 8) & 0xFFu), s_wav);
    fputc((int)((v >> 16) & 0xFFu), s_wav);
    fputc((int)(v >> 24), s_wav);
}

static void put_u16(uint16_t v) {
    fputc(v & 0xFF, s_wav);
    fputc(v >> 8, s_wav);
}

static void wav_header(uint32_t frames) {
    uint32_t data = frames * 6u;
    fwrite("RIFF", 1, 4, s_wav);
    put_u32(36u + data);
    fwrite("WAVEfmt ", 1, 8, s_wav);
    put_u32(16u);
    put_u16(1u);
    put_u16(2u);
    put_u32(RATE);
    put_u32(RATE * 6u);
    put_u16(6u);
    put_u16(24u);
    fwrite("data", 1, 4, s_wav);
    put_u32(data);
}

/* A block out; its loudest sample back (0-1). */
static double render_block(void) {
    static int32_t buf[2u * BLOCK];
    tiles_audio_engine_render(buf, BLOCK);
    double loudest = 0.0;
    for (uint32_t i = 0; i < 2u * BLOCK; i++) {
        int32_t s = buf[i] >> 8; /* the top 24 bits */
        fputc(s & 0xFF, s_wav);
        fputc((s >> 8) & 0xFF, s_wav);
        fputc((s >> 16) & 0xFF, s_wav);
        double a = fabs((double)buf[i] / 2147483648.0);
        loudest = a > loudest ? a : loudest;
    }
    s_frames += BLOCK;
    s_peak = loudest > s_peak ? loudest : s_peak;
    return loudest;
}

/* The MPE channel a note plays on: notes sounding together each their own. */
static uint8_t channel_of(size_t i) {
    return (uint8_t)(1u + i % 8u);
}

static void play(const phrase_t *ph) {
    double beat_s = 60.0 / BPM, end_s = 0.0;
    for (size_t i = 0; i < ph->count; i++) {
        double e = (ph->notes[i].at + ph->notes[i].len) * beat_s;
        end_s = e > end_s ? e : end_s;
    }
    bool on[16] = {false};
    double next_control = 0.0;
    for (double t = 0.0; t < end_s + 0.05; t = (double)s_frames / RATE) {
        for (size_t i = 0; i < ph->count; i++) {
            const note_t *n = &ph->notes[i];
            uint8_t ch = channel_of(i);
            double from = n->at * beat_s, to = (n->at + n->len) * beat_s;
            if (!on[i] && t >= from && t < to) {
                tiles_audio_engine_midi((uint8_t)(0xE0u | ch), 0x00, 0x40); /* bend centred */
                tiles_audio_engine_midi((uint8_t)(0xD0u | ch), 0, 0);
                tiles_audio_engine_midi((uint8_t)(0x90u | ch), n->pitch, n->velocity);
                on[i] = true;
            } else if (on[i] && t >= to) {
                tiles_audio_engine_midi((uint8_t)(0x80u | ch), n->pitch, 64);
                on[i] = false;
            }
        }
        if (t >= next_control) {
            next_control = t + CONTROL_S;
            for (size_t i = 0; i < ph->count; i++) {
                if (!on[i]) {
                    continue;
                }
                const note_t *n = &ph->notes[i];
                uint8_t ch = channel_of(i);
                double x = (t - n->at * beat_s) / (n->len * beat_s); /* 0-1 through the note */
                double swell = sin(3.14159265 * (x < 0.0 ? 0.0 : x > 1.0 ? 1.0 : x));
                tiles_audio_engine_midi((uint8_t)(0xD0u | ch), (uint8_t)(127.0 * n->pressure * swell), 0);
                if (n->bend != 0.0f && x > 0.5) {
                    double semis = n->bend * (x - 0.5) * 2.0;
                    int v = 8192 + (int)(semis / BEND_RANGE * 8191.0);
                    v = v < 0 ? 0 : v > 16383 ? 16383 : v;
                    tiles_audio_engine_midi((uint8_t)(0xE0u | ch), (uint8_t)(v & 0x7F), (uint8_t)(v >> 7));
                }
            }
        }
        render_block();
    }
    /* The tail: until it falls silent for a quarter second, or TAIL_MAX_S. */
    uint32_t quiet = 0, tail = 0;
    while (quiet < RATE / 4u && tail < (uint32_t)(TAIL_MAX_S * RATE)) {
        quiet = render_block() < SILENT ? quiet + BLOCK : 0u;
        tail += BLOCK;
    }
}

static void file_name(char *out, size_t size, const char *dir, uint8_t slot, const char *name) {
    char clean[TILES_PRESET_NAME_MAX + 1u];
    size_t k = 0;
    for (size_t i = 0; name[i] != '\0' && k < sizeof(clean) - 1u; i++) {
        char c = name[i];
        clean[k++] = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? c : (c >= 'A' && c <= 'Z') ? (char)(c + 32) : '-';
    }
    clean[k] = '\0';
    snprintf(out, size, "%s/%02u-%s.wav", dir, (unsigned)slot + 1u, clean);
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: render <out dir> <slot 1-96 | all>\n");
        return 2;
    }
    const char *dir = argv[1];
    bool all = strcmp(argv[2], "all") == 0;
    int only = all ? 0 : atoi(argv[2]);
    for (uint8_t slot = 0; slot < TILES_PRESET_FACTORY_SLOTS; slot++) {
        char name[TILES_PRESET_NAME_MAX + 1u];
        uint8_t tag = tiles_preset_name(slot, name);
        if (name[0] == '\0' || (!all && slot + 1 != only)) {
            continue;
        }
        const phrase_t *ph = &k_phrases[tag == TILES_TAG_BASS                               ? 0
                                        : tag == TILES_TAG_KEYS                             ? 1
                                        : tag == TILES_TAG_PAD || tag == TILES_TAG_TEXTURE ? 3
                                                                                            : 2];
        tiles_audio_engine_init(BEND_RANGE, 307u, NULL);
        tiles_audio_engine_set_tempo((float)BPM);
        tiles_audio_engine_set_patch(1u, slot); /* track 2: the MPE channels' */
        char path[512];
        file_name(path, sizeof(path), dir, slot, name);
        s_wav = fopen(path, "wb");
        if (s_wav == NULL) {
            perror(path);
            return 1;
        }
        s_frames = 0u;
        s_peak = 0.0;
        wav_header(0u);
        play(ph);
        fseek(s_wav, 0, SEEK_SET);
        wav_header(s_frames);
        fclose(s_wav);
        double db = 20.0 * log10(s_peak > 1e-9 ? s_peak : 1e-9);
        tiles_audio_master_t m = tiles_audio_engine_master();
        printf("%s\t%s\t%.1f s\tpeak %.1f dBFS\t%s\t%s%s\n", path, ph->kind, (double)s_frames / RATE, db,
               tiles_tag_name(tag), m.knee > 0u ? "LIMITED" : "", db < -60.0 ? "\tSILENT" : "");
    }
    return 0;
}
