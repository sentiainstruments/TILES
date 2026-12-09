/* The light the synth pictures share (lfo.js, envelope.js, filter.js,
 * curve.js, knob.js): lines of light that glow, tails that spread and fade
 * as they age, solid dots. The console-menu feel (README.md): slow soft
 * light that eases in and out; nothing blinks, snaps or steps. */

export var PERI = "148, 171, 249", WHITE = "230, 233, 246", PINK = "255, 0, 255";

/* A tail from its far end (0) to its newest point (1): each layer's width
 * and its light along the line; sharp ahead, wide and faint behind. */
export var TAIL = [
  { w: 30, stops: [[0, 0], [0.35, 0.035], [0.7, 0.05], [1, 0.03]] },
  { w: 14, stops: [[0, 0], [0.4, 0.06], [0.8, 0.12], [1, 0.12]] },
  { w: 6, stops: [[0, 0], [0.5, 0.08], [0.85, 0.25], [1, 0.35]] },
  { w: 2, stops: [[0.25, 0], [0.7, 0.35], [1, 1]] },
];

export function reducedMotion(options) {
  return options && options.reducedMotion !== undefined ? !!options.reducedMotion
    : !!(window.matchMedia && matchMedia("(prefers-reduced-motion: reduce)").matches);
}

/** The canvas at the screen's pixels, cleared; its size in CSS pixels. */
export function fit(canvas, g) {
  var dpr = window.devicePixelRatio || 1, w = canvas.clientWidth, h = canvas.clientHeight;
  if (canvas.width !== Math.round(w * dpr) || canvas.height !== Math.round(h * dpr)) {
    canvas.width = Math.round(w * dpr);
    canvas.height = Math.round(h * dpr);
  }
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, h);
  g.lineJoin = "round";
  g.lineCap = "round";
  return { w: w, h: h };
}

export function rgba(rgb, a) { return "rgba(" + rgb + "," + Math.max(0, Math.min(1, a)).toFixed(3) + ")"; }

export function disc(g, x, y, r, fill) { g.fillStyle = fill; g.beginPath(); g.arc(x, y, r, 0, 2 * Math.PI); g.fill(); }

/** A soft light around a point, fading to nothing at r. */
export function halo(g, x, y, r, rgb, a) {
  var h = g.createRadialGradient(x, y, 0, x, y, r);
  h.addColorStop(0, rgba(rgb, a));
  h.addColorStop(1, rgba(rgb, 0));
  disc(g, x, y, r, h);
}

/** A line of light: a wide faint glow, a softer one, the line. */
export function glow(g, path, rgb, a, w) {
  var layers = [[w * 5, a * 0.16], [w * 2.2, a * 0.32], [w, a]];
  for (var i = 0; i < 3; i++) { g.strokeStyle = rgba(rgb, layers[i][1]); g.lineWidth = layers[i][0]; g.stroke(path); }
}

/** A path as a tail running from x0 (oldest) to x1 (newest), `a` its strength, `ws` its widths' scale. */
export function tail(g, path, x0, x1, rgb, a, ws) {
  if (x1 - x0 < 1) return;
  var mode = g.globalCompositeOperation, s = ws || 1;
  g.globalCompositeOperation = "lighter";
  for (var i = 0; i < TAIL.length; i++) {
    var grad = g.createLinearGradient(x0, 0, x1, 0);
    TAIL[i].stops.forEach(function (st) { grad.addColorStop(st[0], rgba(rgb, st[1] * a)); });
    g.strokeStyle = grad;
    g.lineWidth = Math.max(1.5, TAIL[i].w * s);
    g.stroke(path);
  }
  g.globalCompositeOperation = mode;
}

/** A solid dot, brighter (and a little larger) with `u` 0-1, a soft light round it. */
export function dot(g, x, y, r, u, rgb) {
  var c = rgb || PERI, rr = r * (0.75 + 0.25 * u);
  halo(g, x, y, rr * 2.8, c, 0.06 + 0.3 * u);
  disc(g, x, y, rr, rgba(c, 0.55 + 0.45 * u));
  disc(g, x, y, rr, rgba(WHITE, 0.9 * u * u));
}

export function easeOut(t) { t = Math.min(Math.max(t, 0), 1); return 1 - (1 - t) * (1 - t) * (1 - t); }

/** Runs draw(seconds) each frame while started; once with reduced motion. */
export function loop(draw, reduce) {
  var raf = 0, running = false;
  function frame() { if (!running) return; draw(performance.now() / 1000); raf = requestAnimationFrame(frame); }
  return {
    start: function () { if (running) return; if (reduce) { draw(performance.now() / 1000); return; } running = true; raf = requestAnimationFrame(frame); },
    stop: function () { running = false; cancelAnimationFrame(raf); },
    redraw: function () { if (!running) draw(performance.now() / 1000); },
  };
}
