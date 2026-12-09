/* What the display draws for a sound, from TILES's own engine (the board's
 * code as WebAssembly, tools/web_engine): a factory slot, or any sound's
 * preset record as PRESET GET returns it (shared/protocol/README.md,
 * "Presets"). README.md has how to use them. */

var N = 96;

/**
 * Loads the engine (tiles_engine.wasm, beside this file) for its pictures.
 * @param {string | URL | ArrayBuffer} source its URL, or its bytes
 */
export function loadEngine(source) {
  var bytes = source instanceof ArrayBuffer ? Promise.resolve(source)
    : fetch(source).then(function (r) { return r.arrayBuffer(); });
  return bytes.then(function (b) { return WebAssembly.instantiate(b, {}); }).then(function (got) {
    var lib = got.instance.exports;
    if (lib._initialize) lib._initialize();
    lib.te_init();
    return lib;
  });
}

function floats(lib, ptr, n) { return Array.from(new Float32Array(lib.memory.buffer, ptr, n)); }

function cstr(lib, ptr) {
  var m = new Uint8Array(lib.memory.buffer), t = "";
  for (var i = ptr; m[i]; i++) t += String.fromCharCode(m[i]);
  return t;
}

/** The factory sounds, by engine: [{slot, name, engine}], empty slots left out. */
export function factorySounds(lib) {
  var list = [];
  for (var s = 0; s < lib.te_slots(); s++) {
    var name = cstr(lib, lib.te_name(s));
    if (name) list.push({ slot: s, name: name, engine: lib.te_engine(s) });
  }
  return list;
}

/** A factory slot's picture (0-95). */
export function pictureFromEngine(lib, slot) {
  var w = floats(lib, lib.te_wave(slot), 2);
  return {
    slot: slot, engine: lib.te_engine(slot), frames: floats(lib, lib.te_frames(slot), 8 * N),
    wave: w[0], wavePressure: w[1],
    ops: floats(lib, lib.te_fm_ops(slot), 12), grain: floats(lib, lib.te_grain(slot), 8),
    bowed: lib.te_bowed ? floats(lib, lib.te_bowed(slot), 5) : [0, 8, 0.13, 0.5, 3]
  };
}

/**
 * Any sound's picture from its 508-byte preset record.
 * @param {Uint8Array} rec
 */
export function pictureFromRecord(lib, rec) {
  if (!rec || rec.length < 508 || rec[0] !== 0x54 || rec[1] !== 0x50) throw new Error("not a TILES preset record");
  var dv = new DataView(rec.buffer, rec.byteOffset, rec.byteLength);
  var f = function (at) { return dv.getFloat32(at, true); };
  var engine = rec[3], bank = rec[14];
  var frames = lib.te_bank_frames ? floats(lib, lib.te_bank_frames(bank), 8 * N) : floats(lib, lib.te_frames(0), 8 * N);
  var ops = [];
  for (var k = 0; k < 6; k++) {
    var op = 260 + k * 21, coarse = rec[op + 18] === 0 ? 0.5 : rec[op + 18];
    ops.push(engine === 1 ? coarse * (1 + rec[op + 19] / 100) : 1, engine === 1 ? rec[op + 16] / 99 : 0);
  }
  /* Grain floats from byte 192: size, density, jitter, spray, scan, ... size_pressure (12), density_pressure, spray_pressure. */
  var g = function (i) { return f(192 + 4 * i); };
  var grain = engine === 2 ? [g(0), g(1), g(3), g(4), g(2), g(12), g(13), g(14)] : [120, 30, 0.2, 0, 0.5, 0, 0, 0];
  /* A bowed sound's block from byte 260: material, modes, then floats from 264 (position 1, decay 4, brightness 5). */
  var bowed = engine === 3 ? [rec[260], rec[261], f(268), f(284), f(280)] : [0, 8, 0.13, 0.5, 3];
  return { slot: -1, engine: engine, frames: frames, wave: f(20), wavePressure: f(24), ops: ops, grain: grain, bowed: bowed };
}

/**
 * A wavetable's picture, for a selector: its eight frames as a wavetable
 * sound shows them, a held note sweeping through them as pressure rises.
 * A factory one (0-10) from the engine; an imported one from its bytes
 * (WAVETABLE GET, or ../protocol/wavetable.js before it's sent).
 * @param {object} lib the engine (loadEngine())
 * @param {number} bank a preset's byte 14
 * @param {Uint8Array} [bytes] an imported one's 16,384 bytes
 */
export function pictureOfWavetable(lib, bank, bytes) {
  var frames;
  if (bytes && bytes.length >= 16384) {
    var dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength), peak = 1e-6;
    frames = [];
    for (var f = 0; f < 8; f++) {
      for (var i = 0; i < N; i++) {
        var v = dv.getInt16(2 * (f * 1024 + Math.floor(i * 1024 / N)), true) / 32768;
        frames.push(v);
        peak = Math.max(peak, Math.abs(v));
      }
    }
    frames = frames.map(function (v) { return v / peak; });
  } else {
    frames = floats(lib, lib.te_bank_frames(bank), 8 * N);
  }
  return { slot: -1, engine: 0, frames: frames, wave: 0, wavePressure: 1, ops: [], grain: [120, 30, 0.2, 0, 0.5, 0, 0, 0],
           bowed: [0, 8, 0.13, 0.5, 3] };
}

/** A record from PRESET GET's hex lines, joined (anything not hex ignored). */
export function recordFromHex(hex) {
  var h = String(hex).replace(/[^0-9a-fA-F]/g, ""), b = new Uint8Array(h.length >> 1);
  for (var i = 0; i < b.length; i++) b[i] = parseInt(h.substr(2 * i, 2), 16);
  return b;
}

/**
 * Plays notes in the engine on this thread and hands back its output, only
 * for the line in front when there's no TILES audio to show (a demo).
 */
export function engineScope(lib) {
  var buf = new Float32Array(768);
  return {
    setSlot: function (slot) { lib.te_set_patch(0, slot); },
    noteOn: function (ch, note, velocity) { lib.te_midi(0x90 | (1 + (ch & 7)), note, velocity); },
    pressure: function (ch, p) { lib.te_midi(0xD0 | (1 + (ch & 7)), Math.round(Math.max(0, Math.min(1, p)) * 127), 0); },
    noteOff: function (ch, note) { lib.te_midi(0x80 | (1 + (ch & 7)), note, 64); },
    /** About a frame's worth (768 samples, mono). */
    render: function () {
      for (var b = 0; b < 6; b++) {
        var o = new Float32Array(lib.memory.buffer, lib.te_render(128), 256);
        for (var i = 0; i < 128; i++) buf[b * 128 + i] = 0.5 * (o[2 * i] + o[2 * i + 1]);
      }
      return buf;
    }
  };
}
