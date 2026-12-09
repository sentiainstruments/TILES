/* A filter as the console shows it: what it lets through, 20 Hz to
 * 20 kHz, as a line of light with a soft wash under it, a solid dot at
 * its cutoff; as the cutoff moves (pressure, a strike, an LFO) the curves
 * it left glow on behind it, spreading and fading. The responses are
 * TILES's own filters (firmware synth_dsp.h): the 12 dB state-variable
 * low-, band- and high-pass and the 24 dB ladder, at 48 kHz. Styles:
 * look.css (.tl-filter). */

import { PERI, WHITE, fit, glow, dot, rgba, reducedMotion, loop } from "./light.js";

export var FILTER_TYPES = ["low-pass", "band-pass", "high-pass", "ladder"];

var FS = 48000, F0 = 20, F1 = 20000, POINTS = 180;
var DB_TOP = 18, DB_BOTTOM = -36;
var AFTER_S = 0.7;   /* a curve left behind fades over this */
var EVERY_S = 0.035; /* one is kept this often while it moves */

function typeIndex(t) {
  var i = typeof t === "number" ? t : FILTER_TYPES.indexOf(String(t));
  return i >= 0 && i < FILTER_TYPES.length ? i : 0;
}

/* Its gain in dB at f Hz: the digital filters exactly, at z = e^(jw). */
export function filterGainDb(type, cutoff, res, f) {
  var g = Math.tan(Math.PI * Math.min(Math.max(cutoff, 20), 20000) / FS), w = 2 * Math.PI * f / FS;
  var cr = Math.cos(w), ci = -Math.sin(w);           /* z^-1 */
  var c2r = Math.cos(2 * w), c2i = -Math.sin(2 * w); /* z^-2 */
  function mul(ar, ai, br, bi) { return [ar * br - ai * bi, ar * bi + ai * br]; }
  function div(ar, ai, br, bi) { var d = br * br + bi * bi; return [(ar * br + ai * bi) / d, (ai * br - ar * bi) / d]; }
  var r = Math.min(Math.max(res, 0), 1), h;
  if (type === 3) {
    /* The ladder: four one-pole stages, fed back by 4.1 x resonance, made up by 1 + k / 2. */
    var k = 4.1 * r, s = div(g * (1 + cr), g * ci, 1 + g - (1 - g) * cr, -(1 - g) * ci);
    var s2 = mul(s[0], s[1], s[0], s[1]), s4 = mul(s2[0], s2[1], s2[0], s2[1]);
    h = div((1 + 0.5 * k) * s4[0], (1 + 0.5 * k) * s4[1], 1 + k * s4[0], k * s4[1]);
  } else {
    var kk = 2 - 1.96 * r;
    var a = [1 - 2 * cr + c2r, -2 * ci + c2i];  /* (1 - z^-1)^2 */
    var b = [1 - c2r, -c2i];                     /* 1 - z^-2 */
    var c = [1 + 2 * cr + c2r, 2 * ci + c2i];   /* (1 + z^-1)^2 */
    var D = [a[0] + g * kk * b[0] + g * g * c[0], a[1] + g * kk * b[1] + g * g * c[1]];
    var N = type === 0 ? [g * g * c[0], g * g * c[1]] : type === 1 ? [g * b[0], g * b[1]] : a;
    h = div(N[0], N[1], D[0], D[1]);
  }
  return 20 * Math.log10(Math.hypot(h[0], h[1]) + 1e-9);
}

/**
 * A filter on `canvas`.
 * @param {HTMLCanvasElement} canvas
 * @param {{type?: number|string, cutoff?: number, resonance?: number,
 *   reducedMotion?: boolean}} [options] cutoff in Hz, resonance 0-1
 */
export function createFilter(canvas, options) {
  var o = Object.assign({ type: 0, cutoff: 1200, resonance: 0.2 }, options || {});
  var g = canvas.getContext("2d"), reduce = reducedMotion(o);
  var move = 0; /* octaves the cutoff is moved by now (expression) */
  var behind = [], lastKept = 0, last = null;

  function now() { return performance.now() / 1000; }
  function cutoffNow() { return Math.min(Math.max(o.cutoff * Math.pow(2, move), 20), 20000); }
  function keep() {
    var t = now(), c = { type: typeIndex(o.type), cutoff: cutoffNow(), res: +o.resonance, at: t };
    if (last && (Math.abs(Math.log2(c.cutoff / last.cutoff)) > 0.01 || Math.abs(c.res - last.res) > 0.005 || c.type !== last.type)) {
      if (t - lastKept >= EVERY_S) { behind.push(last); lastKept = t; }
    }
    last = c;
    behind = behind.filter(function (b) { return t - b.at < AFTER_S; });
  }

  function draw(t) {
    keep();
    var d = fit(canvas, g), pad = 14, top = Math.max(8, d.h * 0.08), bottom = d.h - Math.max(8, d.h * 0.1);
    var X = function (f) { return pad + (d.w - 2 * pad) * Math.log(f / F0) / Math.log(F1 / F0); };
    var Y = function (db) { return top + (bottom - top) * (DB_TOP - Math.min(Math.max(db, DB_BOTTOM), DB_TOP)) / (DB_TOP - DB_BOTTOM); };
    function curve(c) {
      var p = new Path2D();
      for (var i = 0; i <= POINTS; i++) {
        var f = F0 * Math.pow(F1 / F0, i / POINTS), y = Y(filterGainDb(c.type, c.cutoff, c.res, f));
        if (i) p.lineTo(X(f), y); else p.moveTo(X(f), y);
      }
      return p;
    }
    /* 0 dB, faint; each octave a faint mark on it. */
    g.strokeStyle = rgba(WHITE, 0.1);
    g.lineWidth = 1;
    g.beginPath(); g.moveTo(pad, Y(0)); g.lineTo(d.w - pad, Y(0)); g.stroke();
    for (var f = 40; f < F1; f *= 2) { g.beginPath(); g.moveTo(X(f), Y(0) - 3); g.lineTo(X(f), Y(0) + 3); g.stroke(); }

    g.globalCompositeOperation = "lighter";
    /* The curves it left, older ones wider and fainter. */
    behind.forEach(function (b) {
      var age = (t - b.at) / AFTER_S;
      g.strokeStyle = rgba(PERI, 0.16 * (1 - age) * (1 - age));
      g.lineWidth = 2 + 14 * age;
      g.stroke(curve(b));
    });
    var c = last, p = curve(c), wash = new Path2D(p);
    wash.lineTo(d.w - pad, bottom); wash.lineTo(pad, bottom); wash.closePath();
    var fill = g.createLinearGradient(0, top, 0, bottom);
    fill.addColorStop(0, rgba(PERI, 0.16));
    fill.addColorStop(1, rgba(PERI, 0));
    g.fillStyle = fill;
    g.fill(wash);
    var breath = reduce ? 0.5 : 0.5 + 0.5 * Math.sin(t * 2 * Math.PI / 3);
    glow(g, p, PERI, 0.85 + 0.15 * breath, 1.6);
    g.globalCompositeOperation = "source-over";
    dot(g, X(c.cutoff), Y(filterGainDb(c.type, c.cutoff, c.res, c.cutoff)), Math.max(6, Math.min(12, d.h * 0.06)),
        0.55 + 0.35 * Math.min(c.res, 1));
  }

  var run = loop(draw, reduce);
  return {
    /** Changes the type, cutoff (Hz) or resonance (0-1). */
    set: function (changes) { Object.assign(o, changes || {}); run.redraw(); },
    /** Moves the cutoff by this many octaves now (pressure, a strike, an LFO). */
    moveBy: function (octaves) { move = +octaves || 0; run.redraw(); },
    /** The cutoff now, Hz. */
    cutoff: cutoffNow,
    start: run.start,
    stop: run.stop,
  };
}
