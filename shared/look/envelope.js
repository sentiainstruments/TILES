/* An envelope as the console shows it: its shape as a line of light
 * (attack, hold, decay, the sustain level held, release), and while a
 * note plays a solid dot riding it, brighter as the level rises, the way
 * it came glowing behind it and fading; let go, it rides the release from
 * where it was. Curves as TILES's engine (firmware synth_dsp.h): the
 * attack rises toward 1.3 and arrives at 1 in its time, decay and release
 * fall to -60 dB in theirs. Styles: look.css (.tl-env). */

import { PERI, WHITE, fit, glow, tail, dot, rgba, reducedMotion, loop } from "./light.js";

var OVER = 1.3, LN60 = 6.9078;
var SUSTAIN_W = 0.2;  /* the sustain's share of the width */
var SUSTAIN_S = 2.5;  /* a held note crosses it in this long, then waits at its end */
var GONE_S = 0.6;     /* after its release, the ride fades over this */
var PAD = 14;

/**
 * An envelope on `canvas`.
 * @param {HTMLCanvasElement} canvas
 * @param {{attack?: number, hold?: number, decay?: number, sustain?: number,
 *   release?: number, reducedMotion?: boolean}} [options] times in ms, sustain 0-1
 */
export function createEnvelope(canvas, options) {
  var o = Object.assign({ attack: 10, hold: 0, decay: 300, sustain: 0.7, release: 400 }, options || {});
  var g = canvas.getContext("2d"), reduce = reducedMotion(o);
  var on = null, off = null, offLevel = 0, offX = 0;

  function ms(v) { return Math.max(+v || 0, 0.3); }
  function sus() { return Math.min(Math.max(+o.sustain, 0), 1); }
  /* Its level `e` seconds into a held note. */
  function heldLevel(e) {
    var a = ms(o.attack) / 1000, h = (+o.hold || 0) / 1000, d = ms(o.decay) / 1000, s = sus();
    if (e < a) return OVER * (1 - Math.exp(-e * Math.log(1 / (1 - 1 / OVER)) / a));
    if (e < a + h) return 1;
    return s + (1 - s) * Math.exp(-LN60 * (e - a - h) / d);
  }
  /* Where each part sits across x0..x1: widths after the square root of
   * the times, so a short attack still shows. */
  function layout(x0, x1) {
    var wa = Math.sqrt(ms(o.attack) + 4), wh = o.hold > 0 ? Math.sqrt(o.hold) : 0, wd = Math.sqrt(ms(o.decay) + 4),
        wr = Math.sqrt(ms(o.release) + 4), ws = (x1 - x0) * SUSTAIN_W, k = (x1 - x0 - ws) / (wa + wh + wd + wr);
    var L = { x0: x0, a: x0 + wa * k };
    L.h = L.a + wh * k; L.d = L.h + wd * k; L.s = L.d + ws; L.r = L.s + wr * k; L.rw = wr * k;
    return L;
  }
  /* The shape's level at x: a note held through its sustain, then let go. */
  function shapeAt(L, x) {
    if (x < L.a) return heldLevel((x - L.x0) / (L.a - L.x0) * ms(o.attack) / 1000);
    if (x < L.h) return 1;
    if (x < L.d) return heldLevel((ms(o.attack) + (+o.hold || 0)) / 1000 + (x - L.h) / (L.d - L.h) * ms(o.decay) / 1000);
    if (x < L.s) return sus();
    return sus() * Math.exp(-LN60 * (x - L.s) / L.rw);
  }
  /* Where a held note is across, `e` seconds in. */
  function heldX(L, e) {
    var a = ms(o.attack) / 1000, h = (+o.hold || 0) / 1000, d = ms(o.decay) / 1000;
    if (e < a) return L.x0 + (L.a - L.x0) * e / a;
    if (e < a + h) return L.a + (L.h - L.a) * (e - a) / h;
    if (e < a + h + d) return L.h + (L.d - L.h) * (e - a - h) / d;
    return L.d + (L.s - L.d) * Math.min((e - a - h - d) / SUSTAIN_S, 1);
  }

  function draw(t) {
    var d = fit(canvas, g), top = Math.max(10, d.h * 0.12), bottom = d.h - Math.max(10, d.h * 0.12);
    var L = layout(PAD, d.w - PAD), Y = function (v) { return bottom - (bottom - top) * v / OVER * 1.12; };
    g.strokeStyle = rgba(WHITE, 0.1);
    g.lineWidth = 1;
    g.beginPath(); g.moveTo(L.x0, bottom); g.lineTo(L.r, bottom); g.stroke();
    var shape = new Path2D();
    for (var x = L.x0; x <= L.r + 0.01; x += 1.5) {
      var y = Y(shapeAt(L, x));
      if (x === L.x0) shape.moveTo(x, y); else shape.lineTo(x, y);
    }
    var breath = reduce ? 0.5 : 0.5 + 0.5 * Math.sin(t * 2 * Math.PI / 3);
    var playing = on !== null && !(off !== null && t - off > ms(o.release) / 1000 + GONE_S);
    glow(g, shape, PERI, playing ? 0.3 : 0.45 + 0.15 * breath, 1.3);
    if (!playing) return;

    /* The ride: the way it came, then (let go) the release from there. */
    var hx, hl, gone = 1;
    if (off === null) {
      hx = heldX(L, t - on);
      hl = heldLevel(t - on);
    } else {
      var rs = (t - off) / (ms(o.release) / 1000);
      hx = offX + L.rw * Math.min(rs, 1);
      hl = offLevel * Math.exp(-LN60 * Math.min(rs, 1));
      if (rs > 1) gone = Math.max(0, 1 - (t - off - ms(o.release) / 1000) / GONE_S);
    }
    var ride = new Path2D(), ux = off === null ? hx : offX;
    for (x = L.x0; x <= ux + 0.01; x += 1.5) {
      var yy = Y(shapeAt(L, Math.min(x, L.s - 1e-3)));
      if (x === L.x0) ride.moveTo(x, yy); else ride.lineTo(x, yy);
    }
    if (off !== null) {
      for (x = offX; x <= hx + 0.01; x += 1.5) ride.lineTo(x, Y(offLevel * Math.exp(-LN60 * (x - offX) / L.rw)));
    }
    tail(g, ride, L.x0, hx, PERI, gone);
    dot(g, hx, Y(hl), Math.max(6, Math.min(12, d.h * 0.06)), Math.min(hl, 1) * gone);
  }

  var run = loop(draw, reduce);
  return {
    /** Changes any setting (times in ms, sustain 0-1). */
    set: function (changes) { Object.assign(o, changes || {}); run.redraw(); },
    /** A note starts. */
    noteOn: function () { on = performance.now() / 1000; off = null; },
    /** It's let go: the release from its level now. */
    noteOff: function () {
      if (on === null || off !== null) return;
      var t = performance.now() / 1000;
      off = t;
      offLevel = heldLevel(t - on);
      offX = heldX(layout(PAD, canvas.clientWidth - PAD), t - on);
    },
    start: run.start,
    stop: run.stop,
  };
}
