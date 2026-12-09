/* The console dial, as the player's macros: a thin ring like TILES's circle
 * key, a faint track, one magenta arc of light to the value, sharp at the
 * value and spreading and fading back toward its start, ending in a solid
 * dot (the synth pictures' light, light.js), the value inside. Lit while
 * it turns. Drag up or right, arrow keys, double-click for the default.
 * Styles: look.css. */

import { PINK, fit, dot, rgba } from "./light.js";

/* The arc's light from its start (0) to the value (1): the line all the way,
 * sharp and bright at the value, softer toward the start where the glow
 * spreads; widths in the ring's units (100 across). */
var ARC = [
  { w: 10, stops: [[0, 0.1], [0.5, 0.12], [1, 0.08]] },
  { w: 5, stops: [[0, 0.12], [1, 0.35]] },
  { w: 2.2, stops: [[0, 0.35], [0.6, 0.75], [1, 1]] },
];

var START = 225, SWEEP = 270, ARC_R = 39; /* clockwise from 12 o'clock: 7:30 to 4:30 */

function xy(r, deg) { var rad = (deg - 90) * Math.PI / 180; return [50 + r * Math.cos(rad), 50 + r * Math.sin(rad)]; }
function arcD(r, a0, a1) {
  if (a1 - a0 < 0.5) return "";
  var p = xy(r, a0), q = xy(r, a1);
  return "M" + p[0].toFixed(2) + " " + p[1].toFixed(2) + " A" + r + " " + r + " 0 " + (a1 - a0 > 180 ? 1 : 0) + " 1 " + q[0].toFixed(2) + " " + q[1].toFixed(2);
}

/**
 * A dial in `host` (emptied first).
 * @param {HTMLElement} host
 * @param {{label: string, sub?: string, value?: number, def?: number,
 *   format?: (v: number) => string, onInput?: (v: number) => void}} options value 0-1
 */
export function createKnob(host, options) {
  var o = options, value = clamp(o.value !== undefined ? o.value : 0), def = clamp(o.def !== undefined ? o.def : value);
  var format = o.format || function (v) { return String(Math.round(v * 100)); };
  host.innerHTML = "";
  var el = document.createElement("div");
  el.className = "tl-knob";
  el.tabIndex = 0;
  el.setAttribute("role", "slider");
  el.setAttribute("aria-label", o.sub ? o.label + ", " + o.sub : o.label);
  el.setAttribute("aria-valuemin", "0");
  el.setAttribute("aria-valuemax", "100");
  el.innerHTML = '<div class="dial"><svg viewBox="0 0 100 100" aria-hidden="true"><circle class="rim" cx="50" cy="50" r="48"/>' +
    '<path class="trk" d="' + arcD(ARC_R, START, START + SWEEP) + '"/></svg><canvas class="lit" aria-hidden="true"></canvas>' +
    '<em></em></div><b></b><span></span>';
  el.querySelector("b").textContent = o.label;
  el.querySelector("span").textContent = o.sub || "";
  host.appendChild(el);
  var readout = el.querySelector("em"), canvas = el.querySelector("canvas.lit"), g = canvas.getContext("2d");
  var lit = 0, litTo = 0, raf = 0;

  function clamp(v) { return Math.min(Math.max(+v || 0, 0), 1); }
  /* The arc as light: a conic gradient along it, layer by layer, then the dot. The canvas reaches
   * past the ring (look.css) so the glow isn't cut. */
  function paint() {
    var d = fit(canvas, g), k = d.w / 130, cx = d.w / 2, cy = d.h / 2, r = ARC_R * k;
    var a0 = (START - 90) * Math.PI / 180, span = SWEEP * value * Math.PI / 180, strength = 0.75 + 0.25 * lit;
    g.globalCompositeOperation = "lighter";
    if (span > 0.02) {
      var path = new Path2D();
      path.arc(cx, cy, r, a0, a0 + span);
      for (var i = 0; i < ARC.length; i++) {
        var grad = g.createConicGradient(a0, cx, cy), share = span / (2 * Math.PI);
        ARC[i].stops.forEach(function (st) { grad.addColorStop(st[0] * share, rgba(PINK, st[1] * strength)); });
        grad.addColorStop(Math.min(share + 0.001, 1), rgba(PINK, 0));
        g.strokeStyle = grad;
        g.lineWidth = ARC[i].w * k;
        g.stroke(path);
      }
    }
    g.globalCompositeOperation = "source-over";
    var tip = a0 + span;
    dot(g, cx + r * Math.cos(tip), cy + r * Math.sin(tip), 4.6 * k, 0.5 + 0.5 * lit, PINK);
  }
  /* Eases toward lit (fast) or back (slow), as the old transitions did. */
  function ease() {
    raf = 0;
    lit += (litTo - lit) * (litTo > lit ? 0.35 : 0.06);
    if (Math.abs(litTo - lit) < 0.01) lit = litTo;
    paint();
    if (lit !== litTo) raf = requestAnimationFrame(ease);
  }
  function show() {
    paint();
    readout.textContent = format(value);
    el.setAttribute("aria-valuenow", String(Math.round(value * 100)));
    el.setAttribute("aria-valuetext", format(value));
  }
  var liveTimer = 0;
  /* Lit while it turns, by hand or from outside. */
  function live() {
    el.classList.add("live");
    litTo = 1;
    if (!raf) raf = requestAnimationFrame(ease);
    clearTimeout(liveTimer);
    liveTimer = setTimeout(function () {
      el.classList.remove("live");
      litTo = 0;
      if (!raf) raf = requestAnimationFrame(ease);
    }, 400);
  }
  function set(v, fromHand) {
    value = clamp(v);
    show();
    live();
    if (fromHand && o.onInput) o.onInput(value);
  }

  var drag = null;
  el.addEventListener("pointerdown", function (e) {
    drag = { id: e.pointerId, y: e.clientY, x: e.clientX, v: value };
    try { el.setPointerCapture(e.pointerId); } catch (err) { /* synthetic event */ }
    e.preventDefault();
  });
  el.addEventListener("pointermove", function (e) {
    if (!drag || e.pointerId !== drag.id) return;
    set(drag.v + (drag.y - e.clientY) / 180 + (e.clientX - drag.x) / 360, true);
  });
  var end = function (e) { if (drag && e.pointerId === drag.id) drag = null; };
  el.addEventListener("pointerup", end);
  el.addEventListener("pointercancel", end);
  el.addEventListener("dblclick", function () { set(def, true); });
  el.addEventListener("keydown", function (e) {
    var step = e.shiftKey ? 0.1 : 0.02, k = e.key;
    if (k === "ArrowUp" || k === "ArrowRight") set(value + step, true);
    else if (k === "ArrowDown" || k === "ArrowLeft") set(value - step, true);
    else if (k === "PageUp") set(value + 0.1, true);
    else if (k === "PageDown") set(value - 0.1, true);
    else if (k === "Home") set(0, true);
    else if (k === "End") set(1, true);
    else return;
    e.preventDefault();
  });
  show();

  return {
    el: el,
    get: function () { return value; },
    /** From outside (TILES, MIDI): moves and lights, without onInput. */
    set: function (v) { set(v, false); },
    /** The ring breathing periwinkle, e.g. while it waits to learn a control. */
    setLearning: function (on) { el.classList.toggle("learn", !!on); },
    destroy: function () { clearTimeout(liveTimer); cancelAnimationFrame(raf); host.innerHTML = ""; }
  };
}
