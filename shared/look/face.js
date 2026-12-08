/* TILES's face as the site draws it: the footprint's six keys and 24 pads
 * outlined (shared/footprint), root pads glowing magenta, a pressed pad
 * filled and sending a ring out, a lit key magenta. Styles: look.css. */

var SVGNS = "http://www.w3.org/2000/svg";
var PAD_W = 103.91, PAD_H = 102.42, PAD_R = 15.5;
/* shared/footprint/tiles-face.svg, in its 0 0 792 613 box. */
var KEYS = [
  ["minus", 40.6, 4.4, "M77.6 0H30.7A30.7 30.7 0 0 0 30.7 61.4H77.6Z"],
  ["plus", 133.6, 4.4, "M0 0H49.9A30.7 30.7 0 0 1 49.9 61.4H0Z"],
  ["triangle", 411.3, 3.6, "M1.3 53.8C0 56.3 1 59.4 3.6 60.7C4.3 61 5.1 61.2 5.9 61.2L57 61.2C59.9 61.2 62.2 58.9 62.2 56.1C62.2 55.3 62 54.5 61.7 53.8L36.1 3.6C34.8 1.1 31.7 0 29.1 1.3C28.1 1.8 27.3 2.6 26.8 3.6Z"],
  ["diamond", 515.3, 3.6, "M35.7 60.6L61.4 35.2C63.4 33.2 63.4 30 61.4 28L35.1 2C33.1 0 29.8 0 27.8 2L2 27.4C0 29.4 0 32.6 2 34.6L28.3 60.6C30.3 62.6 33.6 62.6 35.7 60.6Z"],
  ["square", 619.4, 4.4, "M15.6 0C7 0 0 6.8 0 15.3L0 46.1C0 54.5 7 61.4 15.6 61.4L46.8 61.4C55.4 61.4 62.4 54.5 62.4 46.1L62.4 15.3C62.4 6.8 55.4 0 46.8 0Z"],
  ["circle", 723.3, 4.4, "M62.4 30.7C62.4 13.7 48.4 0 31.2 0C14 0 0 13.7 0 30.7C0 47.7 14 61.4 31.2 61.4C48.4 61.4 62.4 47.7 62.4 30.7Z"]
];
var KEY_NAMES = KEYS.map(function (k) { return k[0]; });

/**
 * One MIRROR or MIRROR KEYS line (shared/protocol/README.md, "MIRROR"),
 * parsed; null if it isn't one.
 */
export function parseMirror(line) {
  var f = String(line).trim().split(",");
  if (f[0] !== "MIRROR" || f.length < 10) return null;
  var hexBits = function (h) { return parseInt(h, 16) || 0; };
  var notes = [];
  for (var i = 0; i < 24; i++) {
    var n = parseInt(f[7].substr(2 * i, 2), 16);
    notes.push(n === 255 || isNaN(n) ? null : n);
  }
  var m = {
    mode: f[1], view: f[2], octave: +f[3], key: +f[4], scale: +f[5],
    touched: hexBits(f[6]), notes: notes, quarter: hexBits(f[8]), roles: f[9],
    held: null, lights: null
  };
  if (f.length >= 12) {
    m.held = hexBits(f[10]);
    m.lights = [];
    for (i = 0; i < 6; i++) m.lights.push((parseInt(f[11].substr(2 * i, 2), 16) || 0) / 255);
  }
  return m;
}

/**
 * Draws the face into an <svg> (emptied first).
 * @param {SVGSVGElement} svg
 * @param {{keys?: boolean, reducedMotion?: boolean,
 *   onPress?: (pad: number, touch: {pressure: number, bend: number}) => void,
 *   onMove?: (pad: number, touch: {pressure: number, bend: number}) => void,
 *   onRelease?: (pad: number) => void}} [options]
 */
export function createFace(svg, options) {
  var o = options || {};
  var withKeys = o.keys !== false;
  var reduceMotion = o.reducedMotion !== undefined ? !!o.reducedMotion
    : !!(window.matchMedia && matchMedia("(prefers-reduced-motion: reduce)").matches);
  while (svg.firstChild) svg.removeChild(svg.firstChild);
  svg.classList.add("tl-face");
  svg.setAttribute("viewBox", withKeys ? "0 0 792 613" : "2 102 788 512");
  var el = function (name, attrs, parent) {
    var e = document.createElementNS(SVGNS, name);
    Object.keys(attrs).forEach(function (k) { e.setAttribute(k, attrs[k]); });
    (parent || svg).appendChild(e);
    return e;
  };
  var keyEls = [], padEls = [], touched = 0;
  if (withKeys) {
    KEYS.forEach(function (k) {
      keyEls.push(el("path", { "class": "key", d: k[3], transform: "translate(" + k[1] + " " + k[2] + ")", "data-key": k[0] }));
    });
  }
  var padsG = el("g", {}), ringsG = el("g", {});
  for (var i = 0; i < 24; i++) {
    padEls.push(el("rect", {
      "class": "pad", x: (6.32 + (i % 6) * 135.09).toFixed(2), y: (106.78 + Math.floor(i / 6) * 133.14).toFixed(2),
      width: PAD_W, height: PAD_H, rx: PAD_R, "data-pad": i
    }, padsG));
  }

  function ring(pad) {
    if (reduceMotion) return;
    var r = padEls[pad].cloneNode(false);
    r.setAttribute("class", "ring");
    ringsG.appendChild(r);
    setTimeout(function () { r.remove(); }, 1100);
  }

  /* Playing it with a pointer: up is pressure, sideways a bend (a pad's width, two semitones). */
  var drag = {};
  function down(e) {
    var t = e.target;
    if (!t.dataset || t.dataset.pad === undefined) return;
    e.preventDefault();
    try { svg.setPointerCapture(e.pointerId); } catch (err) { /* moves still arrive */ }
    var box = t.getBoundingClientRect(), pad = +t.dataset.pad;
    drag[e.pointerId] = { pad: pad, x: e.clientX, y: e.clientY, w: box.width, h: box.height };
    padEls[pad].classList.add("down");
    ring(pad);
    if (o.onPress) o.onPress(pad, { pressure: 0.5, bend: 0 });
  }
  function move(e) {
    var d = drag[e.pointerId];
    if (!d || !o.onMove) return;
    o.onMove(d.pad, {
      pressure: Math.max(0, Math.min(1, 0.5 - (e.clientY - d.y) / d.h * 0.8)),
      bend: Math.max(-2, Math.min(2, (e.clientX - d.x) / d.w * 2))
    });
  }
  function up(e) {
    var d = drag[e.pointerId];
    if (!d) return;
    delete drag[e.pointerId];
    if (!(touched & (1 << d.pad))) padEls[d.pad].classList.remove("down");
    if (o.onRelease) o.onRelease(d.pad);
  }
  var playable = !!(o.onPress || o.onMove || o.onRelease);
  if (playable) {
    svg.style.touchAction = "none";
    svg.addEventListener("pointerdown", down);
    svg.addEventListener("pointermove", move);
    svg.addEventListener("pointerup", up);
    svg.addEventListener("pointercancel", up);
  }

  var api = {
    /** 24 letters (MIRROR's roles): root pads glow magenta. */
    setRoles: function (roles) {
      for (var p = 0; p < 24; p++) padEls[p].classList.toggle("root", String(roles || "").charAt(p) === "r");
    },
    /** Bit n = pad n + 1 touched (MIRROR's touched): pressed pads fill, new ones send a ring. */
    setTouched: function (mask) {
      for (var p = 0; p < 24; p++) {
        var on = !!(mask & (1 << p)), was = !!(touched & (1 << p));
        if (on && !was) ring(p);
        if (on !== was) padEls[p].classList.toggle("down", on);
      }
      touched = mask;
    },
    /** The six keys: bits 0-5 held ("-", "+", triangle, diamond, square, circle), lights 0-1 each. */
    setKeys: function (held, lights) {
      keyEls.forEach(function (k, n) {
        var level = lights ? +lights[n] || 0 : 0;
        k.classList.toggle("down", !!(held & (1 << n)));
        k.classList.toggle("lit", level > 0.02);
        k.style.setProperty("--lit", level.toFixed(3));
      });
    },
    /** A MIRROR / MIRROR KEYS line: roles, touched pads, keys. Returns it parsed (or null). */
    applyMirror: function (line) {
      var m = parseMirror(line);
      if (!m) return null;
      api.setRoles(m.roles);
      api.setTouched(m.touched);
      if (m.held !== null) api.setKeys(m.held, m.lights);
      return m;
    },
    /** A pad lit as if pressed (0-23), with its ring. */
    flash: function (pad) { ring(pad); },
    pads: padEls,
    keys: keyEls,
    keyNames: KEY_NAMES,
    destroy: function () {
      if (playable) {
        svg.removeEventListener("pointerdown", down);
        svg.removeEventListener("pointermove", move);
        svg.removeEventListener("pointerup", up);
        svg.removeEventListener("pointercancel", up);
      }
      while (svg.firstChild) svg.removeChild(svg.firstChild);
    }
  };
  return api;
}
