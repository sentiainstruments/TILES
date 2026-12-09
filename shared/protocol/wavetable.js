/* A TILES wavetable in JavaScript, for the companion app (README.md,
 * "Wavetables"): what WAVETABLE PUT sends, made from a sound's samples as
 * tools/tiles_wavetable.py makes it (cycles of `cycle` samples, eight
 * picked evenly from first to last and blended between when there are
 * fewer, each resampled to 1024, no DC, the whole table normalised), its
 * CRC, a slot name TILES takes, and what WAVETABLE GET's lines hold.
 * Plain JavaScript, no dependencies. */

export var WT_FRAMES = 8;
export var WT_FRAME_SAMPLES = 1024;
export var WT_BYTES = WT_FRAMES * WT_FRAME_SAMPLES * 2;
export var WT_NAME_MAX = 23;
export var WT_DEFAULT_CYCLE = 2048;

/* One period of `n` samples as 1024, through its harmonics (below 512):
 * band-limited and exact for a single cycle. */
function resampleCycle(cycle) {
  var n = cycle.length, m = WT_FRAME_SAMPLES, top = Math.min(Math.floor(n / 2) - 1, m / 2 - 1);
  var out = new Float64Array(m), cosN = new Float64Array(n), sinN = new Float64Array(n);
  for (var k = 0; k < n; k++) { cosN[k] = Math.cos(2 * Math.PI * k / n); sinN[k] = Math.sin(2 * Math.PI * k / n); }
  var cosM = new Float64Array(m), sinM = new Float64Array(m);
  for (k = 0; k < m; k++) { cosM[k] = Math.cos(2 * Math.PI * k / m); sinM[k] = Math.sin(2 * Math.PI * k / m); }
  var mean = 0, j;
  for (k = 0; k < n; k++) mean += cycle[k];
  mean /= n;
  for (var h = 1; h <= top; h++) {
    var a = 0, b = 0;
    for (k = 0, j = 0; k < n; k++, j = (j + h) % n) { a += cycle[k] * cosN[j]; b += cycle[k] * sinN[j]; }
    a *= 2 / n; b *= 2 / n;
    for (var i = 0, q = 0; i < m; i++, q = (q + h) % m) out[i] += a * cosM[q] + b * sinM[q];
  }
  for (i = 0; i < m; i++) out[i] += mean;
  return out;
}

/**
 * The 16,384 bytes of a wavetable from mono samples (-1..1): cycle after
 * cycle, `cycle` samples each (2048, or the whole sound if shorter).
 * @param {Float32Array|number[]} samples
 * @param {number} [cycle]
 * @returns {Uint8Array}
 */
export function wavetableFromSamples(samples, cycle) {
  var len = samples.length;
  if (!len) throw new Error("no audio");
  cycle = cycle || (len >= WT_DEFAULT_CYCLE ? WT_DEFAULT_CYCLE : len);
  var count = Math.floor(len / cycle);
  if (count < 1) throw new Error("shorter than one " + cycle + "-sample cycle");
  var cache = {};
  function frameOf(c) {
    if (!cache[c]) cache[c] = resampleCycle(Array.prototype.slice.call(samples, c * cycle, (c + 1) * cycle));
    return cache[c];
  }
  var frames = [];
  for (var f = 0; f < WT_FRAMES; f++) {
    var at = count > 1 ? f * (count - 1) / (WT_FRAMES - 1) : 0, lo = Math.floor(at), hi = Math.min(lo + 1, count - 1), t = at - lo;
    var a = frameOf(lo), b = frameOf(hi), fr = new Float64Array(WT_FRAME_SAMPLES), mean = 0;
    for (var i = 0; i < WT_FRAME_SAMPLES; i++) { fr[i] = a[i] + (b[i] - a[i]) * t; mean += fr[i]; }
    mean /= WT_FRAME_SAMPLES;
    for (i = 0; i < WT_FRAME_SAMPLES; i++) fr[i] -= mean; /* no DC: TILES builds from harmonic 1 up */
    frames.push(fr);
  }
  var peak = 0;
  frames.forEach(function (fr) { for (var i = 0; i < fr.length; i++) peak = Math.max(peak, Math.abs(fr[i])); });
  if (peak < 1e-6) throw new Error("the cycles are silent");
  var gain = 0.98 / peak, out = new Uint8Array(WT_BYTES), p = 0;
  frames.forEach(function (fr) {
    for (var i = 0; i < fr.length; i++) {
      var v = Math.max(-32768, Math.min(32767, Math.round(fr[i] * gain * 32767)));
      out[p++] = v & 0xff;
      out[p++] = (v >> 8) & 0xff;
    }
  });
  return out;
}

var CRC_TABLE = null;
/** zlib's CRC-32, as WAVETABLE PUT wants it (hex: crc.toString(16).padStart(8, "0")). */
export function crc32(bytes) {
  if (!CRC_TABLE) {
    CRC_TABLE = new Uint32Array(256);
    for (var n = 0; n < 256; n++) {
      var c = n;
      for (var k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
      CRC_TABLE[n] = c >>> 0;
    }
  }
  var crc = 0xffffffff;
  for (var i = 0; i < bytes.length; i++) crc = CRC_TABLE[(crc ^ bytes[i]) & 0xff] ^ (crc >>> 8);
  return (crc ^ 0xffffffff) >>> 0;
}

/** A slot name TILES takes: letters, digits, _ . - (anything else a dash), at most 23. */
export function wavetableName(text) {
  return String(text || "").replace(/[^A-Za-z0-9_.-]+/g, "-").replace(/^-+|-+$/g, "").slice(0, WT_NAME_MAX) || "table";
}

/** The command that starts an import; then send the bytes, then read OK (or ERR ...). */
export function wavetablePutCommand(slot, name, bytes) {
  return "WAVETABLE PUT " + slot + " " + crc32(bytes).toString(16).padStart(8, "0") + " " + wavetableName(name);
}

/** WAVETABLE GET's lines (without OK) back to its bytes. */
export function wavetableFromGetLines(lines) {
  if (!lines.length || lines[0].indexOf("bytes=") !== 0) throw new Error(lines.join(" ") || "no reply");
  var hex = lines.slice(1).join(""), out = new Uint8Array(hex.length / 2);
  for (var i = 0; i < out.length; i++) out[i] = parseInt(hex.substr(2 * i, 2), 16);
  if (out.length !== +lines[0].slice(6)) throw new Error(out.length + " bytes, expected " + lines[0].slice(6));
  return out;
}

/** A wavetable's eight frames, 1024 samples each (-1..1), to draw. */
export function wavetableFrames(bytes) {
  var frames = [];
  for (var f = 0; f < WT_FRAMES; f++) {
    var fr = new Float32Array(WT_FRAME_SAMPLES);
    for (var i = 0; i < WT_FRAME_SAMPLES; i++) {
      var at = 2 * (f * WT_FRAME_SAMPLES + i), v = bytes[at] | (bytes[at + 1] << 8);
      fr[i] = (v >= 32768 ? v - 65536 : v) / 32768;
    }
    frames.push(fr);
  }
  return frames;
}
