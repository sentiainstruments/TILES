// A headless check of the WebAssembly engine (node tools/web_engine/check.mjs):
// every factory sound loads and a note sounds; prints what the module imports.
import { readFileSync } from "node:fs";

const bytes = readFileSync(new URL("../../dist/web_engine/tiles_engine.wasm", import.meta.url));
const module = new WebAssembly.Module(bytes);
const imports = WebAssembly.Module.imports(module);
console.log("imports:", imports.map(i => `${i.module}.${i.name}`).join(", ") || "none");

// WASI calls the engine never needs on a page: answered, not done.
const wasi = {};
for (const i of imports) if (i.module === "wasi_snapshot_preview1") wasi[i.name] = () => 0;
const { exports: e } = new WebAssembly.Instance(module, { wasi_snapshot_preview1: wasi });
e._initialize?.();
e.te_init();

const name = slot => {
  const p = e.te_name(slot), m = new Uint8Array(e.memory.buffer);
  let s = "";
  for (let i = p; m[i]; i++) s += String.fromCharCode(m[i]);
  return s;
};

let silent = [], t0 = performance.now(), frames = 0;
for (let slot = 0; slot < e.te_slots(); slot++) {
  if (!name(slot)) continue;
  e.te_init();
  e.te_set_patch(1, slot);
  e.te_midi(0x91, 60, 110);
  let sum = 0, n = 0;
  for (let b = 0; b < 375; b++) { // 1 s in 128-frame blocks
    if (b === 250) e.te_midi(0x81, 60, 64);
    const out = new Float32Array(e.memory.buffer, e.te_render(128), 256);
    for (const v of out) { sum += v * v; n++; }
    frames += 128;
  }
  const db = 10 * Math.log10(sum / n + 1e-20);
  if (db < -70) silent.push(`${slot + 1} ${name(slot)}`);
}
const ms = performance.now() - t0;
console.log(`rendered ${(frames / 48000).toFixed(0)} s of audio in ${ms.toFixed(0)} ms (${(frames / 48000 * 1000 / ms).toFixed(0)}x real time)`);
console.log("silent:", silent.join(", ") || "none");
