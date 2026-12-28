#!/bin/bash
# TILES's factory sounds as WAV and MP3 clips (README.md):
#   tools/sound_clips/make_clips.sh            # every sound
#   tools/sound_clips/make_clips.sh 7          # slot 7 only
# Writes dist/sound_clips/ (not in git). Needs cc; ffmpeg for the MP3s.
set -euo pipefail
cd "$(dirname "$0")/../.."

OUT=dist/sound_clips
BIN=/tmp/sentia_tiles_sound_clips
mkdir -p "$OUT"

# The engine as firmware/test/run.sh builds it for the host tests.
F=firmware/src
SRC="$F/audio/audio_engine.c $F/audio/master.c $F/audio/factory_presets.c $F/audio/fm_patches.c \
$F/audio/fm_voice.c $F/audio/fx.c $F/audio/fx_memory.c $F/audio/grain_patches.c $F/audio/grain_tape.c $F/audio/grain_voice.c $F/audio/bowed_patches.c $F/audio/bowed_string.c $F/audio/bowed_voice.c \
$F/audio/bubble_patches.c $F/audio/bubble_voice.c $F/audio/piano_voice.c $F/audio/piano_set.S \
$F/audio/presets.c $F/audio/sampler.c $F/audio/drum_synth.c $F/audio/synth_voice.c $F/audio/wavetable.c \
$F/audio/wavetable_banks.c $F/storage/kv_store.c $F/storage/flash_staging.c"
# shellcheck disable=SC2086
cc -std=c11 -O2 -D_DEFAULT_SOURCE -I$F/audio -I$F/services -I$F/storage tools/sound_clips/render.c $SRC -lm -o "$BIN"

"$BIN" "$OUT" "${1:-all}" | tee "$OUT/clips.txt"
# A sound that plays a drum slot's sample has nothing to play here: dropped.
{ grep SILENT "$OUT/clips.txt" || true; } | cut -f1 | while read -r wav; do rm -f "$wav" "${wav%.wav}.mp3"; done

if command -v ffmpeg >/dev/null; then
    for wav in "$OUT"/*.wav; do
        ffmpeg -loglevel error -y -i "$wav" -codec:a libmp3lame -b:a 192k "${wav%.wav}.mp3"
    done
    python3 tools/sound_clips/page.py "$OUT"
    echo "MP3s and a listening page in $OUT (index.html)"
else
    echo "ffmpeg not found: WAVs only (brew install ffmpeg for the MP3s)"
fi
