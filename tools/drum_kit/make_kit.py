#!/usr/bin/env python3
"""TILES's built-in drum & bass kit, made from nothing but maths (README.md).

    python3 tools/drum_kit/make_kit.py            # the firmware's kit
    python3 tools/drum_kit/make_kit.py --wav DIR  # and a WAV a drum, to listen to

Writes firmware/src/audio/factory_kit.bin (the audio) and .h (where each
drum is in it). The same run always gives the same bytes. Needs numpy.
"""
import argparse
import os
import wave

import numpy as np

RATE = 48000
OUT = os.path.join(os.path.dirname(__file__), "..", "..", "firmware", "src", "audio", "factory_kit")


def seconds(length):
    return np.arange(int(length * RATE)) / RATE


def decay(t, tau):
    return np.exp(-t / tau)


def sweep(t, freq):
    """A sine whose frequency is freq (an array over t)."""
    return np.sin(2 * np.pi * np.cumsum(freq) / RATE)


def filt(x, kind, f, q=0.7071, db=0.0):
    """One biquad (RBJ's cookbook), applied through its response on a padded FFT."""
    n = len(x) * 2 + RATE // 4
    w = np.exp(-2j * np.pi * np.fft.rfftfreq(n))
    w0 = 2 * np.pi * f / RATE
    c, a, g = np.cos(w0), np.sin(w0) / (2 * q), 10 ** (db / 40)
    if kind == "lp":
        b, k = [(1 - c) / 2, 1 - c, (1 - c) / 2], [1 + a, -2 * c, 1 - a]
    elif kind == "hp":
        b, k = [(1 + c) / 2, -(1 + c), (1 + c) / 2], [1 + a, -2 * c, 1 - a]
    elif kind == "bp":
        b, k = [a, 0, -a], [1 + a, -2 * c, 1 - a]
    elif kind == "peak":
        b, k = [1 + a * g, -2 * c, 1 - a * g], [1 + a / g, -2 * c, 1 - a / g]
    else:  # a high shelf
        s = 2 * np.sqrt(g) * a
        b = [g * ((g + 1) + (g - 1) * c + s), -2 * g * ((g - 1) + (g + 1) * c), g * ((g + 1) + (g - 1) * c - s)]
        k = [(g + 1) - (g - 1) * c + s, 2 * ((g - 1) - (g + 1) * c), (g + 1) - (g - 1) * c - s]
    h = (b[0] + b[1] * w + b[2] * w * w) / (k[0] + k[1] * w + k[2] * w * w)
    return np.fft.irfft(np.fft.rfft(x, n) * h, n)[: len(x)]


def drive(x, amount):
    return np.tanh(amount * x) / np.tanh(amount)


def peak(x, to=1.0):
    return x * (to / np.max(np.abs(x)))


def room(x, rng, tau, low, high, delay=0.004):
    """A small room's answer to x: noise dying away, between low and high."""
    t = seconds(tau * 5)
    ir = filt(filt(rng.standard_normal(len(t)) * decay(t, tau), "hp", low), "lp", high)
    ir *= 1 / np.sqrt(np.sum(ir**2))
    n = len(x) + len(ir)
    wet = np.fft.irfft(np.fft.rfft(x, n) * np.fft.rfft(ir, n), n)[: len(x)]
    d = int(delay * RATE)
    return np.concatenate([np.zeros(d), wet[: len(x) - d]])


def cymbal(t, rng, count, low, high, tau_low, tau_high):
    """Metal: many partials nobody could tune, the higher the shorter."""
    f = np.exp(rng.uniform(np.log(low), np.log(high), count))
    amp = rng.rayleigh(1.0, count) / np.sqrt(count)
    phase = rng.uniform(0, 2 * np.pi, count)
    place = (np.log(f) - np.log(low)) / (np.log(high) - np.log(low))
    tau = tau_low + (tau_high - tau_low) * place
    tau *= rng.uniform(0.7, 1.4, count)
    out = np.zeros(len(t))
    for i in range(count):
        out += amp[i] * decay(t, tau[i]) * np.sin(2 * np.pi * f[i] * t + phase[i])
    return out


def finish(x, level, fade):
    """No click at the end, no DC, its peak at `level`."""
    n = int(fade * RATE)
    x = np.array(x)
    x[..., -n:] *= 0.5 + 0.5 * np.cos(np.linspace(0, np.pi, n))
    x[..., :8] *= np.linspace(0, 1, 8)
    return peak(x, level)


def wide(rng, make, side):
    """Left and right share most of a layer; `side` is how much they don't."""
    mid, l, r = make(rng), make(rng), make(rng)
    return np.array([mid + side * l, mid + side * r]) / np.sqrt(1 + side * side)


# ---- the drums ----


def kick():
    """Short and hard: a knock into a 52 Hz thump that's gone before the bass note."""
    rng, t = np.random.default_rng(11), seconds(0.34)
    body = sweep(t, 52 + 88 * decay(t, 0.024) + 520 * decay(t, 0.0048))
    body *= (1 - decay(t, 0.0006)) * np.minimum(1.0, 1.15 * decay(np.maximum(t - 0.03, 0), 0.085))
    knock = filt(rng.standard_normal(len(t)), "bp", 240, 0.8) * decay(t, 0.013)
    click = filt(filt(rng.standard_normal(len(t)), "hp", 1500), "lp", 9000) * decay(t, 0.0045)
    x = drive(body + peak(knock, 0.42) + peak(click, 0.6), 2.6)
    x += 0.05 * peak(room(x, rng, 0.03, 200, 4000))
    x = filt(filt(x, "peak", 95, 1.0, 2.5), "peak", 330, 1.0, -3.0)
    return finish(drive(filt(x, "peak", 3200, 0.7, 5.0), 0.9), 0.97, 0.06)


def snare():
    """The two and four: a 190 Hz crack, wires on top, a little room round it."""
    rng, t = np.random.default_rng(23), seconds(0.40)
    body = sweep(t, 190 * (1 + 0.75 * decay(t, 0.0065))) * decay(t, 0.062)
    body += 0.62 * sweep(t, 336 * (1 + 0.4 * decay(t, 0.005))) * decay(t, 0.036)
    body += 0.3 * sweep(t, 552 * np.ones(len(t))) * decay(t, 0.016)
    buzz = 0.72 + 0.28 * np.abs(np.sin(np.pi * 190 * t))  # the wires follow the skin

    def wires(r):
        n = filt(filt(r.standard_normal(len(t)), "hp", 1100), "peak", 3000, 0.5, 7.0)
        return filt(n, "shelf", 9500, db=3.0) * buzz * (0.7 * decay(t, 0.034) + 0.3 * decay(t, 0.105))

    def crack(r):
        return filt(r.standard_normal(len(t)), "hp", 900) * decay(t, 0.0018)

    n = peak(wide(rng, wires, 0.45), 0.85)
    x = 0.72 * peak(body, 0.8) + 1.35 * n + peak(wide(rng, crack, 0.2), 0.8)
    x = drive(x, 1.9)
    mono = x.mean(axis=0)
    x += 0.16 * np.array([peak(room(mono, rng, 0.055, 350, 7500, 0.007)) for _ in range(2)])
    x = np.array([filt(filt(filt(c, "hp", 110), "peak", 205, 1.2, 2.5), "peak", 780, 1.0, -3.5) for c in x])
    return finish(x, 0.95, 0.12)


def hat():
    rng, t = np.random.default_rng(37), seconds(0.095)

    def metal(r):
        x = 0.9 * cymbal(t, r, 60, 5200, 15500, 0.028, 0.014)
        return x + 0.55 * filt(r.standard_normal(len(t)), "hp", 8200) * decay(t, 0.011)

    tick = filt(rng.standard_normal(len(t)), "bp", 4200, 0.7) * decay(t, 0.0009)
    x = peak(wide(rng, metal, 0.5), 0.8) + peak(tick, 0.35)
    x = np.array([filt(filt(c, "hp", 5200), "hp", 4000) for c in x])
    return finish(drive(x, 1.3), 0.7, 0.02)


def ghost():
    """The soft one between the beats: the snare's skin, barely its wires."""
    rng, t = np.random.default_rng(41), seconds(0.17)
    body = sweep(t, 204 * (1 + 0.35 * decay(t, 0.005))) * decay(t, 0.036)
    body += 0.5 * sweep(t, 348 * np.ones(len(t))) * decay(t, 0.02)
    n = filt(filt(rng.standard_normal(len(t)), "hp", 1500), "lp", 7200) * decay(t, 0.026)
    x = 0.8 * peak(body, 0.8) + peak(n, 0.62)
    x += 0.12 * peak(room(x, rng, 0.03, 400, 6000))
    return finish(filt(x, "hp", 150), 0.70, 0.05)


def open_hat():
    rng, t = np.random.default_rng(37), seconds(0.40)  # the closed one's metal, let ring

    def metal(r):
        x = 0.9 * cymbal(t, r, 90, 4600, 15500, 0.150, 0.080)
        return x + 0.45 * filt(r.standard_normal(len(t)), "hp", 7600) * decay(t, 0.055)

    x = peak(wide(rng, metal, 0.55), 0.8)
    x += peak(filt(rng.standard_normal(len(t)), "bp", 4200, 0.7) * decay(t, 0.001), 0.25)
    x = np.array([filt(filt(c, "hp", 4600), "hp", 3600) for c in x])
    return finish(drive(x, 1.4), 0.40, 0.16)


def rim():
    rng, t = np.random.default_rng(53), seconds(0.12)
    x = np.zeros(len(t))
    for f, amp, tau in ((418, 0.55, 0.010), (1130, 0.8, 0.0085), (1762, 1.0, 0.0095), (2790, 0.5, 0.005), (4310, 0.3, 0.003)):
        x += amp * np.sin(2 * np.pi * f * t) * decay(t, tau)
    x = peak(x) + peak(filt(rng.standard_normal(len(t)), "hp", 2500) * decay(t, 0.0011), 0.6)
    x = drive(x, 1.5)
    x += 0.14 * peak(room(x, rng, 0.022, 600, 8000))
    return finish(filt(x, "hp", 300), 0.58, 0.03)


def ride():
    """A clear stick on a big cymbal, the wash coming up under it."""
    rng, t = np.random.default_rng(67), seconds(1.05)
    ping = cymbal(t, rng, 26, 2300, 6800, 0.30, 0.14)

    def wash(r):
        x = cymbal(t, r, 130, 3200, 14500, 0.55, 0.26) * (0.35 + 0.65 * (1 - decay(t, 0.012)))
        return x + 0.10 * filt(r.standard_normal(len(t)), "hp", 6500) * decay(t, 0.20)

    bell = sum(a * np.sin(2 * np.pi * f * t) * decay(t, tau) for f, a, tau in ((742, 1.0, 0.11), (1187, 0.8, 0.13), (1693, 0.6, 0.13)))
    stick = filt(rng.standard_normal(len(t)), "bp", 5200, 0.6) * decay(t, 0.0013)
    x = peak(wide(rng, wash, 0.6), 0.62) + peak(ping, 0.42) + peak(bell, 0.05) + peak(stick, 0.5)
    x = np.array([filt(filt(c, "hp", 520), "shelf", 9000, db=2.0) for c in x])
    return finish(drive(x, 1.2), 0.36, 0.45)


def sub():
    """A sub drop on F, warm enough to be heard on small speakers."""
    t = seconds(0.92)
    x = sweep(t, 43.65 * (1 + 1.9 * decay(t, 0.026)))
    x *= (1 - decay(t, 0.0015)) * decay(np.maximum(t - 0.22, 0), 0.21)
    x = drive(x + 0.10 * x * np.abs(x), 1.9)
    return finish(filt(x, "hp", 24), 0.92, 0.2)


# In the drum machine's order, so a beat works on either kit.
KIT = [
    ("kick", kick), ("snare", snare), ("hat", hat), ("ghost", ghost),
    ("open", open_hat), ("rim", rim), ("ride", ride), ("sub", sub),
]


def main():
    args = argparse.ArgumentParser()
    args.add_argument("--wav", help="also write a WAV a drum into this folder")
    args = args.parse_args()
    data, rows = b"", []
    for name, make in KIT:
        x = np.atleast_2d(make())
        pcm = np.round(x.T * 32767).astype("<i2")
        if len(pcm) * pcm.shape[1] % 2:  # whole 32-bit words: DMA reads those
            pcm = pcm[:-1]
        rows.append((name, pcm.shape[1], len(pcm), len(data)))
        data += pcm.tobytes()
        if args.wav:
            os.makedirs(args.wav, exist_ok=True)
            with wave.open(os.path.join(args.wav, name + ".wav"), "wb") as w:
                w.setnchannels(pcm.shape[1]), w.setsampwidth(2), w.setframerate(RATE)
                w.writeframes(pcm.tobytes())
    with open(OUT + ".bin", "wb") as f:
        f.write(data)
    with open(OUT + ".h", "w") as f:
        f.write("#pragma once\n\n/* Written by tools/drum_kit/make_kit.py: where each drum of the built-in kit\n"
                " * is in factory_kit.bin (16-bit, 48 kHz; factory_kit.S puts it in flash). */\n\n#include <stdint.h>\n\n")
        f.write("typedef struct {\n    uint8_t channels;\n    uint32_t frames, at; /* bytes into it */\n} tiles_factory_drum_t;\n\n")
        f.write("static const tiles_factory_drum_t k_factory_kit[8] = {\n")
        for name, channels, frames, at in rows:
            f.write(f"    {{{channels}u, {frames}u, {at}u}}, /* {name} */\n")
        f.write("};\n")
    print(f"{len(data) / 1024:.0f} KB:", ", ".join(f"{n} {f / RATE * 1000:.0f} ms" for n, _, f, _ in rows))


if __name__ == "__main__":
    main()
