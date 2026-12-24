#pragma once

/* A factory sound's slot by its name (the pages get rearranged). */
#include "presets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline uint8_t slot_of(const char *name) {
    for (uint8_t s = 0; s < TILES_PRESET_FACTORY_SLOTS; s++) {
        if (g_factory_presets[s].name != NULL && strcmp(g_factory_presets[s].name, name) == 0) {
            return s;
        }
    }
    printf("FAIL: no factory sound named %s\n", name);
    exit(1);
}
