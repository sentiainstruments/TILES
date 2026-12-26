# Architecture notes

Design notes that span several parts of the project rather than
belonging to one module.

- [`defaults-and-safeguards.md`](defaults-and-safeguards.md): what the
  sensors drive, the power safeguards and per-mode budgets, LED
  brightness, CV/gate, DIN and pedal polarity, and Hall baseline drift
  compensation. Firmware headers link to its sections.
- [`control-software.md`](control-software.md): how the companion app
  talks to the device (USB vendor interface, the settings table,
  layouts as portable files), what's built, the next steps, and the app
  stack choice.
- [`audio-engine.md`](audio-engine.md): TILES's own sound -- the CPU,
  RAM and flash budget, four tracks plus the drum sampler, the
  guardrails (voices by measured cost, the load guard), the engines,
  reverb and delay, and the USB and DAC outputs and clocks.
- [`synth-engines.md`](synth-engines.md): the wavetable and FM engines,
  the effects, measurements, and the clock plan.
- [`sound-roadmap.md`](sound-roadmap.md): planning 96 presets in 4 pages
  and new engines for breakbeat, bubbly sounds and pads; the headroom.
- [`factory-presets.md`](factory-presets.md): the sound design of the 96
  factory presets: the Sentia sound, a page per genre (techno, EDM, bass
  music, melodic), recipes, and what the engines need first.
- [`warm-sounds-research.md`](warm-sounds-research.md): what makes warm
  polysynth and glossy sounds, and how the twelve factory sounds built
  from it (2026-12-25) are made.
- [`controls-audit.md`](controls-audit.md): every key and combination in
  standalone, and why each sits where it does.
- [`standalone-recorder.md`](standalone-recorder.md): the design of
  standalone mode as a tape recorder: the Deck (4 synth tracks + drums),
  tapes of 16-step pages, recording, shift, the
  metronome.
- [`content-packs.md`](content-packs.md): how sold packs reach a device --
  data content (scales, later layouts) pushed into the content store, code
  content (modes, games) unlocked per unit by signed entitlements -- and
  what's built.

Earlier versions of these notes (the pre-implementation plans) are in
git history: `git log -p docs/architecture/`.
