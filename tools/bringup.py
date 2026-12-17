#!/usr/bin/env python3
"""First Edition bring-up, pads not connected (docs/hardware/first-edition.md,
section 9): which chips answer, then each control, sensor, light and the
stereo out, one at a time, with a pass/fail report saved to dist/bringup/.

    ~/.venvs/tiles-tools/bin/python tools/bringup.py            # every step
    ~/.venvs/tiles-tools/bin/python tools/bringup.py --check    # chips and sensors only

Several TILES plugged in: it picks the one that says board=first-edition
(or TILES_SERIAL=<chip id> picks one). Needs firmware with PROBE (built with
-DTILES_BOARD=first_edition).
"""

import datetime
import os
import select
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tiles_control as tc  # noqa: E402

KEYS = [(0, "minus"), (1, "plus"), (2, "triangle"), (3, "diamond"), (4, "square (Sentia)"),
        (5, "encoder push (shift)"), (6, "wheel click")]
JACK_BIT = 7
HALL_DELTA = 1500  # raw counts (~3.7 mT at the +-80 mT range): a key pressed or a magnet near
PURE_SLOT = 85     # Dream, lead, column 1: a plain sine
DEFAULT_SLOT = 1

# Chip ID -> unit name (docs/hardware/first-edition-units.md).
UNITS = {"FA31A5C17CECE8E8": "TILES-FE-01"}

results = []


def note(step, ok, detail=""):
    mark = {True: "PASS", False: "FAIL", None: "SKIP"}[ok]
    results.append((step, mark, detail))
    print(f"  [{mark}] {step}" + (f": {detail}" if detail else ""))


def ask(prompt):
    return input(f"\n{prompt} ").strip().lower()


def yes(prompt):
    return ask(prompt + " [y/n]").startswith("y")


def enter_pressed():
    return select.select([sys.stdin], [], [], 0)[0] and sys.stdin.readline() is not None


def find_first_edition():
    serials = []
    for vid, pid in tc.USB_IDS:
        for d in tc.usb.core.find(find_all=True, idVendor=vid, idProduct=pid):
            serials.append(tc.serial_of(d) or "")
    if os.environ.get("TILES_SERIAL"):
        serials = [os.environ["TILES_SERIAL"]]
    if not serials:
        print("No TILES on USB. A blank board is in BOOTSEL instead: flash it first (tools/flash.sh).")
        sys.exit(1)
    for serial in serials:
        os.environ["TILES_SERIAL"] = serial
        s = tc.Session(*tc.find_vendor_endpoints())
        s.drain()
        info = kv(s, "INFO")
        if info.get("board", "").startswith("first-edition") or len(serials) == 1:
            return s, serial, info
    print("No First Edition board found (INFO board=first-edition). Is it flashed with the First Edition build?")
    sys.exit(1)


def lines(s, cmd):
    s.ep_out.write((cmd + "\n").encode(), timeout=2000)
    out = []
    while True:
        t = s.read_line(cmd, 4000)
        if t == "OK" or t.startswith("ERR"):
            return out if t == "OK" else out + [t]
        out.append(t)


def kv(s, cmd):
    return dict(l.split("=", 1) for l in lines(s, cmd) if "=" in l)


def one(s, cmd):
    s.ep_out.write((cmd + "\n").encode(), timeout=2000)
    return s.read_line(cmd, 4000)


def hall(s):
    rows = {}
    for l in lines(s, "HALL"):
        f = l.split(",")
        if len(f) >= 10 and f[0].isdigit():
            rows[int(f[0])] = {"z": int(f[3]), "rest": int(f[7]), "ok": f[9] == "1"}
    return rows


def keys_raw(s):
    v = kv(s, "PROBE").get("keys.raw", "0xFF unread").split()
    return int(v[0], 16), v[1] == "ok"


def counts(s):
    p = kv(s, "PROBE")
    return int(p["encoder"].split()[0]), int(p["wheel"].split()[0]), p["encoder"].split()[1], p["wheel"].split()[1]


# ---- steps ----

def step_basics(info):
    print("\n== The board ==")
    for k in ("firmware", "board", "unit", "clk_mhz", "vreg_mv", "temp_c", "power", "fault", "boot.hang", "boot.sensors_ms"):
        if k in info:
            print(f"  {k} = {info[k]}")
    note("boots, no fault", info.get("fault", "none") == "none" and info.get("boot.hang", "none") == "none",
         f"fault={info.get('fault')} boot.hang={info.get('boot.hang')}")


def step_chips(s, info):
    print("\n== Chips ==")
    p = kv(s, "PROBE")
    for k, v in p.items():
        if k.startswith("chip."):
            note(f"{k[5:]} ({' '.join(v.split()[:2])})", v.endswith("ok"))
    note("24 Hall sensors answer", p.get("hall.sensors") == "24/24",
         f"{p.get('hall.sensors')}" + (f", missing pads {p['hall.missing'].strip(',')}" if p.get("hall.missing") else ""))
    if p.get("stereo_out", "").startswith("off") and info.get("device.mode") == "controller":
        note("stereo out running", None, "off in controller mode: tiles_control.py set device.mode standalone, save, reboot")
    else:
        note("stereo out running", p.get("stereo_out", "").startswith("running"), p.get("stereo_out", ""))
    print(f"  power source: {p.get('power.source')}")


def step_hall(s):
    print("\n== Hall sensors ==")
    print("Press each key switch all the way, or with no switches fitted hold a magnet over each sensor,")
    print("one pad at a time.")
    print("Pads are numbered 1-6 across the top row, then 7-12, 13-18, 19-24. Press Enter to stop.")
    seen, peak = set(), {}
    base = {p: r["z"] for p, r in hall(s).items()}
    last = ""
    while len(seen) < 24:
        rows = hall(s)
        for p, r in rows.items():
            d = abs(r["z"] - base.get(p, r["z"]))
            peak[p] = max(peak.get(p, 0), d)
            if d > HALL_DELTA:
                seen.add(p)
        grid = "\n".join("   " + " ".join(("[%2d]" % p) if p in seen else (" %2d " % p) for p in range(r0 * 6 + 1, r0 * 6 + 7))
                         for r0 in range(4))
        if grid != last:
            print(f"\n{grid}\n   {len(seen)}/24 seen")
            last = grid
        if enter_pressed():
            break
        time.sleep(0.1)
    missing = sorted(set(range(1, 25)) - seen)
    note("every Hall sensor moves", not missing, "missing pads " + ",".join(map(str, missing)) if missing else "")
    print("  largest change per pad: " + " ".join(f"{p}:{peak.get(p, 0)}" for p in range(1, 25)))


def step_keys(s):
    print("\n== Keys ==")
    print("Press and release each one: minus, plus, triangle, diamond, square, the encoder's push, the wheel's click.")
    print("Press Enter when done (or to skip the rest).")
    seen = set()
    raw, ok = keys_raw(s)
    if not ok:
        note("keys chip read", False, "TCA9555 at 0x21 doesn't answer")
        return
    idle = raw
    while len(seen) < len(KEYS):
        raw, _ = keys_raw(s)
        for bit, name in KEYS:
            if (idle >> bit) & 1 and not (raw >> bit) & 1 and name not in seen:
                seen.add(name)
                print(f"   {name}")
        if enter_pressed():
            break
        time.sleep(0.05)
    for bit, name in KEYS:
        stuck = not (idle >> bit) & 1
        note(f"key: {name}", name in seen and not stuck, "reads pressed at rest" if stuck else "")


def turn(s, which, how):
    i = 0 if which == "encoder" else 1
    before = counts(s)
    if before[2 + i] != "ok":
        note(f"{which} turns", False, "its PIO didn't start")
        return
    if ask(f"Turn the {which} {how} by exactly 5 clicks, then press Enter (s to skip)") == "s":
        note(f"{which} turns", None, "skipped")
        return
    d = counts(s)[i] - before[i]
    if d == 0:
        note(f"{which} turns", False, "no count")
    else:
        note(f"{which} turns", abs(d) == 5, f"{d:+d} for 5 clicks" + ("" if d > 0 else "; direction reversed (sign in controls.c)")
             + ("" if abs(d) == 5 else "; clicks per count off (QUARTERS_A_DETENT)"))


def step_controls(s):
    print("\n== Encoder, wheel, volume ==")
    turn(s, "encoder", "clockwise")
    turn(s, "wheel", "toward you")
    ask("Turn the volume all the way DOWN, then press Enter")
    lo = int(kv(s, "PROBE")["volume"]) / 1000
    ask("Now all the way UP, then press Enter")
    hi = int(kv(s, "PROBE")["volume"]) / 1000
    good = lo < 0.03 and hi > 0.97
    note("volume knob, full range", good, f"down {lo:.3f}, up {hi:.3f}" + ("; reversed" if lo > hi else ""))


def step_jack(s):
    print("\n== Headphone jack sense ==")
    out = (keys_raw(s)[0] >> JACK_BIT) & 1
    if ask("Plug headphones (or any 6.35 mm plug) into the side jack, then press Enter (s to skip)") == "s":
        note("jack sense", None, "skipped")
        return
    plugged = (keys_raw(s)[0] >> JACK_BIT) & 1
    note("jack sense", out != plugged, f"unplugged reads {out}, plugged reads {plugged}")


def step_lights():
    print("\n== Lights ==")
    note("four underglow lights", yes("Are the four underglow lights on?"))
    note("shift light (in the encoder)", yes("Is the shift light on?"))
    note("key lights", yes("Are the five key lights (minus, plus, triangle, diamond, square) lit?"))


def step_audio(s):
    print("\n== Stereo out ==")
    print("Headphones OFF your ears, volume knob about a third of the way up.")
    if ask("Press Enter to play a 2-second tone (s to skip)") == "s":
        note("stereo out tone", None, "skipped")
        return
    one(s, f"SYNTH PATCH 1 {PURE_SLOT}")
    time.sleep(0.5)
    u0 = kv(s, "PROBE").get("stereo_out", "")
    for _ in range(2):
        one(s, "SYNTH MIDI 9F 69 90")
        time.sleep(2.0)
        one(s, "SYNTH MIDI 8F 69 64")
        u1 = kv(s, "PROBE").get("stereo_out", "")
        heard = ask("Did you hear a clean tone in BOTH ears? [y / n / a = play again]")
        if heard != "a":
            break
    note("stereo out tone", heard.startswith("y"), f"{u0} -> {u1}")
    if heard.startswith("y"):
        ask("Once more for 4 seconds: turn the volume knob while it plays. Press Enter to start")
        one(s, "SYNTH MIDI 9F 69 90")
        time.sleep(4.0)
        one(s, "SYNTH MIDI 8F 69 64")
        note("volume knob sets the level", yes("Did the level follow the knob?"))
    one(s, f"SYNTH PATCH 1 {DEFAULT_SLOT}")


def step_power(s):
    print("\n== 12 V adapter (optional) ==")
    if ask("Plug the 12 V adapter in now, then press Enter (s to skip)") == "s":
        note("12 V selected", None, "skipped")
        return
    time.sleep(0.5)
    src = kv(s, "PROBE").get("power.source")
    note("12 V selected", src == "external-12v", f"power.source={src}")


def main():
    check_only = "--check" in sys.argv
    s, serial, info = find_first_edition()
    print(f"{UNITS.get(serial.upper(), 'SENTIA TILES')} {serial}: {info.get('board')} {info.get('firmware', '')}")
    step_basics(info)
    step_chips(s, info)
    if not check_only:
        step_hall(s)
        step_keys(s)
        step_controls(s)
        step_jack(s)
        step_lights()
        step_audio(s)
        step_power(s)
    failed = [r for r in results if r[1] == "FAIL"]
    print(f"\n== {len(results) - len(failed)} of {len(results)} pass, {len(failed)} fail ==")
    for step, mark, detail in failed:
        print(f"  FAIL {step}" + (f": {detail}" if detail else ""))
    out_dir = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "dist", "bringup")
    os.makedirs(out_dir, exist_ok=True)
    name = UNITS.get(serial.upper(), serial or "board")
    path = os.path.join(out_dir, f"{name}-{datetime.datetime.now():%Y%m%d-%H%M}.txt")
    with open(path, "w") as f:
        f.write(f"SENTIA TILES {serial} {info.get('board')} {info.get('firmware', '')}\n")
        for step, mark, detail in results:
            f.write(f"{mark}  {step}" + (f": {detail}" if detail else "") + "\n")
    print(f"\nSaved: {path}")


if __name__ == "__main__":
    main()
