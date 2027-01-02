# services/

The behavior layer: turns raw sensor data into notes, expression, light
and haptics, and turns player gestures into modes and menus. Depends on
`drivers/`, `board/` and `midi/`. Every module has an `init()` called
once from `main.c` in boot order, and a `scan()` (or `service()`)
called once per main-loop pass. Nothing blocks.

`HISTORY.md` holds the full development log (every change, the
hardware findings behind it and the feedback that prompted it). Read it
before re-tuning a constant or reviving an approach that was dropped.

## Modules

**Input**

| Module | Role |
|---|---|
| `touch` | Both MPR121s → per-pad touched state: a finger sensed, or its key pressed (`hall`), so a dry finger plays too; `tiles_touch_is_held()` bridges a dropout, `tiles_touch_is_sensed()` is the electrode alone. Sets a controller up again if it resets, or if its charge no longer fits (set with a finger on a pad). |
| `hall` | 24 TMAG5273s through the muxes → per-pad X/Y/Z and depth. Touched pads are read every pass (X/Y/Z); the rest round-robin (Z only, each about every 25 ms, which is how late a press with no finger sensed can be). A key past the strike depth twice in a row, toward the sensor, tells `touch` it is pressed; one with no finger sensed for 15 s (`key.pressed_dropout_ms`; 0: touch alone) is let go. One mux channel left open between reads. Rest baseline kept true by `rest_guard`; sensors that fail or reset are set up again while no pad is touched. |
| `buttons` | 6 function buttons (debounced) and their LEDs. Owns both PCA9685s (shared with haptics), and checks them every 250 ms: one found asleep (it lost power on its own) is set up again and the motors rewritten. |
| `pedal` | 1/4" jack: sustain (CC64) or expression (CC11); sustain style SYNTH (CC64) or HOLD (TILES holds notes). |
| `power` | Power mode from the TPS2121 status pin + USB → budgets, LED ceiling, haptic voices, CV permission. |

**Playing**

| Module | Role |
|---|---|
| `expression` | Touch + Hall fusion: strike detection, velocity, pressure, release velocity, melodic harmonics, MPE channel allocation; feeds `bend_core`. Holds the five response curves (`expression.curve.*`: velocity, aftertouch, pitch bend, release, and slide: the tilt along the key), the Deck's pads use the velocity one too. |
| `press_after` | Pressure counted from where the strike settled, by the rule TILES's own sounds follow (`../audio/synth_dsp.h`, `synth_press_added()`), for `expression.pressure_mode` = `aftertouch`: 0 while a finger lands and holds, then only what the hand adds; easing off and leaning in swells again. MIDI and CV follow it (Melodic, Bass, Arp, Duet's chords, Prism); the motors keep the whole press. `full_press`, the default: everything follows the whole press. |
| `response_curve` | The app's two-point curve: the output at 1/3 and 2/3 of the input, the ends fixed, a monotone cubic Hermite between (the companion app's `ResponseCurveEditor`, the same maths). The straight line leaves every caller's old maths exact. Pure; tested against the app's drawing (`test_response_curve.c`). |
| `tune` | The feel constants (sensor averaging, the automatic per-pad depth gain, strike, velocity, pressure, key and touch timing, bend, vibrato, press path learner) as one live table every mode reads. `TUNE` over USB changes them until power-off; the calibration studio (`tools/studio/`) drives it. Defaults and why: `tune.h`, and `bend_core.c` for bend. |
| `bend_core` | Per-note pitch bend from sideways tilt (and slide from the tilt away), with its smoothing, baseline, deadzone and vibrato, in three modes (`expression.pitch_bend_mode`: `legacy`, `cosine`, `path`, the default), and each pad's press path learned from its strikes. No hardware; tested, and recorded captures replay through it in all three modes. |
| `note_map` | Pad → note: scales (picker order), key, octave, bass guitar frets, chord strip + melody grid. |
| `mpe_alloc` | Pure MPE channel choice / steal order (MMA RP-053 3.2). Tested. |
| `midi_channels` | The 16-channel map: fixed parts (drums 10, game 11, chord 12, sequencer 13-16), pool 2-9 shared by a claiming part (none now) and the live MPE zone. Tested. |
| `midi_clock` | External MIDI clock or tap tempo → one pulse counter. |
| `cv_gate` | Monophonic MIDI-to-CV (1 V/oct, pressure, gate). Off unless external power and explicitly enabled. |
| `haptics` | Per-pad motor envelopes: kick, gap, sustain; a click (kick only, for picks and signals no note-off ends); touch pulse (a finger lands: a click), half of it for what TILES does under a finger (a tick); the power mode's motors (4 on USB) as so much full power, which strikes and beats take whole and held notes share evenly, so a fifth note quiets none; kick starts 15 ms apart, never more than 30 ms late (60 in a crowd, then no knock). In standalone a played pad moves as its own note sounds (`tiles_haptics_trigger_note()`), only on the screen it was struck on (`tiles_haptics_set_screen()`): in a menu or on another screen a held note is quiet. On the drums' screen a hit is a strong knock on its pad, then as loud as that drum rings while the finger stays (`tiles_haptics_trigger_drum()`); a finger resting there 200 ms feels the tape's hits the same, one that plays feels its own alone, and a pad nobody touches is still; in controller mode the sustain is the hand's velocity and pressure. A beat on the pads (`tiles_haptics_beat()`): up to 8 motors, 4 on USB, under the fingers first, the middle of them on the beat; a note struck into it takes its motor, and while the ticks are felt a landing finger doesn't click. Strikes and beats start at full power, then drop to the strength set. |
| `feel_core` | The feel, no hardware: a note's energy against its own recent peak, the hand's share, the edge, and a lead for the motor's lag, into a drive; a sound's knock; which pads a beat takes. `TEST FEEL` tries one on everything played. |

**Modes, menus, display**

| Module | Role |
|---|---|
| `op_mode` | The mode menu (from pad 1 on, each mode in its own colour; each mode's underglow its colour, or in standalone the selected track's) and the modes: melodic, Duet (chord + melody), sequencer, bass guitar, Ableton, plus the switch into drums / Volca (`drum_seq`), Prism (`harmony`), Bouncing notes (`bounce`) and the physics modes (`physics`). Pattern bank, captures, Live transport. Modes and keys: below. |
| `physics`, `physics_core` | The physics modes: Ripples (stones that drop every bar, rings playing on the sixteenths), Sand (a melody poured in sand: pile height = pitch, a triplet playhead), Orbits (planets round a sun in whole-beat periods), Newton's cradle (knocks on the beat for ever). One set of moves (what you place loops and stays lit, strike it again to remove it; circle + hold clears; square = the mode's other physics), the shared tempo pulled onto the clock's grid, MIDI channel 11. The simulations are `physics_core` (no hardware; tested). |
| `bounce`, `bounce_core` | Bouncing notes: 12 lanes (6 shown, circle + "-"/"+" scroll), a ball bouncing in each from a height of 1-4 pads, playing the lane's scale note when it lands; on the shared clock, MIDI channel 11. The physics is `bounce_core` (no hardware; tested). |
| `harmony`, `harmony_core` | Prism mode: a chord machine; a chord type and extensions on the right shape the root played on the left. Chromatic roots (columns 1-3); voicing (column 4), quality (column 5) and extensions (column 6), pressed by depth and latched onto the sounding chord; root bass; at most 6 notes, a track's voices (a bigger chord leaves out the root the bass has, then the fifth); pedal strum; key lock from the scale (roots outside it dark and silent, chords unchanged). The chord maths is `harmony_core` (no hardware; tested). |
| `light_effects` | The light effects while playing (Settings, Light): each note lights its pad and the pads around it, mechanical-keyboard style, drawn by `lighting` over the normal look. No hardware; tested. |
| `rest_guard` | A pad's rest position: slow drift, a re-zero when an untouched key reads pressed for 0.6 s, and silence for a pad touched while its rest was taken until it's seen at rest. No hardware; tested. |
| `drum_strike` | A drum pad's hits, for both drum sequencers (`drum_seq`, `deck`): the depth reached a fixed time after the strike depth is the velocity, and the key half way back up makes the pad ready again. Live tuning `drum.*`; `TEST DECK HITS <n>` shows the last hits as read. No hardware; tested. |
| `strike_settle` | When a struck pad's note can go: as soon as its velocity is known (the key stopped going down, or the depth score is full), at most the 20 ms follow-through after the strike depth. Used by `expression` and `harmony`. No hardware; tested. |
| `play_state` | Mode, scale, key, octave, the drum kit and each track's sound with its effects, the volumes and the tempo saved to flash (through `storage/log_store`, never erasing while the clock runs) and restored at power-up. Tested natively. |
| `drum_kit` | The drum track's kit: which one plays (the sampler, one of the drum machine's six, or the mix), the mix (each drum from any of those, `tiles_drum_kit_set_mix()`), the selected drum, each kit's own tune for each drum (the first two kits' decay too) and the velocity each drum's new steps take, sent to the engines (`tiles_sampler_shape()`, `tiles_drum_synth_shape()`) and saved by `play_state` with the drum track's effects, the whole kit's and each drum's own. Without the pads: `TEST DECK KIT <1-8>`, `TEST DECK MIX <drum> <kit>`, `TEST DECK DRUMFX <drum><effect> <0-201>` (0 the kit's, else 1 + its 200ths). Tested natively (`test_play_state.c`). |
| `drum_seq` | Drum mode (and Volca mode: the same, each drum a C on its own MIDI channel 1-16, purple): 16 or 32 steps (two pages, diamond flips) on columns 1-4, 8 drums on columns 5-6 (tap selects, push plays, circle + push rolls), banks of 8 in Drum Rack order, MIDI channel 10, saved through `storage/log_store`. The first bank's 8 drums also play the sampler's 8 slots in TILES's own sound (`../audio/README.md`). The step engine, layout and save format are `drum_pattern` (no hardware; tested). |
| `octave_control` | "-"/"+" octave shift and transpose mode. |
| `arp`, `arp_core` | The Arp layout: the pads held play one at a time, lowest up and round again, an eighth apart, on the song's grid or at the tempo from the first press. `expression` hands it note-ons and note-offs; bend and pressure stay the pad's own. The order and the steps are `arp_core` (no hardware; tested). |
| `expression_control` | Square: pitch bend toggle (on at every start), the Settings menu (below); circle + square: MPE on/off. |
| `lighting` | Pad LEDs and underglow; power-derived brightness ceiling; idle colors by note role; indicator priority on the underglow; on touched pads, every mode: hue turns toward Sentia blue with pressure, brightness swells down with bend; LED intensity (Settings, Feel) scales pads, underglow and button LEDs. |
| `standby` | Screensaver animations and deep sleep; circle holds. |
| `sound_menu` | Standalone mode's sound and effects menus on the diamond (see "Sound menus"). |
| `menu_order` | Where each mode sits on the mode menu, each sound on the sound menu's pages and each drum on the drum pads: orders the companion app changes (`MENU` over USB), saved in the content store, so none is tied to a pad. A mode keeps its name, a sound its preset slot, a drum its number (sampler slot, drum machine model, Drum Rack note); only the place moves. The drum order serves both drum pad areas, drum mode's and the drum track's: two columns on the right, in reading order. Tested on the computer (`test/test_menu_order.c`). |
| `deck`, `deck_core` | Standalone's home, the Deck: a tape recorder of four synth tracks and a drum track (see "The Deck"). The tapes, their playback (launches on the bar, the steps' stop and play on thirty-seconds) and the takes are `deck_core` (no hardware; tested); the board side, screens, keys, saving, is `deck`. |
| `show_link` | Show takeover: a computer's light show (Show Control) streams the music as SysEx and, while it does, owns every LED (see "Show link"). |
| `boot_sequence` | Power-on animation (+ a Hall baseline recapture); its last pulse shows the device mode, and triangle during it switches it. |
| `device_mode` | Controller or standalone mode (below): read before USB starts; a switch saves and restarts. |
| `game_mode` | Snake, Tile Breaker, Tile Drop, Paddle, Echo. |
| `pixel_font` | 4x4 font for the marquee and the transpose display. |
| `debug_mode`, `crash_indicator` | Crash recorder and watchdog; red underglow after a crash reboot. |

## Modes and keys

Triangle opens the mode menu: the modes from pad 1 on, row by row, each in
its menu colour (`MENU_SLOTS` in `op_mode.c`). The first nine are in both
device modes, on the same pads in both; the rest are controller mode's.
That's the order TILES ships with: the companion app can put any mode on any
pad, or take it off the menu (`menu_order`, `MENU MODES`); melodic always
stays, the way back. The table is the default; Show desk (violet, below) is
not on it.

| Pad | Mode |
|---|---|
| 1 | Melodic (magenta, default; in controller mode its underglow is that mode's colour) |
| 2 | Duet (pink: chords on columns 1-2, melody on 3-6) |
| 3 | Bass guitar (lilac: rows = strings, columns = frets, "-"/"+" shift the frets) |
| 4 | Prism (blue: chord machine, `harmony`) |
| 5 | Bouncing notes (lime, `bounce`) |
| 6 | Newton's cradle (steel) |
| 7 | Sand (sand) |
| 8 | Ripples (water: soft crests with a fading wake; the stone, each ripple's root, ultramarine and breathing with the bar) |
| 9 | Orbits (night sky) |
| 10 | Arp (green roots, aqua fifths: melodic's grid, the pads held played in turn, `arp`) |
| 11 | Controller mode only, as the rest: Sequencer (scarlet) |
| 12 | Drums (orange steps, amber drum pads: 16/32 steps on channel 10, Drum Rack order) |
| 13 | Volca (cyan: a drum per channel) |
| 14 | Ableton (teal: Session View clip grid) |

Standalone's drum track shows a menu of its own under triangle: the drum
layouts from pad 1 (`DRUM_SLOTS` in `op_mode.c`), the drum sequencer for now.

Every mode but melodic can be taken off the menu (settings `modes.*`);
removing the one in use returns to melodic. The current mode pulses white.
A pick takes effect when the finger lifts, so it can't play a note in the
new mode. Melodic, Arp, bass guitar and chord play through `expression`; the
sequencer, Ableton and drums draw the whole grid themselves. Song mode
(a 24-slot looper, beta) was removed on 2026-11-23: the Deck takes its job
(`docs/architecture/standalone-recorder.md`); a saved Song mode comes up as
melodic, and its setting `modes.song` stays, inert.

| Keys | Does |
|---|---|
| triangle | mode menu (toggle) |
| circle + triangle | Settings on its scales (drums: the other step page); cancels a step edit or capture |
| square, held 0.4 s | Settings |
| diamond | Live transport: click = play (nothing while Live plays), hold 2 s = record. Standalone mode: the sound menu instead, held 0.4 s the effects menu (below). Sequencer: pattern bank |
| circle + diamond | Live transport: stop; ends a Live recording started from Ableton mode. Sequencer: capture. Standalone mode: nothing |
| "-" / "+" | octave. Sequencer, drums, Bouncing notes: stop/start what's shown ("-" twice rewinds; "+" starts the clock when none comes in, at 120 BPM without a tapped tempo); circle first = length (drums: previous/next 8 drums; Bouncing notes: a lane). The physics modes: stop/start. Bass guitar: frets. Ableton: pan the 5-track window |
| circle | tap tempo when no external clock, in every controller mode but Show desk: four taps. With nothing playing it only sets the tempo |
| the encoder's turn (First Edition) | controller mode: the tempo, 1 BPM a detent, when no external clock; with shift, nothing. Standalone: `standalone-recorder.md` |

| Key lights | Say |
|---|---|
| triangle | on: the mode menu is open. A slow pulse: something plays that this mode doesn't show. Drums: the other step page |
| diamond | on: the clock runs. A double blink: record armed. Sequencer: on in the pattern bank, a pulse while capturing |
| square | bend on, or the mode's other physics |
| circle | the beat |
| "-" / "+" | the octave, one to three pulses. With a transport: "-" stopped, "+" playing. Bass guitar and Ableton: "+" while the frets or the window are past the first |

**Sequencer.** 4 lanes at once, each on its own channel (`midi_channels.h`),
each playing one of 6 patterns from the pattern bank (row = lane, column =
pattern; circle + tap saves to flash, circle + hold 3 s deletes). Step view:
tap = arm, hold = pitch, keep holding = probability, circle + step =
ratchet. Up to 4 notes per step; a step is a sixteenth (6 clocks) from
`midi_clock`; starts land on the beat. Lanes keep playing in every mode.
Notes are fitted to the current scale as they play; storage never changes.
Capture records into the viewed lane at the running tempo, additively.

**Persistence.** Patterns are in flash
(`storage/flash_map.h`); mode, lane patterns and running lanes survive a
crash reboot (`__uninitialized_ram`, `tiles_op_mode_init()`).

## Rules the modules share

- **Who owns the LEDs.** Normal play draws through `lighting.c`
  (`set_pad_press`). Anything that takes over the display (standby,
  boot animation, menus, games, sequencer/Ableton views) claims
  it with `tiles_lighting_set_standby_active()` /
  `tiles_buttons_set_standby_active()` and draws with the standby
  setters. Crash, debug, pattern-confirmation and capture indicators
  write the underglow directly through a fixed priority chain in
  `lighting.c`. Above all of them (but the crash indicator) is the show
  takeover (`tiles_lighting_set_show_active()`): its own colours and
  written record, so the modes switching the standby path underneath
  can't take the LEDs back.
- **Who owns the pads and buttons.** A module that uses the grid or
  "-"/"+" for its own purpose says so (`*_owns_pad_grid()`,
  `*_owns_octave_buttons()`, `tiles_game_mode_is_active()`), and the
  others stand down: `expression.c` starts no new strike,
  `octave_control.c` ignores "-"/"+", `main.c` holds standby off (its
  idle minute starts when the owner lets go, not at the last touch before
  it took over). A module
  that stands down keeps its edge tracking current, so a held button
  isn't read as a new press when control returns.
- **Gestures are exact.** Combos check their complete button set (the
  game-mode 4-button hold, debug mode's 3-button hold and circle +
  square must never trigger each other). Clicks resolve on release.
  Menu picks take effect only after the finger lifts.
- **MIDI.** Channel map: `midi_channels.h`. MPE rules (zone declared
  only when idle, RPN 0 after every RPN 6, per-note setup before
  Note-On, Note-Off always sent, pedals on the Master Channel only):
  `expression.c` and `../midi/README.md`. No `printf()` right before a
  MIDI send, and no periodic printing in the loop.
- **Power and safety.** LED brightness and haptic voices come from
  `power.h` and never exceed it; CV/gate needs external power and an
  explicit enable; PCA9685 outputs stay disabled until configured.
- **Persistence.** User-tunable values are settings (`../profiles/`).
  Sequencer patterns are saved to flash by
  `op_mode.c` (`../storage/flash_map.h`). Scale/key/octave and the
  active mode survive a power cycle (`play_state`, saved ~2 s after a
  change) and a crash reboot (`__uninitialized_ram`); running sequencer
  lanes survive only a crash reboot. The drum kit, each track's sound
  and effects, the volumes and the internal clock's tempo (never one from
  outside) come back from flash after either; mutes don't; a track on a sound no
  slot holds (sent by a computer) comes back on its last one from a slot,
  and controller mode, which has no sound, leaves them as saved. Nothing saves while TILES's own sound
  is heard, its tails included (`tiles_usb_audio_is_quiet()`), and no save
  erases flash while the clock runs; with the sound made elsewhere, saves
  go out a page per pass as it runs (`../audio/README.md`).
- **Unmeasured constants.** Most timing and feel constants are marked
  as first guesses in their comments; the measured ones say what
  capture they came from. Re-measure before retuning.

## Controller and standalone mode

| | Controller (Rev A0 starts here) | Standalone (the First Edition starts here) |
|---|---|---|
| For | playing a computer or synth over MIDI/MPE | TILES's own sound (synths, drum sampler) |
| USB | MIDI, settings, console | the same plus a stereo 48 kHz audio input |
| Core 1 | off | the sound, and USB (`../audio/README.md`) |
| Colour (boot pulse) | deep blue, melodic's underglow too | Sentia magenta |
| Underglow in a layout | the mode's colour | the selected track's: rose, blue, green, yellow |

Tap or hold triangle during the boot animation to switch; the pulse turns
the new mode's colour at once. While playing, hold triangle alone for 10 s:
the pads and underglow flash the new mode's colour and TILES restarts into
it. Or the setting `device.mode`
(`controller` / `standalone`; `tools/tiles_control.py mode standalone`).
The USB descriptor differs, so a switch saves and restarts TILES; that
restart skips the animation (a flag in RAM a power cut clears). The mode
is read from the settings in flash before USB starts
(`tiles_settings_persist_peek()`), since the settings load later.

## The Deck

Standalone mode's home (`deck.h`; the design and what's still to come:
`docs/architecture/standalone-recorder.md`). Five tracks, the synth tracks
1-4 and the drums, eight tape slots each; a tape is up to 8 pages of 16
steps, its notes keeping their offset, length and velocity.

| Where | Does |
|---|---|
| Home | columns 1-4 the synth tracks, 5 the drums, 6 the scenes; rows are slots 1-4 (no control reaches 5-8 yet). Tap a tape: it starts or stops at the next bar (nothing playing: the clock starts with it). Hold 1/2 s: its steps. A press selects the slot, and so does the encoder, starting nothing. Scene pad: that row on every track. Circle + a tape, then another pad: copy. Circle + hold 2 s: delete. |
| Steps | columns 1-4 the page's 16 steps , 5-6 the 8 pages (tap: show it; hold 2 s: on or off). **An empty step**, pressed, opens its note picker; one with notes is cleared by a tap and opens it held 1/3 s, its notes sounding. The picker is the tape's layout (melodic's grid, lit as melodic lights it; the step's notes white). A press there (past half travel, never a touch) picks the note, heard, and letting go goes back to the steps; pressed together, up to 4 notes are a chord (velocity: the deepest press). The step's own pad again: back, unchanged; still held, pressed deeper: its velocity. The encoder moves the step's notes in the scale, heard. `steps.hear_pitch` off: picked in silence. |
| Drums | the drum track's sequencer, in its layout and in its steps alike: columns 5-6 the 8 drums (a touch selects one, blue, before any hit; a push plays it, into a take too; with a finger on it the encoder is its tune, `drum_kit`; its decay has no control yet), columns 1-4 the selected drum's 16 steps (a touch: on or off; with a drum's hit still held, at that hit's velocity, which the drum's new steps keep until another held hit sets it, and a step that's on takes it too). Circle held: the 8 pages in the drums' place (tap: show it; hold 2 s: on or off). Steps in the kit's colour, the drums in amber (orange beside a kit near it; in the mix, each its own kit's colour). |
| Anywhere in standalone | circle + diamond: record into the selected (or open) tape: `record.count_in` bars of clicks when stopped, else from the next bar, the metronome on through the take (`record.metronome`); again: the take ends at that bar. `record.time_signature` is the bar: a page plays that many of its 16 steps, the rest dark. A take opens its track in its own layout; the drum track's is its sequencer. Only what the take's track plays goes into it, the physics modes' and Bouncing notes' notes included, and the encoder keeps to that track until it ends. Circle + "-": undo the last of these: a take, a tape deleted or copied over, a set of sounds. |

**Controls and navigation in standalone** (owner, 2026-11-29; the design:
`../../../docs/architecture/standalone-recorder.md`, "Controls and
navigation"; `op_mode.c`'s navigation, `controls.h`, `shift_light.h`): it
boots into Play (melodic). Triangle's click is Home (from a tape's steps
too), and from Home the selected track in its layout; held, the layout
menu (each track remembers its layout; the drum track's menu has the drum
layouts only). Shift + encoder browses
Play, Home, Mix, Sound, Effects, Clock: each detent previews the next (a
screen a column, Play on the left; its colour sweeps across in the turn's
direction and leaves its column lit), letting go of shift lands there.
The encoder picks the track, 1-4 then the drums, on every screen (owner,
2026-12-22), and starts nothing: in Play the track comes up in its layout,
Home and Mix light its column, the effects menu shows it, and the other
screens flash a card with the tracks on their columns. Three exceptions:
in the sound menu it is the sound (owner, 2026-12-23; the highlight moves a
detent at a time, the sound loads and plays once it rests); on Clock the
tempo, 1 BPM; in a step's picker or with a drum held, the pitch (a
drum: a semitone a detent, ±12). Its click (short, nothing done under the push)
confirms (owner, 2026-12-23): the sound menus close, Home and Mix go and
play the track; a push held with a turn, a key or a pad is shift. A key
held through a change ends on the track it began on. The side wheel isn't fitted and does nothing
(owner, 2026-12-22; what that leaves without a control: the design,
"Without the side wheel"). Shift + diamond records and shift + "-" undoes, the sound
menus included. Alone, "-" stops at once and keeps the place ("-" twice: back to
the start), "+" plays from it on the next thirty-second (playing: from the
start again): one tape in its steps, the drums' on the drum track, the
whole song on Home, Mix, Effects and Clock (owner, 2026-12-22), the balls and the
physics modes with it. "+" brings back what "-" stopped, or else the
selected row. "+" is lit while it plays, "-" dim while it's stopped.
Launches from Home still wait for the bar. Mix: a pad sets its column's level in
quarters, shift + a column mutes. Clock: five blocks, each its colour. On
top, two pads by two: tap tempo (white, flashing on the beat), the click
(blue) and the ticks (magenta: the beat felt on the pads, beat 1 longer, on
every screen while the clock runs); dim off, bright on, both off at
power-up. Switched on they start the clock; off, it stops if nothing else
is on it. Under them the bar in green, a pad a beat, four a row, the one it's
at the brightest: a press on its last beat picks the signature (3: 3/4,
4: 4/4, 5-7: eighths), spelled out a moment, blinking while it waits for the
tapes to stop; and the count-in in orange, a pad a bar, the lit one again:
none. Both are the settings `record.time_signature` and `record.count_in`.
The tempo scrolls by in the pixel font on arriving and once it settles
after a turn or taps (while the encoder turns, its tens and units stand
still); a press ends it. The shift light: white shift, orange count-in, red
recording, green playing (on the beat), magenta asleep. Rev A0 takes the
encoder and volume from `../../../tools/controls/`; circle is the
push and shows the light. INFO `nav=` says the screen, `track=` the selected track, `preview=` the
screen a held shift would land on.

Every layout plays the selected slot's synth track (the engine's live
track; a physics mode or Bouncing notes left running keeps the track it
was last shown on); the notes held together are that tape's brush (`TEST DECK STEP` writes it). A
page that's off keeps its notes and drops out of the loop; writing on it
switches it on. A new tape grows a page a bar as a take rolls. Each
track's tapes save to flash two seconds after a change, once the clock
is stopped and nothing sounds (an erase stalls the sound); the brush
alone doesn't count as a change. In a layout the underglow is the selected
track's colour (in the physics modes and Bouncing notes, as bright as what
moves above it), red while a take records, blinking while it waits. Shift is circle or the encoder's push, held;
circle's click stays tap tempo.

## Settings

Square held 0.4 s, on any screen but the layout menu, in both device
modes (`expression_control.h`). "-"/"+" turn its four pages, the page's
number on the top row for half a second. A press past half travel picks
and the menu stays open; triangle or square closes it, and what was
under it comes back.

| Page | Colour | On the pads |
|---|---|---|
| Feel | a row each: magenta, blue, orange, white | haptics, bend, pressure, LED level, each a bar up to its level; a new haptics level knocks, a new LED level shows for a second |
| Scale | magenta | the scales, in `note_map` order |
| Notes | cyan | melodic's note layouts; a resting finger previews |
| Light | amber | the light effects; a resting finger previews |

## Sound menus

Standalone mode, every mode but the sequencer (whose diamond stays the
pattern bank and capture): diamond opens the
**sound menu**, held 0.4 s the **effects menu**; a click closes either. They set the selected track; the encoder
changes it, the underglow in the
track's colour as on Home. The drum track's sounds are its eight kits, the
first eight pads, each its own colour and heard on the kick: the sampler
(orange; a new unit starts on it, and its empty slots play the built-in
kit), the drum machine's six (`../audio/drum_kits.h`), then the **mix**
(rose). While the mix plays, its eight drums light below the kits, on the
first four pads of the lower rows, each in the colour of the kit it comes
from: a press plays one; with one held, a kit pressed is where it comes
from, the kit itself unchanged. All share the track's effects. No DAW
transport here.

- **Sounds:** the 144 preset slots (`../audio/presets.h`), 24 a page, in
  the order the companion app sets (`menu_order`, `MENU SOUNDS`); a sound
  keeps its group's colour and preview note wherever it sits. By default slot by slot: eight groups one after another, bass, keys,
  plucks, leads, strings, pads, textures, bubbles, each its own colour, then the pianos on page 5
  (`../../../docs/architecture/factory-presets.md`, "The groups").
  "-"/"+" step through the pages holding a sound, the top row showing the
  page's number (a pad a page) for half a second. The menu opens on the page of the track's
  sound. A slot written from the computer shows
  its own sound; an empty one stays dark. The track's sound bright, the
  rest dim; a press past half travel picks and plays a short preview on
  the track, and on the sound already picked it confirms: the menu closes
  once every finger is off, as with the encoder's click (a sound whose wavetable is being built previews once it
  plays, ~0.2 s). A new sound brings its own effect amounts. **Shift + a
  pad** of the first four columns (owner, 2026-12-14) loads a set, the
  page's four a column each, onto the four tracks (bass on track 1 ... air
  on 4), and previews the four together; an empty pad leaves its track's sound. A set's sounds
  wait for one another's wavetables (up to 3 s) and go on loading if the
  menu closes. Circle + "-" puts back the sounds from before it with
  their effects, on every track still playing the set; sets tried one
  after another go back to before the first. A sound no preset slot holds
  can't come back.
- **Effects:** a column each: reverb, delay, chorus, drive, crush, pump.
  Bottom row off, then a third, two thirds, full at the top, lit as a
  meter; a press sets that level, pressing deeper adds up to a third more
  (the off pad let go is exactly off). The drum track has them too (owner,
  2026-12-23), dry until set, but no pump: the kick that ducks it is one of
  its own drums, so that column is dark.
- **One drum's effects** (owner, 2026-12-26): diamond held with a drum held
  (its pad in the sequencer, or the mix's in the sound menu) opens the
  effects menu for that drum, the underglow in the selected drum's blue.
  What it takes from the kit shows dim. A press gives it its own amount,
  bright, off included; pressing that same level again gives it back to the
  kit. Each effect on its own: a snare can have its reverb and still
  follow the kit's drive. They stay with the pad, whichever kit plays.
- Planned: the First Edition's encoders (two, maybe three) assignable to
  any of these parameters while playing
  (`../../../docs/architecture/synth-engines.md`).

Colours and the preview notes are first guesses. Built 2026-11-15, not yet
tried on the board.

## Show link

SysEx from the computer, on the MIDI or the DAW port, manufacturer
`0x7D`, sub-ID `0x02` (the DAW script's scene messages are `0x01`); every
value 7-bit:

| Message | Bytes after `F0` | Meaning |
|---|---|---|
| Mode | `7D 02 01 on anim aR aG aB bR bG bB` | takeover on (1) or off (0); animation (below); the main and second colour |
| Look | `7D 02 03 glow len bright tail bed gain speed meter cR cG cB` | underglow: 0 white, 1 main, 2 second, 3 off; strobe length (20-400 ms); pad brightness (15-100%); tail, the pads' decays (0.25-4x, 64 = 1x); bed under the hits (0-3x); meter reach (0.5-2x, 64 = 1x); speed of ripple, rain and chase (0.4-2.5x, 64 = 1x); meter in the colours (1) or white/yellow/red (0); the accent colour |
| Frame | `7D 02 02 kick accent level b1 b2 b3 b4 b5 b6` | sent ~30 times a second and at once on a kick: kick strength (0 none), snare/hat accent (0 none), loudness, six bands low to high (one per pad column) |
| Desk | `7D 02 04 on gR gG gB` + 24 × `r g b` | the show desk (below): on (1) or off; the underglow; each pad's colour, row by row from the top. Sent ~15 times a second while it's on |

While it's on and a message came within 2 s, the underglow strobes on
each kick (white falling toward the main colour, or in a colour) and the
pads play the animation: **0 meter** (each column a bar from its band,
like the standby equalizer), **1 pulse** (the grid in the main colour on
each kick over a dim bed of the second), **2 ripple** (a ring from the
centre on each kick), **3 sparkle** (pads sparking in the accent colour
on snares and hats, a wash on kicks), **4 rain** (drops fall from the top
row: kicks in the main colour, accents in the accent colour), **5 chase**
(a lit column steps across on each kick) or **6 spectrum** (the meter's
bars coloured main to second across the grid, peaks in the accent
colour). Without messages for 2 s it lets go and everything is as it
was. From the app's "on" until its "off" (or 30 min without a message)
standby and deep sleep wait, the pauses between songs included. Pads still play notes
underneath. The decays are first guesses.

## Show desk

Show desk is a mode (controller mode; owner, 2026-12-10), off the menu
TILES ships with: `python3 tools/tiles_control.py menu modes 15 show`.
Picked, and while Show Control's desk messages come (within 2 s), TILES'
pads are its control surface: they talk to the app instead of playing, and
each shows the colour the app sends. Without the app they breathe a dim
violet. The keys keep their jobs everywhere (triangle: the mode menu, the
way out). Show Control only drives unit 4 this way (`TilesDesk.swift`).

Out, on channel 16 and the USB main port only (`tiles_midi_send_main_only`:
not DIN, the sound engine or the parts port, where channels 10-16 would
otherwise go): pads 1-24 as notes 0-23 (row by row from the top), the note
sent once the strike's peak is in (6 ms after crossing the strike depth)
with its velocity; while held, the pad's pressure as CC (its note number),
at most every 20 ms and only on a change of 3.

## Status

- CV/gate and the DAC80502 driver are not yet verified on hardware.
- Per-pad Hall calibration curves, and Hall-depth wake from standby,
  are not built (see `../diagnostics/README.md`).
- **How far a side tilt bends** is `expression.pitch_bend_range`, 1-12
  semitones (3), the same in TILES's own sound and in a receiver
  (`../midi/README.md`); `expression.pitch_bend_sensitivity` is how far
  the key leans for it. The vibrato keeps its own depth.
- **Slide** (CC74) from the tilt away is built (2026-12-21,
  `bend_core`, docs/architecture/synth-engines.md "Slide from the key"): 0
  at rest, up as the key leans away and back to 0 with it, nothing towards
  the player, bend left/right only; always on. Its full tilt is
  `expression.tilt_sensitivity`, apart from the bend's, and
  `expression.tilt_away_gain` (1) makes the tilt away count for more: hands
  lean that way less. Measured on FE-01
  (2026-12-23, `../diagnostics/README.md`).
