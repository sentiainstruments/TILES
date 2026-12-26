#!/bin/bash
# Builds the audition player with the sounds of sounds.inc set over a few
# factory slots, in a copy: TILES's own list isn't touched.
#   build.sh <work folder>         ->  <work folder>/play
#   build.sh <work folder> today   TILES's own sounds, nothing over them
set -euo pipefail
cd "$(dirname "$0")/../../.."
W="$1"
rm -rf "$W/src"
mkdir -p "$W"
cp -R firmware/src "$W/src"
cp tools/sound_clips/candidates/play.c "$W/"
[ "${2:-}" = today ] || python3 - tools/sound_clips/candidates/sounds.inc "$W/src/audio" <<'PY'
import re, sys
parts = dict(re.findall(r"^//== (\w+)\n(.*?)(?=^//== |\Z)", open(sys.argv[1]).read(), re.S | re.M))
p = sys.argv[2] + "/factory_presets.c"
s = open(p).read()
fm = open(sys.argv[2] + "/fm_patches.c").read()
macros = fm[fm.index("#define OPK"):fm.index("const tiles_fm_patch_t g_fm_factory")]
a = "/* Heard only under the sounds that name them (patch.layer). */"
s = s.replace("};\n\n" + a, parts["sounds"] + "};\n\n" + a, 1)
at = s.index("\n};", s.index("const synth_patch_t g_factory_layers"))
s = s[:at + 1] + parts["layers"] + s[at + 1:]
at = s.index("const synth_patch_t g_factory_presets[")
s = s[:at] + macros + parts["fm"] + s[at:]
s = re.sub(r"_Static_assert\(L_COUNT.*\n", "", s)
open(p, "w").write(s)
p = sys.argv[2] + "/presets.h"
s = open(p).read()
n = parts["layers"].count(".amp =")
s = re.sub(r"(TILES_PRESET_FACTORY_LAYERS )(\d+)u", lambda m: m[1] + str(int(m[2]) + n) + "u", s)
open(p, "w").write(s)
PY
F="$W/src"
# shellcheck disable=SC2046
cc -std=c11 -O2 -w -D_DEFAULT_SOURCE -I"$F/audio" -I"$F/services" -I"$F/storage" "$W/play.c" \
    $(for f in audio_engine master factory_presets fm_patches fm_voice fx fx_memory grain_patches grain_voice \
        bowed_patches bowed_string bowed_voice bubble_patches bubble_voice presets sampler drum_synth synth_voice wavetable \
        wavetable_banks; do echo "$F/audio/$f.c"; done | sed 's/ /\\ /g') \
    "$F/storage/kv_store.c" "$F/storage/flash_staging.c" -lm -o "$W/play"
