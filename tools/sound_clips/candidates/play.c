/* TILES's own engine playing a score from stdin, for auditions (README.md).
 *   sound <track 0-3> <slot 1-96>   level <track 0-4> <0-1>   tempo <bpm>
 *   <seconds> midi <status> <data1> <data2>
 *   <seconds> drum <drum 0-7> <velocity> [the drum machine's kit, 0 on]
 *   <seconds> end
 * in time order. Writes 48 kHz stereo floats to stdout. */
#include "audio_engine.h"
#include "drum_synth.h"
#include "presets.h"

#include <stdio.h>
#include <string.h>

#define BLOCK 16u

static double s_at;

static void run_to(double seconds) {
    int32_t in[2u * BLOCK];
    float out[2u * BLOCK];
    while (s_at < seconds) {
        tiles_audio_engine_render(in, BLOCK);
        for (uint32_t i = 0; i < 2u * BLOCK; i++) {
            out[i] = (float)in[i] * (1.0f / 2147483648.0f);
        }
        fwrite(out, sizeof(float), 2u * BLOCK, stdout);
        s_at += (double)BLOCK / 48000.0;
    }
}

int main(void) {
    char line[128];
    tiles_audio_engine_init(12u, 307u, NULL);
    while (fgets(line, sizeof(line), stdin) != NULL) {
        unsigned a, b, c;
        double t;
        float v;
        if (sscanf(line, "sound %u %u", &a, &b) == 2) {
            tiles_audio_engine_set_patch((uint8_t)a, (uint8_t)(b - 1u));
        } else if (sscanf(line, "level %u %f", &a, &v) == 2) {
            tiles_audio_engine_set_level((uint8_t)a, v);
        } else if (sscanf(line, "tempo %f", &v) == 1) {
            tiles_audio_engine_set_tempo(v);
        } else if (sscanf(line, "%lf midi %u %u %u", &t, &a, &b, &c) == 4) {
            run_to(t);
            tiles_audio_engine_midi((uint8_t)a, (uint8_t)b, (uint8_t)c);
        } else if (c = 0u, sscanf(line, "%lf drum %u %u %u", &t, &a, &b, &c) >= 3) {
            run_to(t);
            tiles_drum_synth_hit((uint8_t)c, (uint8_t)a, (uint8_t)b);
        } else if (sscanf(line, "%lf %8s", &t, line) == 2) {
            run_to(t);
            return 0;
        }
    }
    return 0;
}
