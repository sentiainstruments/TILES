/* Every drum of every synthesized kit, struck once, for levels.py: raw
 * float stereo frames to stdout, SECONDS a drum, kit by kit. */

#include "drum_synth.h"

#include <stdio.h>
#include <stdlib.h>

#define BLOCK 16u

int main(int argc, char **argv) {
    uint32_t blocks = 48000u * (uint32_t)(argc > 1 ? atoi(argv[1]) : 4) / BLOCK;
    uint8_t velocity = (uint8_t)(argc > 2 ? atoi(argv[2]) : 110);
    for (uint8_t kit = 0; kit < TILES_DRUM_SYNTH_KITS; kit++) {
        for (uint8_t drum = 0; drum < TILES_DRUM_MODELS; drum++) {
            tiles_drum_synth_init();
            tiles_drum_synth_hit(kit, drum, velocity);
            for (uint32_t b = 0; b < blocks; b++) {
                float l[BLOCK] = {0}, r[BLOCK] = {0};
                tiles_drum_synth_render(0xFFu, l, r, BLOCK);
                for (uint32_t i = 0; i < BLOCK; i++) {
                    fwrite(&l[i], sizeof(float), 1, stdout);
                    fwrite(&r[i], sizeof(float), 1, stdout);
                }
            }
        }
    }
    return 0;
}
