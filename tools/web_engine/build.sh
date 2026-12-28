#!/bin/bash
# TILES's sound engine as WebAssembly (README.md):
#   tools/web_engine/build.sh                 # -> dist/web_engine/tiles_engine.wasm
# Needs wasi-sdk (github.com/WebAssembly/wasi-sdk); WASI_SDK points at it.
set -euo pipefail
cd "$(dirname "$0")/../.."

WASI_SDK=${WASI_SDK:-$HOME/opt/wasi-sdk-34.0-arm64-macos}
OUT=dist/web_engine
mkdir -p "$OUT"

# The engine as firmware/test/run.sh builds it for the host tests.
F=firmware/src
SRC="$F/audio/audio_engine.c $F/audio/master.c $F/audio/factory_presets.c $F/audio/fm_patches.c \
$F/audio/fm_voice.c $F/audio/fx.c $F/audio/fx_memory.c $F/audio/grain_patches.c $F/audio/grain_tape.c $F/audio/grain_voice.c $F/audio/bowed_patches.c $F/audio/bowed_string.c $F/audio/bowed_voice.c $F/audio/bubble_patches.c $F/audio/bubble_voice.c $F/audio/piano_voice.c $F/audio/piano_set.S \
$F/audio/presets.c $F/audio/sampler.c $F/audio/drum_synth.c $F/audio/synth_voice.c $F/audio/wavetable.c \
$F/audio/wavetable_banks.c $F/storage/kv_store.c $F/storage/flash_staging.c"

# A reactor: no main; the page calls _initialize, then te_init.
# shellcheck disable=SC2086
"$WASI_SDK/bin/clang" --target=wasm32-wasip1 --sysroot="$WASI_SDK/share/wasi-sysroot" \
    -std=c11 -O2 -D_DEFAULT_SOURCE -mexec-model=reactor -Wl,--strip-all \
    -I$F/audio -I$F/services -I$F/storage \
    tools/web_engine/web_engine.c $SRC -o "$OUT/tiles_engine.wasm"
ls -l "$OUT/tiles_engine.wasm"
