/* A response curve as the console shows it (velocity, pressure, bend, lift,
 * tilt): how a touch becomes MIDI, as a line of light over the straight
 * line's faint ghost, its two points solid dots to drag (magenta while
 * held). A strike drops a dot onto the curve that settles and sends a ring
 * of light out; a held touch rides it, its way glowing behind it and
 * fading. The curve is TILES's (firmware services/response_curve.c): the
 * output at 1/3 (low) and 2/3 (high) of the input, the ends at 0 and 1,
 * joined by a monotone cubic. Styles: look.css (.tl-curve). */

import { PERI, WHITE, PINK, fit, glow, dot, halo, rgba, reducedMotion, loop, easeOut } from "./light.js";

var DROP_S = 0.25, RING_S = 1.0, RIDE_S = 0.6;

/** TILES's curve: output 0-1 for input x 0-1. */
export function curveAt(low, high, x) {
  x = Math.min(Math.max(x, 0), 1);
  var lo = Math.min(Math.max(low, 0), 1), hi = Math.max(Math.min(Math.max(high, 0), 1), lo);
  if (Math.abs(lo - 1 / 3) < 1e-6 && Math.abs(hi - 2 / 3) < 1e-6) return x;
  var y = [0, lo, hi, 1], s = [], m = [];
  for (var i = 0; i < 3; i++) s[i] = (y[i + 1] - y[i]) * 3;
  m[0] = s[0]; m[3] = s[2];
  for (i = 1; i < 3; i++) m[i] = Math.min(0.5 * (s[i - 1] + s[i]), 3 * Math.min(s[i - 1], s[i]));
  i = Math.min(Math.floor(x * 3), 2);
  var t = x * 3 - i, h = 1 / 3, t2 = t * t, t3 = t2 * t;
  var out = (2 * t3 - 3 * t2 + 1) * y[i] + (t3 - 2 * t2 + t) * h * m[i] + (-2 * t3 + 3 * t2) * y[i + 1] + (t3 - t2) * h * m[i + 1];
  return Math.min(Math.max(out, 0), 1);
}

/**
 * A curve on `canvas`.
 * @param {HTMLCanvasElement} canvas
 * @param {{low?: number, high?: number, onInput?: (low: number, high: number) => void,
 *   reducedMotion?: boolean}} [options]
 */
export function createCurve(canvas, options) {
  var o = Object.assign({ low: 1 / 3, high: 2 / 3 }, options || {});
  var g = canvas.getContext("2d"), reduce = reducedMotion(o);
  var drops = [], ride = [], held = -1, box = null;

  function now() { return performance.now() / 1000; }
  function draw(t) {
    var d = fit(canvas, g), size = Math.min(d.w, d.h) - 28, x0 = (d.w - size) / 2, y0 = (d.h - size) / 2;
    box = { x0: x0, y0: y0, size: size };
    var X = function (x) { return x0 + size * x; }, Y = function (y) { return y0 + size * (1 - y); };
    g.strokeStyle = rgba(WHITE, 0.1);
    g.lineWidth = 1;
    g.beginPath(); g.moveTo(X(0), Y(0)); g.lineTo(X(1), Y(0)); g.moveTo(X(0), Y(0)); g.lineTo(X(0), Y(1)); g.stroke();
    g.setLineDash([2, 5]);
    g.beginPath(); g.moveTo(X(0), Y(0)); g.lineTo(X(1), Y(1)); g.stroke();
    g.setLineDash([]);
    var p = new Path2D();
    for (var i = 0; i <= 120; i++) { var x = i / 120, yy = Y(curveAt(o.low, o.high, x)); if (i) p.lineTo(X(x), yy); else p.moveTo(X(x), yy); }
    var breath = reduce ? 0.5 : 0.5 + 0.5 * Math.sin(t * 2 * Math.PI / 3);
    g.globalCompositeOperation = "lighter";
    glow(g, p, PERI, 0.8 + 0.2 * breath, 1.6);

    /* A held touch riding the curve: its way glowing, spreading as it fades. */
    ride = ride.filter(function (r) { return t - r.at < RIDE_S; });
    ride.forEach(function (r) {
      var age = (t - r.at) / RIDE_S;
      halo(g, X(r.x), Y(curveAt(o.low, o.high, r.x)), 6 + 16 * age, PERI, 0.22 * (1 - age) * (1 - age));
    });
    /* Strikes: a dot falling onto the curve, settling, a ring going out. */
    drops = drops.filter(function (q) { return t - q.at < DROP_S + RING_S; });
    drops.forEach(function (q) {
      var y = curveAt(o.low, o.high, q.x), e = (t - q.at) / DROP_S, px = X(q.x);
      if (e < 1) {
        dot(g, px, Y(1) + (Y(y) - Y(1)) * easeOut(e), 5, 0.9);
        return;
      }
      var rr = (t - q.at - DROP_S) / RING_S, fade = 1 - rr;
      g.strokeStyle = rgba(PERI, 0.5 * fade * fade);
      g.lineWidth = 2 + 6 * rr;
      g.beginPath(); g.arc(px, Y(y), 6 + 34 * easeOut(rr), 0, 2 * Math.PI); g.stroke();
      g.strokeStyle = rgba(WHITE, 0.12 * fade);
      g.lineWidth = 1;
      g.beginPath(); g.moveTo(X(0), Y(y)); g.lineTo(px, Y(y)); g.stroke();
      dot(g, px, Y(y), 5, 0.9 * fade);
    });
    g.globalCompositeOperation = "source-over";
    if (ride.length) {
      var last = ride[ride.length - 1];
      dot(g, X(last.x), Y(curveAt(o.low, o.high, last.x)), 5, 0.95);
    }
    /* The two points to drag. */
    [o.low, Math.max(o.high, o.low)].forEach(function (v, k) {
      var px = X((k + 1) / 3), py = Y(v);
      if (held === k) { halo(g, px, py, 18, PINK, 0.35); dot(g, px, py, 7, 1, PINK); } else dot(g, px, py, 7, 0.45);
    });
  }

  var run = loop(draw, reduce);
  function pointAt(e) {
    var r = canvas.getBoundingClientRect();
    return { x: (e.clientX - r.left - box.x0) / box.size, y: 1 - (e.clientY - r.top - box.y0) / box.size };
  }
  canvas.style.touchAction = "none";
  canvas.addEventListener("pointerdown", function (e) {
    if (!box) return;
    var q = pointAt(e), dl = Math.hypot(q.x - 1 / 3, q.y - o.low), dh = Math.hypot(q.x - 2 / 3, q.y - o.high);
    if (Math.min(dl, dh) > 0.12) return;
    held = dl <= dh ? 0 : 1;
    try { canvas.setPointerCapture(e.pointerId); } catch (err) { /* synthetic event */ }
    run.redraw();
  });
  canvas.addEventListener("pointermove", function (e) {
    if (held < 0) return;
    var v = Math.min(Math.max(pointAt(e).y, 0), 1);
    if (held === 0) { o.low = v; o.high = Math.max(o.high, v); } else { o.high = v; o.low = Math.min(o.low, v); }
    if (o.onInput) o.onInput(o.low, o.high);
    run.redraw();
  });
  var up = function () { held = -1; run.redraw(); };
  canvas.addEventListener("pointerup", up);
  canvas.addEventListener("pointercancel", up);

  return {
    /** Sets the curve's points (0-1). */
    set: function (changes) { Object.assign(o, changes || {}); run.redraw(); },
    /** A strike at input x (0-1): a dot falls onto the curve and rings out. */
    strike: function (x) { drops.push({ x: Math.min(Math.max(x, 0), 1), at: now() }); },
    /** A held input at x (0-1) riding the curve (call it as it moves). */
    follow: function (x) { ride.push({ x: Math.min(Math.max(x, 0), 1), at: now() }); },
    get: function () { return { low: o.low, high: o.high }; },
    start: run.start,
    stop: run.stop,
  };
}
