#!/usr/bin/env bash
# Builds and runs the host-buildable firmware tests. No Pico SDK needed.
set -euo pipefail
cd "$(dirname "$0")/.."

cc -std=c11 -Wall -Wextra -Isrc/board test/test_pad_config.c src/board/pad_config.c -o /tmp/sentia_tiles_test_pad_config
/tmp/sentia_tiles_test_pad_config

cc -std=c11 -Wall -Wextra -Itest/stubs -Isrc/board -Isrc/services test/test_note_map.c src/board/pad_config.c src/services/note_map.c -o /tmp/sentia_tiles_test_note_map
/tmp/sentia_tiles_test_note_map

# DIN MIDI: hardware-free queue logic, and the real midi_in.c parser (with tusb/pico time stubbed).
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/midi test/test_din_midi_queue.c src/midi/din_midi_queue.c src/midi/usb_midi_packet.c -o /tmp/sentia_tiles_test_din_midi_queue
/tmp/sentia_tiles_test_din_midi_queue

cc -std=c11 -Wall -Wextra -Itest/stubs -Isrc/midi test/test_midi_in.c src/midi/midi_in.c src/midi/usb_midi_packet.c -o /tmp/sentia_tiles_test_midi_in
/tmp/sentia_tiles_test_midi_in

# USB-MIDI packets: the per-cable framing both USB ports ride on.
cc -std=gnu11 -Wall -Wextra -Isrc/midi test/test_usb_midi_packet.c src/midi/usb_midi_packet.c -o /tmp/sentia_tiles_test_usb_midi_packet
/tmp/sentia_tiles_test_usb_midi_packet

cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_midi_channels.c src/services/midi_channels.c -o /tmp/sentia_tiles_test_midi_channels
/tmp/sentia_tiles_test_midi_channels

cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_arp_core.c src/services/arp_core.c -o /tmp/sentia_tiles_test_arp_core
/tmp/sentia_tiles_test_arp_core
cc -std=c11 -Wall -Wextra -Wpedantic -Itest/stubs -Isrc/services -Isrc/midi test/test_arp.c src/services/arp.c src/services/arp_core.c -o /tmp/sentia_tiles_test_arp
/tmp/sentia_tiles_test_arp

cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_mpe_alloc.c src/services/mpe_alloc.c -o /tmp/sentia_tiles_test_mpe_alloc
/tmp/sentia_tiles_test_mpe_alloc

# Drum sequencer core: layout, Drum Rack notes, steps, repeats, chance, quantized start.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_drum_pattern.c src/services/drum_pattern.c src/services/menu_order.c -o /tmp/sentia_tiles_test_drum_pattern
/tmp/sentia_tiles_test_drum_pattern

# Harmony mode's chord colours, key fitting and glide voicing.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_harmony_core.c src/services/harmony_core.c -o /tmp/sentia_tiles_test_harmony_core
/tmp/sentia_tiles_test_harmony_core
# Prism from the sensors to its notes: every chord, with fingers the electrodes sense, miss or lose for a moment.
cc -std=c11 -Wall -Wextra -Itest/stubs -Isrc/services -Isrc/audio -Isrc/board -Isrc/drivers -Isrc/midi test/test_prism.c src/services/bend_core.c src/services/response_curve.c src/services/harmony.c src/services/harmony_core.c src/services/touch.c src/services/hall.c src/services/rest_guard.c src/services/tune.c src/services/strike_settle.c src/services/note_map.c src/board/pad_config.c -lm -o /tmp/sentia_tiles_test_prism
/tmp/sentia_tiles_test_prism

# Bouncing notes' balls: drop, landings, polyrhythm.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_bounce_core.c src/services/bounce_core.c -lm -o /tmp/sentia_tiles_test_bounce_core
/tmp/sentia_tiles_test_bounce_core

# The physics modes: Ripples, Sand, Orbits, Newton's cradle.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_physics_core.c src/services/physics_core.c -lm -o /tmp/sentia_tiles_test_physics_core
/tmp/sentia_tiles_test_physics_core

# The Deck's tapes: steps, pages, launches on the bar, recording, undo.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_deck_core.c src/services/deck_core.c -o /tmp/sentia_tiles_test_deck_core
/tmp/sentia_tiles_test_deck_core
# Its steps on the pads: the note picker.
cc -std=c11 -Wall -Wextra -Wno-unused-parameter -D_DEFAULT_SOURCE -Itest/stubs -Isrc/audio -Isrc/services -Isrc/storage -Isrc/board -Isrc/midi -Isrc/diagnostics -Isrc/drivers test/test_steps.c src/services/deck.c src/services/deck_core.c src/services/drum_pattern.c src/services/drum_strike.c src/services/note_map.c src/services/pixel_font.c src/services/menu_order.c src/board/pad_config.c -lm -o /tmp/sentia_tiles_test_steps
/tmp/sentia_tiles_test_steps
# The encoder's push: a click, shift, the metronome.
cc -std=c11 -Wall -Wextra -Wpedantic -Itest/stubs -Isrc/services -Isrc/board -Isrc/drivers test/test_controls.c src/services/controls.c -o /tmp/sentia_tiles_test_controls
/tmp/sentia_tiles_test_controls

# The motors: a pad moving as its note does, drums, beats, the power's limits.
cc -std=c11 -Wall -Wextra -Itest/stubs -Isrc/services -Isrc/board -Isrc/drivers -Isrc/audio test/test_haptics.c src/services/haptics.c src/services/feel_core.c src/board/pad_config.c -lm -o /tmp/sentia_tiles_test_haptics
/tmp/sentia_tiles_test_haptics

# TILES's own sound (USB audio): tracks, voices, the guard and the cross-core ring.
SYNTH_SRC="src/audio/audio_engine.c src/audio/master.c src/audio/factory_presets.c src/audio/fm_patches.c src/audio/fm_voice.c src/audio/fx.c src/audio/fx_memory.c src/audio/grain_patches.c src/audio/grain_tape.c src/audio/grain_voice.c src/audio/bowed_patches.c src/audio/bowed_string.c src/audio/bowed_voice.c src/audio/bubble_patches.c src/audio/bubble_voice.c src/audio/piano_voice.c src/audio/piano_set.S src/audio/presets.c src/audio/sampler.c src/audio/drum_synth.c src/audio/synth_voice.c src/audio/wavetable.c src/audio/wavetable_banks.c src/storage/kv_store.c src/storage/flash_staging.c"
# shellcheck disable=SC2086
cc -std=c11 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/services -Isrc/storage test/test_audio_engine.c $SYNTH_SRC -lm -o /tmp/sentia_tiles_test_audio_engine
/tmp/sentia_tiles_test_audio_engine

# shellcheck disable=SC2086
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/services -Isrc/storage test/test_rescue.c ${SYNTH_SRC#src/audio/audio_engine.c } -lm -o /tmp/sentia_tiles_test_rescue
/tmp/sentia_tiles_test_rescue
# The wavetable engine's DSP: band-limiting, filters, envelopes, every factory sound.
# shellcheck disable=SC2086
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/services -Isrc/storage test/test_synth.c $SYNTH_SRC -lm -o /tmp/sentia_tiles_test_synth
# The drum machine: eight models sound, stay under full scale, ring out, follow velocity.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/profiles test/test_mode_overrides.c src/profiles/mode_overrides.c -o /tmp/sentia_tiles_test_mode_overrides
/tmp/sentia_tiles_test_mode_overrides
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Isrc/services test/test_response_curve.c src/services/response_curve.c -lm -o /tmp/sentia_tiles_test_response_curve
/tmp/sentia_tiles_test_response_curve
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/services -Isrc/storage test/test_drum_synth.c src/audio/drum_synth.c -lm -o /tmp/sentia_tiles_test_drum_synth
/tmp/sentia_tiles_test_drum_synth
# The effects: plate, delay, ensemble, overdrive, bit-crush, pump, lending their memory.
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio test/test_fx.c src/audio/fx.c src/audio/fx_memory.c -lm -o /tmp/sentia_tiles_test_fx
/tmp/sentia_tiles_test_fx
/tmp/sentia_tiles_test_synth
# The granular engine: pitch, the cloud, pressure, the tape and its loading.
# shellcheck disable=SC2086
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/services -Isrc/storage test/test_grain.c $SYNTH_SRC -lm -o /tmp/sentia_tiles_test_grain
/tmp/sentia_tiles_test_grain
# The recordings granular sounds play: any read to the bit, the packing's noise.
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio test/test_grain_tape.c src/audio/grain_tape.c -lm -o /tmp/sentia_tiles_test_grain_tape
/tmp/sentia_tiles_test_grain_tape
# The recorded piano: the set, its notes' pitch and touch, the loops, the dampers.
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio test/test_piano.c src/audio/piano_voice.c src/audio/piano_set.S -lm -o /tmp/sentia_tiles_test_piano
/tmp/sentia_tiles_test_piano
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -DTILES_BOWED_PROBE -Isrc/audio -Isrc/services -Isrc/storage test/test_bowed.c $SYNTH_SRC -lm -o /tmp/sentia_tiles_test_bowed
/tmp/sentia_tiles_test_bowed
# The strings' memory: every note its own lines, the slot never taken from a string or a body that rings.
# shellcheck disable=SC2086
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/services -Isrc/storage test/test_strings.c ${SYNTH_SRC#src/audio/audio_engine.c } -lm -o /tmp/sentia_tiles_test_strings
/tmp/sentia_tiles_test_strings
# The presets: the record, the store over a flash that loses power, factory fallback.
# shellcheck disable=SC2086
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/services -Isrc/storage test/test_presets.c $SYNTH_SRC -lm -o /tmp/sentia_tiles_test_presets
/tmp/sentia_tiles_test_presets
# The signature: bubbles, the in-key resonators, the routes, a hybrid's record.
# shellcheck disable=SC2086
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/services -Isrc/storage test/test_signature.c $SYNTH_SRC -lm -o /tmp/sentia_tiles_test_signature
/tmp/sentia_tiles_test_signature
# The master: clean below the threshold, the ceiling never passed, bass-deaf detector, 1 ms late.
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio test/test_master.c src/audio/master.c -lm -o /tmp/sentia_tiles_test_master
/tmp/sentia_tiles_test_master
# Every factory sound's expression: louder and brighter pressed, a tone change slid, bent.
# shellcheck disable=SC2086
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/services -Isrc/storage test/test_mpe.c $SYNTH_SRC -lm -o /tmp/sentia_tiles_test_mpe
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/services -Isrc/storage test/test_sets.c $SYNTH_SRC -lm -o /tmp/sentia_tiles_test_sets
/tmp/sentia_tiles_test_sets
# shellcheck disable=SC2086
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/services -Isrc/storage test/test_clicks.c $SYNTH_SRC -lm -o /tmp/sentia_tiles_test_clicks
/tmp/sentia_tiles_test_clicks
# The menus: Settings (pages, picks, ways in and out) and undoing a set of sounds.
# shellcheck disable=SC2086
cc -std=c11 -O2 -Wall -Wextra -D_DEFAULT_SOURCE -Itest/stubs -Itest -Isrc/audio -Isrc/services -Isrc/storage -Isrc/board -Isrc/midi -Isrc/diagnostics -Isrc/drivers test/test_menus.c src/services/expression_control.c src/services/sound_menu.c src/services/note_map.c src/board/pad_config.c $SYNTH_SRC -lm -o /tmp/sentia_tiles_test_menus
/tmp/sentia_tiles_test_menus
/tmp/sentia_tiles_test_mpe
# The FM engine: DX7 voice data, pitch, modulation, feedback, envelopes, velocity.
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio test/test_fm.c src/audio/fm_voice.c -lm -o /tmp/sentia_tiles_test_fm
/tmp/sentia_tiles_test_fm
# The DX7 bank store: a bank streamed in over a fake flash, a reload, the bad loads.
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/storage test/test_fm_bank.c src/audio/fm_bank.c src/audio/fm_voice.c src/audio/fm_patches.c src/storage/kv_store.c -lm -o /tmp/sentia_tiles_test_fm_bank
/tmp/sentia_tiles_test_fm_bank

# The drum sampler: slot header, loading over a flash that loses power,
# voices streaming back what was loaded.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/audio -Isrc/storage -Isrc/services test/test_sampler.c src/audio/sampler.c src/audio/sample_store.c src/audio/slot_store.c src/audio/sample_slot.c src/audio/grain_tape.c src/storage/kv_store.c -lm -o /tmp/sentia_tiles_test_sampler
/tmp/sentia_tiles_test_sampler
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -D_DEFAULT_SOURCE -Isrc/audio -Isrc/storage test/test_wt_store.c src/audio/wt_store.c src/audio/slot_store.c src/audio/sample_slot.c src/audio/grain_tape.c src/audio/wavetable.c src/audio/wavetable_banks.c src/storage/kv_store.c -lm -o /tmp/sentia_tiles_test_wt_store
/tmp/sentia_tiles_test_wt_store

# The DSP stress test's kernels: each makes finite, non-silent sound.
cc -std=gnu11 -O2 -Wall -Wextra -Wpedantic -Isrc/audio test/test_dsp_bench.c src/audio/dsp_bench.c -lm -o /tmp/sentia_tiles_test_dsp_bench
/tmp/sentia_tiles_test_dsp_bench

# Pressure after the strike (expression.pressure_mode).
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_press_after.c src/services/press_after.c -lm -o /tmp/sentia_tiles_test_press_after
/tmp/sentia_tiles_test_press_after

# Stereo out: which block to fill, and whether one was heard before it was.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/audio test/test_out_queue.c -o /tmp/sentia_tiles_test_out_queue
/tmp/sentia_tiles_test_out_queue
# Drum pads: every hit measured alike, on hits recorded from a real pad.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_drum_strike.c src/services/drum_strike.c src/services/tune.c src/services/bend_core.c src/services/response_curve.c -lm -o /tmp/sentia_tiles_test_drum_strike
/tmp/sentia_tiles_test_drum_strike
# Strike settle: when a struck pad's note can go before the follow-through ends.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_strike_settle.c src/services/strike_settle.c src/services/tune.c src/services/bend_core.c src/services/response_curve.c -lm -o /tmp/sentia_tiles_test_strike_settle
/tmp/sentia_tiles_test_strike_settle

# The live tuning table (TUNE): defaults, ranges, conflicts, reset.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_tune.c src/services/tune.c src/services/bend_core.c src/services/response_curve.c -lm -o /tmp/sentia_tiles_test_tune
/tmp/sentia_tiles_test_tune

# Pitch bend from tilt: settling, straight presses, tilt direction, range, deadzone.
cc -std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off -Isrc/services test/test_bend_core.c src/services/bend_core.c src/services/response_curve.c -lm -o /tmp/sentia_tiles_test_bend_core
/tmp/sentia_tiles_test_bend_core

# The capture replay tool (test/captures/README.md), and every capture saved there.
cc -std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off -Isrc/services test/bend_replay.c src/services/bend_core.c src/services/response_curve.c src/services/tune.c -lm -o /tmp/sentia_tiles_bend_replay
for capture in test/captures/*.csv; do
    if [ -e "$capture" ]; then /tmp/sentia_tiles_bend_replay "$capture" > /dev/null; fi
done

# Sequencer autosave blob: round trip, empty patterns, truncation, damage.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_seq_pattern.c src/services/seq_pattern.c -o /tmp/sentia_tiles_test_seq_pattern
/tmp/sentia_tiles_test_seq_pattern

# Rest guard: a pad's rest position stays true (drift, re-zero, unconfirmed).
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_rest_guard.c src/services/rest_guard.c -o /tmp/sentia_tiles_test_rest_guard
/tmp/sentia_tiles_test_rest_guard

# Light effects: each lights where it should and fades; Off does nothing.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/services test/test_light_effects.c src/services/light_effects.c -lm -o /tmp/sentia_tiles_test_light_effects
/tmp/sentia_tiles_test_light_effects

# MIDI clock: an external Start begins on its first Clock, on a beat boundary.
cc -std=c11 -Wall -Wextra -Wpedantic -Itest/stubs -Isrc/services -Isrc/midi test/test_midi_clock.c src/services/midi_clock.c -lm -o /tmp/sentia_tiles_test_midi_clock
/tmp/sentia_tiles_test_midi_clock | grep -v '^\[midi_clock\]' # its own Start/Stop logging

# Flash store (power-cut simulation) and the settings table on top of it.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/storage test/test_kv_store.c src/storage/kv_store.c -o /tmp/sentia_tiles_test_kv_store
/tmp/sentia_tiles_test_kv_store

# The append-only log under drum mode's pattern (saves without erasing while playing).
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/storage test/test_log_store.c src/storage/log_store.c src/storage/kv_store.c -o /tmp/sentia_tiles_test_log_store
/tmp/sentia_tiles_test_log_store

# Mode, scale, key and octave across a power cycle (on the log above, into the real note map).
cc -std=c11 -Wall -Wextra -Wpedantic -Itest/stubs -Isrc/storage -Isrc/services -Isrc/board -Isrc/audio -Isrc/profiles test/test_play_state.c src/services/play_state.c src/services/drum_kit.c src/profiles/mode_overrides.c src/services/note_map.c src/board/pad_config.c src/storage/log_store.c src/storage/kv_store.c -lm -o /tmp/sentia_tiles_test_play_state
/tmp/sentia_tiles_test_play_state

cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/profiles -Isrc/storage -Isrc/services test/test_settings.c src/profiles/settings.c src/profiles/settings_persist.c src/storage/kv_store.c src/storage/flash_staging.c -lm -o /tmp/sentia_tiles_test_settings
/tmp/sentia_tiles_test_settings

# Content store (custom scales) on its own simulated flash region, into the real note map.
cc -std=c11 -Wall -Wextra -Wpedantic -Itest/stubs -Isrc/storage -Isrc/services -Isrc/board -Isrc/profiles test/test_content.c src/profiles/content.c src/storage/kv_store.c src/storage/flash_staging.c src/services/note_map.c src/services/menu_order.c src/board/pad_config.c -o /tmp/sentia_tiles_test_content
/tmp/sentia_tiles_test_content

# The menus' order (where each mode and sound sits) and its record in the content store.
cc -std=c11 -Wall -Wextra -Wpedantic -Itest/stubs -Isrc/storage -Isrc/services -Isrc/board -Isrc/profiles test/test_menu_order.c src/profiles/content.c src/storage/kv_store.c src/storage/flash_staging.c src/services/note_map.c src/services/menu_order.c src/services/drum_pattern.c src/board/pad_config.c -o /tmp/sentia_tiles_test_menu_order
/tmp/sentia_tiles_test_menu_order

cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/midi test/test_identity.c -o /tmp/sentia_tiles_test_identity
/tmp/sentia_tiles_test_identity

# The computer's sound into the jack's: exact alone, no clipping together, the buffer against two clocks.
cc -std=gnu11 -O2 -Wall -Wextra -Isrc/audio test/test_host_audio.c src/audio/host_audio.c -lm -o /tmp/sentia_tiles_test_host_audio
/tmp/sentia_tiles_test_host_audio

# What a crash leaves in flash: read back, an older record too, and told in INFO's lines.
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc/diagnostics -Isrc/storage test/test_fault_record.c src/diagnostics/fault_record.c src/storage/kv_store.c -o /tmp/sentia_tiles_test_fault_record
/tmp/sentia_tiles_test_fault_record

# The assembled PIO programs: DIN OUT decoded as 8N1 @ 31250 baud, the encoder's steps. Needs a firmware build first
# (pioasm produces the header it reads); skipped with a note if there isn't one yet.
if [ -n "$(find build -name din_midi_tx.pio.h 2>/dev/null | head -1)" ]; then
    python3 test/pio_sim_din_tx.py
    python3 test/pio_sim_quadrature.py
else
    echo "(skipping the PIO programs' tests: no firmware build yet -- see BUILD.md)"
fi
