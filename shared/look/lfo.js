/* The LFO as the console shows it: a solid dot that pulses with its value
 * (largest and brightest at the top of each cycle) and its shape as a line
 * of light drawn as it goes, scrolling at its own rate: sharp at the newest
 * point, a small white light, its tail spreading and fading behind it.
 * Shapes and timing as TILES's engine (firmware synth_dsp.h,
 * synth_voice.h): sine, triangle, saw down, square, random (held a cycle);
 * a rate in Hz, or beats a cycle when synced; a delay before it fades in
 * after a note. Styles: look.css (.tl-lfo). */

import { PERI, WHITE, fit, tail, dot, halo, disc, rgba, reducedMotion, loop } from "./light.js";

export var LFO_SHAPES = ["sine", "triangle", "saw", "square", "random"];

var FADE_S = 0.04;  /* the engine's fade in after the delay (~40 ms) */
var MIN_CYCLES = 2; /* the line shows at least two cycles... */
var MAX_SCROLL = 3; /* ...and never scrolls past this many widths a second */

function shapeIndex(s) {
  var i = typeof s === "number" ? s : LFO_SHAPES.indexOf(String(s));
  return i >= 0 && i < LFO_SHAPES.length ? i : 0;
}

/* -1..1 at a cycle's phase 0..1; random held for the cycle `n`. */
function shapeAt(shape, phase, n) {
  switch (shape) {
    case 1: return phase < 0.5 ? 4 * phase - 1 : 3 - 4 * phase;
    case 2: return 1 - 2 * phase;
    case 3: return phase < 0.5 ? 1 : -1;
    case 4: { var h = Math.sin((n + 1) * 12.9898) * 43758.5453; return 2 * (h - Math.floor(h)) - 1; }
    default: return Math.sin(2 * Math.PI * phase);
  }
}

/**
 * An LFO on `canvas`.
 * @param {HTMLCanvasElement} canvas
 * @param {{shape?: number|string, rate?: number, synced?: boolean, bpm?: number,
 *   delay?: number, depth?: number, reducedMotion?: boolean}} [options]
 *   rate in Hz (synced: beats a cycle, 0.25 = a 1/16 note), delay in ms, depth 0-1
 */
export function createLfo(canvas, options) {
  var o = Object.assign({ shape: 0, rate: 2, synced: false, bpm: 120, delay: 0, depth: 1 }, options || {});
  var g = canvas.getContext("2d"), reduce = reducedMotion(o);
  /* The cycles so far, a stretch at a time (one rate and shape each): the
   * tail shows what really played after a change. */
  var stretches = [];
  var trig = -1e9; /* the last note's start: the delay counts from it */

  function now() { return performance.now() / 1000; }
  function hz() {
    var r = Math.max(+o.rate || 0, 1e-3);
    return o.synced ? (Math.max(+o.bpm || 120, 1) / 60) / r : r;
  }
  function stretchAt(t) {
    var i = stretches.length - 1;
    while (i > 0 && t < stretches[i].t) i--;
    return stretches[i];
  }
  function cyclesAt(t) { var s = stretchAt(t); return s.c + (t - s.t) * s.hz; }
  function begin(t, c) {
    stretches.push({ t: t, c: c, hz: hz(), shape: shapeIndex(o.shape), depth: Math.min(Math.max(+o.depth, 0), 1) });
    if (stretches.length > 32) stretches.shift();
  }
  begin(now(), 0);

  /* Its value at time t, -1..1: depth, and the delay's fade in. */
  function valueAt(t) {
    var s = stretchAt(t), c = s.c + (t - s.t) * s.hz, n = Math.floor(c);
    var fade = o.delay > 0 ? Math.min(Math.max((t - trig - o.delay / 1000) / FADE_S, 0), 1) : 1;
    return shapeAt(s.shape, c - n, n) * s.depth * fade;
  }

  function draw(t) {
    var d = fit(canvas, g), w = d.w, h = d.h, pad = Math.max(8, h * 0.12);
    var dotW = Math.min(h * 0.8, w * 0.22), v = valueAt(t);
    dot(g, dotW / 2, h / 2, Math.max(6, Math.min(13, h * 0.07)), (v + 1) / 2);
    var x0 = dotW + 18, x1 = w - 18, cy = h / 2, amp = h / 2 - pad;
    var f = hz(), span = Math.max(MIN_CYCLES, f / MAX_SCROLL) / f, lw = x1 - x0;
    g.strokeStyle = rgba(WHITE, 0.1);
    g.lineWidth = 1;
    g.beginPath(); g.moveTo(x0, cy); g.lineTo(x1, cy); g.stroke();
    var path = new Path2D();
    for (var x = x0; x <= x1 + 0.01; x += 1.5) {
      var y = cy - amp * valueAt(t - span * (x1 - x) / lw);
      if (x === x0) path.moveTo(x, y); else path.lineTo(x, y);
    }
    tail(g, path, x0, x1, PERI, 1);
    var hy = cy - amp * v;
    halo(g, x1, hy, 14, PERI, 0.75);
    disc(g, x1, hy, 2.8, "#ffffff");
  }

  var run = loop(draw, reduce);
  return {
    /** Changes any setting; the tail keeps what played. */
    set: function (changes) {
      var t = now(), c = cyclesAt(t);
      Object.assign(o, changes || {});
      begin(t, c);
      run.redraw();
    },
    /** A note starts: the next cycle from its top (a retriggered LFO), the delay from now. */
    retrigger: function () {
      var t = now();
      trig = t;
      begin(t, Math.ceil(cyclesAt(t)));
    },
    /** Its value now, -1..1. */
    value: function () { return valueAt(now()); },
    start: run.start,
    stop: run.stop,
  };
}
