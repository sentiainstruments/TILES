#!/usr/bin/env python3
"""Loudness, peak and length of every synthesized drum (README.md).

    python3 tools/drum_kit/levels.py        # a table, and the gains that would match
    python3 tools/drum_kit/levels.py --set  # writes those gains into drum_kits.h

A drum is matched to the first kit's on its pad: K-weighted, its loudest
50 ms (a low drum's 200, so a short one isn't lost in a beat), its peak
under PEAK. Needs numpy.
"""
import os
import re
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
AUDIO = os.path.join(HERE, "..", "..", "firmware", "src", "audio")
KITS = ["machine", "deep", "club", "crisp", "studio", "hard"]
DRUMS = ["kick", "snare", "hat", "clap", "open", "rim", "cymbal", "low"]
RATE, SECONDS, PEAK = 48000, 4, 0.82
# Against the first kit's drum on the pad named (its tom is pad 5, where the others open the hat).
LIKE = {"open": ("hat", 1.0), "low": ("open", 1.0)}
UNDER = {("hard", "low"): -4.0}  # the rumble sits under its kick
# So that a whole beat is as loud on each: short drums need more.
LIFT = {"deep": 0.8, "club": 1.8, "crisp": 2.4, "studio": 2.4, "hard": 1.8}


def weight(x):
    """ITU-R BS.1770's two filters."""
    n = len(x) * 2
    z = np.exp(-2j * np.pi * np.fft.rfftfreq(n))
    a = (1.53512485958697 - 2.69169618940638 * z + 1.19839281085285 * z**2) / (
        1 - 1.69065929318241 * z + 0.73248077421585 * z**2)
    b = (1 - 2 * z + z**2) / (1 - 1.99004745483398 * z + 0.99007225036621 * z**2)
    return np.fft.irfft(np.fft.rfft(x, n, axis=0) * (a * b)[:, None], n, axis=0)[: len(x)]


def loudness(x, drum=""):
    p = np.cumsum(np.vstack([np.zeros((1, 2)), weight(x) ** 2]), axis=0)
    w = RATE // (5 if drum in ("kick", "low") else 20)
    return 10 * np.log10(((p[w:] - p[:-w]).sum(axis=1) / w).max() + 1e-12)


def render():
    with tempfile.TemporaryDirectory() as d:
        exe = os.path.join(d, "render")
        subprocess.run(["cc", "-O2", "-I" + AUDIO, os.path.join(HERE, "render_kits.c"), os.path.join(AUDIO, "drum_synth.c"),
                        "-lm", "-o", exe], check=True)
        raw = subprocess.run([exe, str(SECONDS)], check=True, capture_output=True).stdout
    return np.frombuffer(raw, "<f4").reshape(len(KITS), 8, RATE * SECONDS, 2).astype(float)


def main():
    out = render()
    loud = np.array([[loudness(d, n) for d, n in zip(k, DRUMS)] for k in out])
    peak = np.abs(out).max(axis=(2, 3))
    header = os.path.join(AUDIO, "drum_kits.h")
    text = open(header).read()
    gains = [float(g) for g in re.findall(r"\.gain = ([\d.]+)f", text)]
    assert len(gains) == 8 * len(KITS)
    new = list(gains)
    for k, kit in enumerate(KITS):
        for d, drum in enumerate(DRUMS):
            ring = np.nonzero(np.abs(out[k, d]).max(axis=1) > 0.001 * peak[k, d])[0]
            like, plus = LIKE.get(drum, (drum, 0.0))
            want = loudness(out[0, DRUMS.index(like)], drum) + plus + UNDER.get((kit, drum), 0.0) + LIFT.get(kit, 0.0)
            up = 0.0 if k == 0 else min(want - loud[k, d], 20 * np.log10(PEAK / peak[k, d]))
            new[8 * k + d] = gains[8 * k + d] * 10 ** (up / 20)
            print(f"{kit:8} {drum:7} {loud[k, d]:6.1f} dB  peak {peak[k, d]:.2f}  {ring[-1] / RATE:5.2f} s  change {up:+5.1f} dB")
    if "--set" in sys.argv:
        left = iter(new)
        text = re.sub(r"\.gain = [\d.]+f", lambda _: f".gain = {float(f'{next(left):.3g}')}f", text)
        open(header, "w").write(text)


if __name__ == "__main__":
    main()
