/* The Sentia display: a sound as lines of light in depth, each engine its
 * own picture, the camera swaying and nodding (README.md). The same code as
 * start.sentiainstruments.com/preview/; no framework, no dependencies. */

var N = 96;

/**
 * Draws a sound into a canvas, about 60 times a second while started.
 * @param {HTMLCanvasElement} canvas
 * @param {{reducedMotion?: boolean}} [options]
 */
export function createDisplay(canvas, options) {
  var g2 = canvas.getContext("2d");
  var reduceMotion = options && options.reducedMotion !== undefined ? !!options.reducedMotion
    : !!(window.matchMedia && matchMedia("(prefers-reduced-motion: reduce)").matches);
  var pic = null, trail = [], grains = [], lastGrain = 0;
  var held = {}, fading = [];
  var out = null, outBuf = null, lastOut = 0, analyser = null, given = null;
  var raf = 0, running = false;

  /* The output's shape, a cycle or so from a rising zero, N + 1 points. */
  function shapeOutput(buf) {
    var start = 0, i;
    for (i = 1; i < buf.length / 2; i++) if (buf[i - 1] < 0 && buf[i] >= 0) { start = i; break; }
    var o = new Float32Array(N + 1), span = Math.min(buf.length - start - 1, 700);
    for (i = 0; i <= N; i++) o[i] = buf[start + Math.floor((i / N) * span)];
    return o;
  }
  function captureOutput(now) {
    if (now - lastOut < 40) return;
    lastOut = now;
    if (analyser) {
      if (!outBuf || outBuf.length !== analyser.fftSize) outBuf = new Float32Array(analyser.fftSize);
      analyser.getFloatTimeDomainData(outBuf);
      out = shapeOutput(outBuf);
    } else if (given) {
      out = shapeOutput(given);
    }
  }
  /* The frames at table position t (0-1), point i. */
  function frameAt(t, i) {
    var fp = Math.min(Math.max(t, 0), 1) * 7, fi = Math.min(Math.floor(fp), 6), ff = fp - fi, j = i % N;
    return pic.frames[fi * N + j] * (1 - ff) + pic.frames[(fi + 1) * N + j] * ff;
  }
  /* Held notes at full energy, released ones fading over 600 ms. */
  function voicesNow(now) {
    var v = [];
    Object.keys(held).forEach(function (k) { v.push({ p: held[k], e: 1 }); });
    fading = fading.filter(function (f) { return now - f.at < 600; });
    fading.forEach(function (f) { v.push({ p: f.p, e: 1 - (now - f.at) / 600 }); });
    return v;
  }

  /* The camera looks down on the stack at an angle, swaying slowly (26 s) and nodding (19 s). */
  var YAW = -0.42, SWAY = 0.15, PITCH = 0.36, NOD = 0.04, DEPTH = 1.5, CAM = 3.4, AMP = 0.3;
  function camera(yaw, pitch) {
    var cy = Math.cos(yaw), sy = Math.sin(yaw), cp = Math.cos(pitch), sp = Math.sin(pitch);
    return function (x, y, z) {
      var zz = (z - 0.5) * DEPTH, xr = x * cy - zz * sy, zr = x * sy + zz * cy, d = CAM + zr * cp - y * sp;
      return [xr / d, (y * cp + zr * sp) / d];
    };
  }
  var fitFor = "", fitF = 1, fitCX = 0, fitCY = 0;
  function fitScreen(W, H) {
    var x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    [YAW - SWAY, YAW + SWAY].forEach(function (yw) {
      [PITCH - NOD, PITCH + NOD].forEach(function (pt) {
        var v = camera(yw, pt);
        [-1, 1].forEach(function (x) { [0, 1].forEach(function (z) { [-AMP, AMP].forEach(function (y) {
          var q = v(x, y, z);
          x0 = Math.min(x0, q[0]); x1 = Math.max(x1, q[0]); y0 = Math.min(y0, q[1]); y1 = Math.max(y1, q[1]);
        }); }); });
      });
    });
    fitF = Math.min(W * 0.9 / (x1 - x0), H * 0.95 / (y1 - y0));
    fitCX = W / 2 - fitF * (x0 + x1) / 2;
    fitCY = H * 0.54 + fitF * (y0 + y1) / 2;
    fitFor = W + "x" + H;
  }
  var PERI = "#94abf9", PINK = "#ff00ff", WHITE = "#e6e9f6";

  function draw(now) {
    now = now || performance.now();
    captureOutput(now);
    var dpr = window.devicePixelRatio || 1, W = canvas.clientWidth, H = canvas.clientHeight;
    if (canvas.width !== Math.round(W * dpr) || canvas.height !== Math.round(H * dpr)) { canvas.width = Math.round(W * dpr); canvas.height = Math.round(H * dpr); }
    g2.setTransform(dpr, 0, 0, dpr, 0, 0);
    g2.clearRect(0, 0, W, H);
    if (!pic) return;
    g2.globalCompositeOperation = "lighter";
    g2.lineJoin = "round"; g2.lineCap = "round";
    var still = reduceMotion, sec = now / 1000;
    var view = camera(YAW + (still ? 0 : SWAY * Math.sin(sec * 2 * Math.PI / 26)), PITCH + (still ? 0 : NOD * Math.sin(sec * 2 * Math.PI / 19)));
    if (fitFor !== W + "x" + H) fitScreen(W, H);
    function P(x, y, z) { var q = view(x, y, z); return [fitCX + q[0] * fitF, fitCY - q[1] * fitF]; }
    /* A line across the screen at depth z, from u0 to u1 (0-1 across). */
    function path(z, sample, u0, u1) {
      g2.beginPath();
      var from = Math.round((u0 || 0) * N), to = Math.round((u1 === undefined ? 1 : u1) * N);
      for (var i = from; i <= to; i++) {
        var q = P((i / N) * 2 - 1, sample(i) * AMP, z);
        if (i > from) g2.lineTo(q[0], q[1]); else g2.moveTo(q[0], q[1]);
      }
    }
    function stroke(color, alpha, lw) { g2.globalAlpha = Math.max(0, Math.min(1, alpha)); g2.strokeStyle = color; g2.lineWidth = lw; g2.stroke(); }
    function glow(color, alpha, lw) { stroke(color, alpha * 0.16, lw * 5); stroke(color, alpha * 0.32, lw * 2.2); stroke(color, alpha, lw); }
    function sheet(z, sample, alpha) {
      path(z, sample);
      for (var i = N; i >= 0; i -= 8) { var q = P((i / N) * 2 - 1, 0, z); g2.lineTo(q[0], q[1]); }
      g2.closePath();
      g2.globalAlpha = alpha; g2.fillStyle = PINK; g2.fill();
    }
    function line3(a, b) { g2.beginPath(); g2.moveTo(a[0], a[1]); g2.lineTo(b[0], b[1]); }
    /* The shimmer: a soft light running back through the stack, every few seconds. */
    function shimmer(t) { return still ? 0 : Math.exp(-Math.pow(((sec * 0.35) % 1.4 - t) / 0.08, 2)); }
    var breath = still ? 0.5 : 0.5 + 0.5 * Math.sin(sec * 2 * Math.PI / 3);
    var voices = voicesNow(now), playing = voices.length > 0;

    line3(P(-1, 0, 0), P(-1, 0, 1)); stroke(PERI, 0.14, 1);
    line3(P(1, 0, 0), P(1, 0, 1)); stroke(PERI, 0.14, 1);
    line3(P(-1, 0, 1), P(1, 0, 1)); stroke(PERI, 0.1, 1);

    if (pic.engine === 0) {
      /* Wavetable: its frames as a stack, each voice a glowing sheet where it
       * plays (pressure moves it), a trail behind it. */
      var posOf = function (p) { return Math.min(1, Math.max(0, pic.wave + pic.wavePressure * p)); };
      voices.forEach(function (v) {
        var pos = posOf(v.p), last = trail[trail.length - 1];
        if (v.e === 1 && (!last || Math.abs(last.pos - pos) > 0.006)) trail.push({ pos: pos, at: now });
      });
      trail = trail.filter(function (g) { return now - g.at < 800; });
      var lightAt = function (t) {
        var L = 0;
        voices.forEach(function (v) { var d = (t - posOf(v.p)) / 0.07; L += Math.exp(-d * d) * v.e; });
        return Math.min(1, L);
      };
      for (var k = 25; k >= 0; k--) {
        var t = k / 25, L = lightAt(t), run = shimmer(t), fog = 1 - 0.65 * t;
        path(t, function (i) { return frameAt(t, i); });
        stroke(L > 0.04 || run > 0.05 ? WHITE : PERI, 0.08 + 0.3 * fog + 0.55 * L + 0.3 * run, 1.1 + L + run);
      }
      trail.forEach(function (g) {
        var life = 1 - (now - g.at) / 800;
        path(g.pos, function (i) { return frameAt(g.pos, i); });
        stroke(PINK, 0.4 * life * life, 1.3);
      });
      if (!playing) {
        var rest = function (i) { return frameAt(pic.wave, i); };
        sheet(pic.wave, rest, 0.04 + 0.04 * breath);
        path(pic.wave, rest); glow(PINK, 0.35 + 0.25 * breath, 1.8);
      }
      voices.forEach(function (v) {
        var pos = posOf(v.p), f = function (i) { return frameAt(pos, i); };
        sheet(pos, f, 0.1 * v.e);
        path(pos, f); glow(PINK, 0.3 + 0.7 * v.e, 2.1);
      });
    } else if (pic.engine === 1) {
      /* FM: its six operators stacked in depth, each a sine at its ratio and
       * level, turning while a note plays; the sound they make in front. */
      var act = 0;
      voices.forEach(function (v) { act = Math.max(act, v.e); });
      for (var o = 0; o < 6; o++) {
        var ratio = Math.min(pic.ops[2 * (5 - o)], 12), level = pic.ops[2 * (5 - o) + 1], z = 0.2 + o * 0.16;
        var turn = still ? 0 : sec * (0.15 + 0.6 * act) * (1 + ratio * 0.2);
        path(z, function (i) { return level * 0.85 * Math.sin(2 * Math.PI * (ratio * i / N + turn)); });
        var run2 = shimmer(z);
        stroke(act > 0.05 || run2 > 0.05 ? WHITE : PERI, 0.1 + 0.35 * level * (0.4 + 0.6 * act) + 0.3 * run2, 1.1 + act * level + run2);
      }
      var front = playing && out ? function (i) { return Math.max(-1, Math.min(1, out[i] * 2.2)); } : function (i) { return 0.85 * Math.sin(2 * Math.PI * i / N) * (pic.ops[11]); };
      sheet(0, front, playing ? 0.1 : 0.04 + 0.04 * breath);
      path(0, front); glow(PINK, playing ? 0.95 : 0.35 + 0.25 * breath, playing ? 2.1 : 1.8);
    } else if (pic.engine === 3) {
      /* Bowed: the string's (or bar's, or glass rim's) first modes stacked in
       * depth, each its shape at its share where the bow touches, swinging
       * while a note plays; the bow a line of light across them at its place;
       * the sound in front (a still string at rest). */
      var bw = pic.bowed, mat = bw[0], bowAt = bw[2], tone = 0.35 + 0.6 * bw[3];
      var act3 = 0;
      voices.forEach(function (v) { act3 = Math.max(act3, v.e); });
      var nModes = Math.max(1, Math.min(6, bw[1])), back = 0.2 + (nModes - 1) * 0.16;
      var shapeOf = function (k, x) {
        return mat === 0 ? Math.sin(k * Math.PI * x) : mat === 1 ? Math.cos((k + 1) * Math.PI * x) : Math.cos(2 * (k + 1) * Math.PI * x);
      };
      for (var m = 1; m <= nModes; m++) {
        var share = Math.abs(shapeOf(m, bowAt)) * Math.pow(tone, m - 1), zm = 0.2 + (m - 1) * 0.16;
        var swing = still ? 1 : Math.cos(2 * Math.PI * sec * (0.3 + 0.2 * m) * (0.4 + act3));
        var size = 0.8 * (0.3 + 0.7 * share) * (0.25 + 0.75 * act3) * swing;
        path(zm, (function (m, size) { return function (i) { return size * shapeOf(m, i / N); }; })(m, size));
        var run3 = shimmer(zm);
        stroke(act3 > 0.05 || run3 > 0.05 ? WHITE : PERI, 0.1 + 0.4 * share * (0.4 + 0.6 * act3) + 0.3 * run3, 1.1 + act3 * share + run3);
      }
      var bx = bowAt * 2 - 1;
      line3(P(bx, 0, -0.04), P(bx, 0, back + 0.06));
      glow(PINK, playing ? 0.35 + 0.6 * act3 : 0.2 + 0.15 * breath, playing ? 1.8 : 1.4);
      var string = playing && out ? function (i) { return Math.max(-1, Math.min(1, out[i] * 2.2)); } : function () { return 0; };
      path(0, string); glow(PINK, playing ? 0.9 : 0.3 + 0.2 * breath, playing ? 2 : 1.6);
    } else {
      /* Granular: grains of its source scattered in depth, as many, as long and
       * as spread as its settings (and pressure) make them. */
      var g = pic.grain, size = g[0], density = g[1], spray = g[2];
      var src = function (i) { return frameAt(pic.wave, i); };
      path(1, src); stroke(PERI, 0.18, 1.1);
      var p = 0;
      voices.forEach(function (v) { if (v.e === 1) p = Math.max(p, v.p); });
      var sizeNow = size * Math.pow(2, g[5] * p), rate = playing ? Math.min(120, 1.5 * density * (1 + g[6] * p)) : 4, sprayNow = Math.min(1, spray + g[7] * p);
      var gap = 1000 / Math.max(rate, 0.5);
      while (now - lastGrain > gap) {
        lastGrain += gap;
        if (now - lastGrain > 1000) lastGrain = now;
        var width = Math.min(0.45, Math.max(0.1, sizeNow / 800));
        var place = ((sec * (0.05 + g[3] * 0.3)) % 1 + (Math.random() - 0.5) * (0.4 + sprayNow)) % 1;
        grains.push({ u: (place + 1) % 1 * (1 - width), w: width, z: 0.08 + Math.random() * 0.9, at: now, life: Math.max(420, sizeNow * 2.2), bright: playing ? 1 : 0.35 });
      }
      grains = grains.filter(function (q) { return now - q.at < q.life; });
      grains.forEach(function (q) {
        var x = (now - q.at) / q.life, env = Math.sin(Math.PI * x);
        var win = function (i) { var u = (i / N - q.u) / q.w; return 1.25 * src(i) * Math.exp(-Math.pow((u - 0.5) / 0.24, 2)); };
        path(q.z, win, q.u, Math.min(1, q.u + q.w));
        glow(q.z < 0.2 ? PINK : WHITE, 0.75 * env * q.bright, 1.3);
      });
      var lead = playing && out ? function (i) { return Math.max(-1, Math.min(1, out[i] * 2.2)); } : function () { return 0; };
      path(0, lead); glow(PINK, playing ? 0.9 : 0.3 + 0.2 * breath, playing ? 2 : 1.6);
    }
    g2.globalAlpha = 1;
    g2.globalCompositeOperation = "source-over";
  }

  function loop(now) {
    raf = 0;
    if (!running) return;
    draw(now);
    raf = requestAnimationFrame(loop);
  }
  function clamp01(x) { return Math.max(0, Math.min(1, +x || 0)); }

  return {
    /** What to draw: from pictureFromEngine() or pictureFromRecord(). */
    setPicture: function (picture) { pic = picture; trail = []; grains = []; },
    /** A note starts (any id: a pad, a MIDI channel), pressure 0-1. */
    press: function (id, pressure) { held[id] = clamp01(pressure); },
    /** Its pressure moves. */
    move: function (id, pressure) { if (id in held) held[id] = clamp01(pressure); },
    /** It ends, fading out. */
    release: function (id) {
      if (!(id in held)) return;
      fading.push({ p: held[id], at: performance.now() });
      delete held[id];
    },
    /** Every note ends. */
    releaseAll: function () { Object.keys(held).forEach(this.release, this); },
    /** The sound itself, for the line in front: an AnalyserNode on its audio. */
    setAnalyser: function (node) { analyser = node || null; },
    /** Or its latest samples, if they come another way. */
    setOutput: function (samples) { given = samples && samples.length > 8 ? samples : null; if (!given) out = null; },
    setReducedMotion: function (on) { reduceMotion = !!on; },
    start: function () { if (!running) { running = true; raf = requestAnimationFrame(loop); } },
    stop: function () { running = false; if (raf) cancelAnimationFrame(raf); raf = 0; },
    /** One picture now (a still, or a test). */
    drawOnce: function (now) { draw(now || performance.now()); }
  };
}
