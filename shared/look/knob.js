/* The console dial, as the player's macros: a thin ring like TILES's circle
 * key, a faint track, one magenta arc of light to the value with a small
 * white light at its tip, the value inside. Drag up or right, arrow keys,
 * double-click for the default. Styles: look.css. */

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
    '<path class="trk" d="' + arcD(ARC_R, START, START + SWEEP) + '"/><path class="arc a1"/><path class="arc a2"/><path class="arc a3"/>' +
    '<circle class="tip-glow" r="6"/><circle class="tip" r="2.6"/></svg><em></em></div><b></b><span></span>';
  el.querySelector("b").textContent = o.label;
  el.querySelector("span").textContent = o.sub || "";
  host.appendChild(el);
  var arcs = el.querySelectorAll(".arc"), tips = el.querySelectorAll(".tip-glow, .tip"), readout = el.querySelector("em");

  function clamp(v) { return Math.min(Math.max(+v || 0, 0), 1); }
  function show() {
    var a = START + SWEEP * value, d = arcD(ARC_R, START, a), t = xy(ARC_R, a);
    arcs.forEach(function (p) { p.setAttribute("d", d); });
    tips.forEach(function (c) { c.setAttribute("cx", t[0].toFixed(2)); c.setAttribute("cy", t[1].toFixed(2)); });
    readout.textContent = format(value);
    el.setAttribute("aria-valuenow", String(Math.round(value * 100)));
    el.setAttribute("aria-valuetext", format(value));
  }
  var liveTimer = 0;
  /* Lit while it turns, by hand or from outside. */
  function live() {
    el.classList.add("live");
    clearTimeout(liveTimer);
    liveTimer = setTimeout(function () { el.classList.remove("live"); }, 400);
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
    destroy: function () { clearTimeout(liveTimer); host.innerHTML = ""; }
  };
}
