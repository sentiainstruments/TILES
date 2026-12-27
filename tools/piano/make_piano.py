#!/usr/bin/env python3
"""TILES's recorded piano, made from recordings of a grand (README.md).

    python3 -I tools/piano/make_piano.py RECORDINGS              # the firmware's set
    python3 -I tools/piano/make_piano.py RECORDINGS --out FILE   # another file

RECORDINGS holds ff.<note>.aiff and mf.<note>.aiff, stereo, 16 bits, for the
notes in ZONES. Writes firmware/src/audio/piano_set.bin. The same recordings
give the same bytes. Needs numpy and cc; takes under a minute.
"""
import argparse
import ctypes
import os
import struct
import subprocess
import tempfile
from concurrent.futures import ProcessPoolExecutor

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "..", "firmware", "src", "audio", "piano_set.bin")

# note: rate of the loud one, of the medium one, seconds as recorded before
# the loop, and how long the loop may be (s)
ZONES = {
    "C1": (20000, 12000, 1.7, (0.62, 0.80)), "F1": (20000, 12000, 1.65, (0.58, 0.74)),
    "Bb1": (20000, 12000, 1.6, (0.52, 0.68)), "Eb2": (22000, 12000, 1.5, (0.48, 0.62)),
    "Ab2": (22000, 12000, 1.45, (0.42, 0.56)), "Db3": (22000, 12000, 1.4, (0.40, 0.52)),
    "Gb3": (22000, 12000, 1.35, (0.38, 0.50)), "B3": (22000, 14000, 1.3, (0.36, 0.46)),
    "E4": (22000, 14000, 1.2, (0.34, 0.44)), "A4": (22000, 16000, 1.1, (0.32, 0.42)),
    "D5": (22000, 16000, 1.0, (0.28, 0.38)), "G5": (22000, 16000, 0.9, (0.26, 0.34)),
    "C6": (22000, 18000, 0.8, (0.22, 0.30)), "F6": (22000, 18000, 0.65, (0.18, 0.26)),
    "Bb6": (22000, 20000, 0.5, (0.14, 0.20)), "Eb7": (22000, 20000, 0.36, (0.10, 0.16)),
    "Ab7": (22000, 22000, 0.25, (0.08, 0.12)),
}
STRENGTHS = ("ff", "mf")
CLEAN_RATE = 24000
BLOCK, PAST, PREDICTORS = 32, 4, 8
AIR_DB = 3.0  # over 2.5 kHz
# How far off equal temperament the piano is tuned, cents by key.
STRETCH = ([24, 40, 52, 76, 88, 99, 104], [-9, -3, 0, 1, 6, 11, 14])
PITCH = {"C": 0, "Db": 1, "D": 2, "Eb": 3, "E": 4, "F": 5, "Gb": 6, "G": 7, "Ab": 8, "A": 9, "Bb": 10, "B": 11}


def midi(note):
    return PITCH[note[:-1]] + 12 * (int(note[-1]) + 1)


def hz(key):
    return 440 * 2 ** ((key - 69) / 12)


def db(v):
    return 20 * np.log10(np.maximum(v, 1e-9))


def rms(x):
    return np.sqrt((x ** 2).mean())


def rise(n):
    """A raised cosine from 0 towards 1."""
    return 0.5 - 0.5 * np.cos(np.pi * np.arange(n) / n)


# ---- 1. the recordings, cleaned ---------------------------------------------


def load(path):
    """AIFF, 16 bits: samples (-1..1, a column a side) and the rate."""
    with open(path, "rb") as f:
        d = f.read()
    assert d[:4] == b"FORM" and d[8:12] == b"AIFF", path
    at, sides, rate, x = 12, 2, 44100, None
    while at + 8 <= len(d):
        kind, size = d[at:at + 4], struct.unpack(">I", d[at + 4:at + 8])[0]
        body = d[at + 8:at + 8 + size]
        if kind == b"COMM":
            sides, _, bits = struct.unpack(">hIh", body[:8])
            assert bits == 16, path
            exponent = struct.unpack(">H", body[8:10])[0] & 0x7FFF
            rate = struct.unpack(">Q", body[10:18])[0] * 2.0 ** (exponent - 16383 - 63)
        if kind == b"SSND":
            raw = body[8 + struct.unpack(">I", body[:4])[0]:]
            whole = len(raw) // (2 * sides) * (2 * sides)
            x = np.frombuffer(raw[:whole], dtype=">i2").astype(np.float64).reshape(-1, sides) / 32768
        at += 8 + size + (size & 1)
    return x, rate


def highpass(x, rate, hz_):
    X = np.fft.rfft(x, axis=0)
    f = np.fft.rfftfreq(len(x), 1 / rate)
    g = 1 / np.sqrt(1 + (hz_ / np.maximum(f, 1e-3)) ** 8)
    return np.fft.irfft(X * (g[:, None] if x.ndim > 1 else g), len(x), axis=0)


def onset(mono, rate):
    """The first 2 ms past 6 % of the loudest 2 ms."""
    w = int(rate * 0.002)
    k = len(mono) // w
    e = np.sqrt((mono[:k * w].reshape(k, w) ** 2).mean(1))
    return int(np.argmax(e > e.max() * 0.06)) * w


def denoise(x, rate, on):
    """The room's hiss, heard before the strike and at the end, taken off."""
    n, hop = 4096, 1024
    window = np.sqrt(np.hanning(n + 1)[:-1])
    pad = np.pad(x, (n, n))
    k = (len(pad) - n) // hop + 1
    F = np.array([np.fft.rfft(pad[i * hop:i * hop + n] * window) for i in range(k)])
    power = np.abs(F) ** 2
    first = (on - int(0.02 * rate)) // hop
    before = power[4:max(5, first)] if first > 6 else None
    noise = power[-16:-6].mean(0)
    if before is not None:
        noise = np.maximum(before.mean(0), noise)
    noise = np.convolve(np.pad(noise, 8, "edge"), np.ones(17) / 17, "valid")
    smooth = power.copy()
    smooth[1:-1] = (power[:-2] + power[1:-1] * 2 + power[2:]) / 4
    g = np.clip(1 - 3.0 * noise / np.maximum(smooth, 1e-20), 0.03, 1) ** 0.5
    g = np.where(smooth > 30 * noise, 1, g)
    y = np.zeros(len(pad))
    for i in range(k):
        y[i * hop:i * hop + n] += np.fft.irfft(F[i] * g[i], n) * window
    return (y / 2)[n:n + len(x)]


def resample(x, rate, to, edge):
    """`edge`: the share of the new band the filter closes over."""
    n = len(x)
    m = int(round(n * to / rate))
    X = np.fft.rfft(x, axis=0)
    k = min(m // 2 + 1, len(X))
    f = np.arange(k) * rate / n
    return np.fft.irfft(X[:k] * np.clip((to * 0.5 - f) / (to * edge), 0, 1)[:, None], m, axis=0) * m / n


def clean(path, note):
    """24 kHz stereo, from 3 ms before the strike."""
    x, rate = load(path)
    x = highpass(x, rate, 25 if midi(note) > 30 else 20)
    on = onset(highpass(x.mean(1), rate, 60), rate)
    x = x[:min(len(x), on + int(14 * rate))]
    y = np.stack([denoise(x[:, c], rate, on) for c in (0, 1)], 1)
    y = y[max(0, on - int(0.003 * rate)):]
    r = int(0.002 * rate)
    y[:r] *= (np.arange(r) / r)[:, None]
    y = y[:(len(y) // 441) * 441]
    return resample(y, rate, CLEAN_RATE, 0.03).astype(np.float32).astype(float)


# ---- 2. each one's start, then a loop ----------------------------------------


def partials(x, rate, f0, a, b):
    """The overtones (number, Hz, size) in x[a:b], a stiff string's."""
    s = x[a:b]
    size = 1 << 19
    F = np.sqrt((np.abs(np.fft.rfft(s * np.hanning(len(s))[:, None], size, axis=0)) ** 2).sum(1))
    fr = np.fft.rfftfreq(size, 1 / rate)
    found, stiff, first = [], 2e-4, f0
    for k in range(1, 200):
        guess = first * k * np.sqrt(1 + stiff * k * k)
        if guess > rate * 0.46:
            break
        i = np.where(abs(fr - guess) < max(3.0, min(f0 * 0.3, guess * 0.015 + f0 * 0.03)))[0]
        j = i[F[i].argmax()]
        found.append((k, fr[j], F[j]))
        if k <= 3:
            first = np.median([f / (q * np.sqrt(1 + stiff * q * q)) for q, f, _ in found])
        if 5 <= k <= 25:
            stiff = float(np.clip(np.median([((f / (first * q)) ** 2 - 1) / (q * q) for q, f, _ in found if q >= 4]),
                                  1e-5, 2e-2))
    return found


def align(x, rate, f0):
    """The low overtones' two sides brought within 35 degrees, so the bass
    adds up on one speaker; free above 900 Hz."""
    n = len(x)
    s = x[int(0.04 * rate):int(1.2 * rate)]
    W = np.fft.rfft(s * np.hanning(len(s))[:, None], 1 << 18, axis=0)
    fr = np.fft.rfftfreq(1 << 18, 1 / rate)
    at, turn = [0.0], [0.0]
    for _, q, _ in partials(x, rate, f0, int(0.08 * rate), int(1.3 * rate)):
        if q > 1100:
            break
        i = abs(fr - q) < max(3, min(f0 * 0.25, 12))
        a = np.angle((W[i, 0] * np.conj(W[i, 1])).sum())
        free = np.radians(35 + 145 * np.clip((np.log2(q) - np.log2(350)) / (np.log2(900) - np.log2(350)), 0, 1))
        a = np.sign(a) * max(0, abs(a) - free)
        if abs(a) > 0:
            a = turn[-1] + (a - turn[-1] + np.pi) % (2 * np.pi) - np.pi
        at.append(q)
        turn.append(a)
    at.append(max(at[-1] + f0, 1300))
    turn.append(0.0)
    X = np.fft.rfft(x, axis=0)
    t = np.interp(np.fft.rfftfreq(n, 1 / rate), at, turn)
    X[:, 0] *= np.exp(-0.5j * t)
    X[:, 1] *= np.exp(0.5j * t)
    y = np.fft.irfft(X, n, axis=0)
    y[:8] *= (np.arange(8) / 8)[:, None]
    return y


def weighted(x, rate):
    """Weighted roughly as the ear hears loudness."""
    X = np.fft.rfft(x, axis=0)
    f = np.fft.rfftfreq(len(x), 1 / rate)
    g = (f * f / (f * f + 100 ** 2)) * np.sqrt((1 + (f / 1500) ** 2 * 2.5) / (1 + (f / 1500) ** 2))
    return np.fft.irfft(X * g[:, None], len(x), axis=0)


def loop_length(f, size, rate, shortest, longest):
    """The length (whole blocks) the loudest overtones come nearest to
    turning whole times in; and how far each has to move, Hz."""
    keep = size > size.max() * 3e-3
    best = None
    for n in range(int(shortest * rate / BLOCK) * BLOCK, int(longest * rate / BLOCK) * BLOCK + 1, BLOCK):
        q = np.round(f * n / rate) * rate / n
        cents = 1200 * np.log2(np.maximum(q, 1) / f)
        w = np.sqrt(size / size.max())
        e = ((cents * w)[keep] ** 2).sum() + 40 * (((q - f) * w)[keep] ** 2).sum()
        if best is None or e < best[0]:
            best = (e, n, q - f)
    return best[1], best[2]


def zone(job):
    """One recording: its start as it is, then a loop in which nothing fades
    and every overtone turns whole times; the voice does the fading."""
    path, note, strength = job
    loud_rate, medium_rate, start_s, (shortest, longest) = ZONES[note]
    rate = loud_rate if strength == "ff" else medium_rate
    x = clean(path, note)[36:]
    x[:12] *= (np.arange(12) / 12)[:, None]
    x = resample(x, CLEAN_RATE, rate, 0.04)
    f0 = hz(midi(note))
    x = align(x, rate, f0)
    start = int(start_s * rate / BLOCK) * BLOCK
    found = partials(x, rate, f0, start - int(0.1 * rate), start + int(max(1.2, 2 * longest) * rate))
    f, size = np.array([p[1] for p in found]), np.array([p[2] for p in found])
    n, move = loop_length(f, size, rate, shortest, longest)

    a = start - int(0.5 * rate) if start > int(0.5 * rate) else 0
    s = x[a:start + 2 * n + int(0.5 * rate)].copy()
    t = (np.arange(len(s)) + a - start) / rate
    e = int(0.05 * rate)
    s[:e] *= np.linspace(0, 1, e)[:, None]
    s[-e:] *= np.linspace(1, 0, e)[:, None]
    X, ff = np.fft.fft(s, axis=0), np.fft.fftfreq(len(s), 1 / rate)
    edges = np.concatenate([[0], (f[1:] + f[:-1]) / 2, [f[-1] * 1.02 + f0 * 0.4]])
    soft, at = min(f0 * 0.08, 8.0), start - a
    still = np.zeros_like(s)
    for k in range(len(f) + 1):  # each overtone, then what is above them all
        last = k == len(f)
        low, high = edges[k], rate / 2 if last else edges[k + 1]
        m = np.clip((ff - low) / soft + 0.5, 0, 1) * (1 if last else np.clip((high - ff) / soft + 0.5, 0, 1))
        if k == 0:
            m = (ff > 0) * np.clip((high - ff) / soft + 0.5, 0, 1)
        z = 2 * np.fft.ifft(X * m[:, None], axis=0)
        if last:
            fade, shift = -2.0, 0
        else:
            level = np.log(np.maximum(np.sqrt((np.abs(z[at:at + 2 * n]) ** 2).sum(1)), 1e-9))
            fade, shift = float(np.clip(np.polyfit(t[at:at + 2 * n], level, 1)[0], -12, 0.0)), move[k]
        still += (z * (np.exp(-fade * np.clip(t, 0, None)) * np.exp(2j * np.pi * shift * t))[:, None]).real
    c = rise(n)[:, None]
    loop = (1 - c) * still[at + n:at + 2 * n] + c * still[at:at + n]
    cross = min(int(0.12 * rate), start // 3)
    q = rise(cross)[:, None]
    y = np.concatenate([x[:start], loop])
    y[start - cross:start] = (1 - q) * x[start - cross:start] + q * loop[n - cross:]
    if midi(note) > 44:
        cents = 1200 * np.log2(f[0] / f0)
    else:
        cents = 1200 * np.log2(np.median([f[k] / np.sqrt(1 + 1e-4 * (k + 1) ** 2) / (k + 1) for k in range(2, 6)]) / f0)
    return {"note": note, "strength": strength, "rate": rate, "start": start, "y": y.astype(np.float32).astype(float),
            "partials": f, "cents": cents, "whole": x[:int(9 * rate)].astype(np.float32).astype(float)}


# ---- 3. the seventeen made one instrument ------------------------------------


def eq(x, rate, gain_db):
    """gain_db(f), no phase turned."""
    n = len(x) + 4096
    X = np.fft.rfft(np.concatenate([x, np.zeros((4096, 2))]), axis=0)
    return np.fft.irfft(X * (10 ** (gain_db(np.fft.rfftfreq(n, 1 / rate)) / 20))[:, None], n, axis=0)[:len(x)]


def band(x, rate, low, high):
    s = x[:int(0.4 * rate)]
    X = (np.abs(np.fft.rfft(s, axis=0)) ** 2).sum(1)
    f = np.fft.rfftfreq(len(s), 1 / rate)
    return 10 * np.log10(X[(f >= low) & (f < high)].sum() + 1e-15)


def closed(f, hz_):
    """The voice's two-pole filter closed to hz_, dB."""
    return -20 * np.log10(1 + (f / hz_) ** 2)


def strike_level(x, rate):
    return db(rms(weighted(x[:int(0.4 * rate)], rate)))


def match(zones, keys):
    """Image, brightness and loudness drawn to smooth lines along the keys."""
    for z in zones.values():
        z["y"] = eq(z["y"], z["rate"], lambda f: AIR_DB * (f * f) / (f * f + 2500 ** 2))
    notes = list(ZONES)
    for strength in STRENGTHS:
        row = [zones[n, strength] for n in notes]
        for z, want in zip(row, np.linspace(-3.0, 3.0, len(row))):
            side = db(np.sqrt((weighted(z["y"][:int(0.6 * z["rate"])], z["rate"]) ** 2).mean(0)))
            c = want - (side[1] - side[0])
            z["y"] = z["y"] * 10 ** (np.array([-c / 2, c / 2]) / 20)
        bright = np.array([band(z["y"], z["rate"], 1200, 4000) - band(z["y"], z["rate"], 60, 1200) for z in row])
        low = keys < 76
        line = np.polyval(np.polyfit(keys[low], bright[low], 2), keys)
        for z, g in zip(row, np.where(low, np.clip((line - bright) * 0.7, -5, 5), 0)):
            z["y"] = eq(z["y"], z["rate"], lambda f, g=g: g * (f * f) / (f * f + 1500 ** 2))
    # The loud ones on a gentle line; a medium one as its loud one closed to
    # 1.8 kHz, where the voice hands over (piano_voice.c, LOUD_FROM_OCT).
    for n, key in zip(notes, keys):
        loud, medium = zones[n, "ff"], zones[n, "mf"]
        want = -20 - 2.5 * max(0, (40 - key) / 16) - 4.0 * max(0, (key - 84) / 16)
        level = strike_level(loud["y"], loud["rate"])
        cut = 1800.0 * 2 ** (0.6 * max(0, (key - 72) / 12))
        softer = strike_level(eq(loud["y"], loud["rate"], lambda f, cut=cut: closed(f, cut)), loud["rate"])
        loud["gain"] = want - level
        medium["gain"] = want - level + softer - strike_level(medium["y"], medium["rate"])


def tail(z):
    """How the recording goes on from the loop: its level (a share fades
    quickly, the rest slowly) and its top (closes in a time, to a place)."""
    x, rate, f = z["whole"], z["rate"], z["partials"]
    times, w, f0 = [0, 0.3, 0.6, 1, 1.5, 2.2, 3, 4, 5.5], int(max(0.16, 2.5 / max(f[0], 20)) * rate), f[0]
    level = []
    for t in times:
        a = z["start"] + int(t * rate) - w // 2
        s = x[max(a, 0):max(a, 0) + w]
        s = s * np.hanning(len(s))[:, None]
        turn = np.exp(-2j * np.pi * np.outer(f, np.arange(len(s)) / rate))
        level.append(db(np.sqrt((np.abs(turn @ s) ** 2).sum(1)) * 2 / len(s)))
    level = np.array(level)
    drop, top, fits = level - level[0], level[0].max(), []
    for i in range(1, len(times)):
        w = 10 ** ((np.maximum(level[0], level[i] + 6) - top) / 40)
        w = np.where(level[0] < top - 50, 0, w)
        best = None
        for cut in np.geomspace(max(500, 3 * f0), 24000, 50):
            q = drop[i] - closed(f, cut)
            e = np.sum(q * w) / w.sum()
            for _ in range(3):  # beating lifts single overtones: they count less
                ww = w / (1 + ((q - e) / 8) ** 2)
                e = np.sum(q * ww) / ww.sum()
            e = min(e, 0.5 if i < 3 else -0.5 * times[i])
            miss = np.sum(w * np.minimum((q - e) ** 2, 300))
            best = (miss, e, cut) if best is None or miss < best[0] else best
        fits.append(best)
    t, e, cut = np.array(times[1:]), np.array([b[1] for b in fits]), np.array([b[2] for b in fits])
    fade = None
    for share in np.linspace(0, 0.95, 20):
        for quick in np.geomspace(0.08, 2, 16):
            for slow in np.geomspace(0.15, 9, 24):
                if slow < quick:
                    continue
                m = db(share * np.exp(-t / quick) + (1 - share) * np.exp(-t / slow))
                miss = (((m - e) * np.where(e > -45, 1, 0.3)) ** 2 / (1 + t)).sum()
                fade = (miss, share, quick, slow) if fade is None or miss < fade[0] else fade
    dark, lowest = None, max(500, 3 * f0)
    y = np.log2(np.clip(cut, lowest, 16000))
    for time in np.geomspace(0.25, 12, 28):
        for floor in np.geomspace(lowest, 12000, 30):
            m = -0.5 * np.log2((1 - np.exp(-t / time)) / floor ** 2 + 1 / 20000.0 ** 2)
            miss = (np.abs(m - y) * 10 ** (e / 60) / (1 + 0.5 * t)).sum()
            dark = (miss, time, floor) if dark is None or miss < dark[0] else dark
    return fade[1:], dark[1:]


# ---- 4. three bits a sample ---------------------------------------------------


def fit_predictors(x, chosen, damp):
    """The best predictor for the blocks that chose each."""
    out = []
    for k in range(PREDICTORS):
        R, v = np.zeros((PAST, PAST)), np.zeros(PAST)
        for c in range(2):
            past = np.concatenate([np.zeros(PAST), x[:, c]])
            H = np.stack([past[PAST - 1 - j:len(past) - 1 - j] for j in range(PAST)], 1)
            for b in np.where(chosen[c] == k)[0]:
                h, t = H[b * BLOCK:(b + 1) * BLOCK], x[b * BLOCK:(b + 1) * BLOCK, c]
                w = 1 / ((t * t).sum() + 100)
                R += w * (h.T @ h)
                v += w * (h.T @ t)
        out.append(np.array([1.9, -0.95, 0, 0]) if np.trace(R) == 0 else
                   np.linalg.solve(R + np.eye(PAST) * np.trace(R) / PAST * damp, v))
    return np.ascontiguousarray(np.array(out, np.float32))


def pointer(a, kind):
    return a.ctypes.data_as(ctypes.POINTER(kind))


def pack(job):
    y, scale, library = job
    encode = ctypes.CDLL(library).encode
    encode.restype = ctypes.c_double
    x = np.asfortranarray((y * scale).astype(np.float32))
    blocks, best = len(x) // BLOCK, None
    for damp in (3e-6, 1e-6, 3e-7):
        chosen = [np.minimum((np.arange(blocks) / blocks) ** 0.5 * 8, 7).astype(int)] * 2
        for _ in range(7):
            predictors = fit_predictors(x, chosen, damp)
            picks, out, e = np.zeros((2, blocks), np.int32), np.zeros((2, blocks * 13), np.uint8), 0
            for c in range(2):
                side = np.ascontiguousarray(x[:, c])
                e += encode(pointer(side, ctypes.c_float), len(x), pointer(predictors, ctypes.c_float),
                            pointer(picks[c], ctypes.c_int), pointer(out[c], ctypes.c_ubyte))
            chosen = [picks[0].copy(), picks[1].copy()]
            if best is None or e < best[0]:
                best = (e, predictors.copy(), out.copy())
    return best[1], best[2]


def build(recordings, out, pool, library):
    notes = list(ZONES)
    keys = np.array([midi(n) for n in notes])
    order = [(n, s) for n in notes for s in STRENGTHS]
    paths = [(os.path.join(recordings, f"{s}.{n}.aiff"), n, s) for n, s in order]
    zones = dict(zip(order, pool.map(zone, paths)))
    print("looped", len(zones), "recordings", flush=True)
    match(zones, keys)
    cents = np.array([zones[n, "ff"]["cents"] for n in notes])
    top = zones[notes[-1], "ff"]  # too short for the overtones' way: its first one
    s = top["whole"][200:6000].sum(1)
    F = np.abs(np.fft.rfft(s * np.hanning(len(s)), 1 << 18))
    fr, f0 = np.fft.rfftfreq(1 << 18, 1 / top["rate"]), hz(keys[-1])
    i = (fr > f0 * 0.95) & (fr < f0 * 1.07)
    cents[-1] = 1200 * np.log2(fr[i][F[i].argmax()] / f0)
    target = np.interp(keys, *STRETCH)
    tails = list(pool.map(tail, [zones[o] for o in order]))
    scales = [30000 / np.abs(zones[o]["y"]).max() for o in order]
    packed = list(pool.map(pack, [(zones[o]["y"], g, library) for o, g in zip(order, scales)]))

    # The head, then tiles_piano_note_t (piano_voice.h) a recording, then
    # their blocks, left and right by turns.
    base, heads, body = 16 + 192 * len(order), b"", b""
    for (note, strength), (fade, dark), scale, (predictors, blocks) in zip(order, tails, scales, packed):
        z, k = zones[note, strength], notes.index(note)
        count = blocks.shape[1] // 13
        data = np.stack([blocks[0].reshape(count, 13), blocks[1].reshape(count, 13)], 1).tobytes()
        root, gain = keys[k] + (cents[k] - target[k]) / 100, 10 ** (z["gain"] / 20) / scale
        heads += struct.pack("<IHHffffffffffII", base + len(body), z["start"] // BLOCK, count, root,
                             z["rate"] / 48000.0, gain, *fade, 0.0, *dark, 0.0, int(keys[k]), strength == "ff")
        heads += b"\0" * 8 + predictors.astype("<f4").tobytes()
        body += data + b"\0" * (-len(data) % 4)
    with open(out, "wb") as f:
        f.write(struct.pack("<4sIII", b"PNO1", len(order), base + len(body), 0) + heads + body)
    print(len(order), "recordings,", base + len(body), "bytes:", os.path.relpath(out))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("recordings")
    p.add_argument("--out", default=OUT)
    a = p.parse_args()
    with tempfile.TemporaryDirectory() as d, ProcessPoolExecutor(6) as pool:
        library = os.path.join(d, "encode.so")
        subprocess.run(["cc", "-O3", "-ffast-math", "-shared", "-fPIC", "-o", library, os.path.join(HERE, "encode.c")],
                       check=True)
        build(a.recordings, a.out, pool, library)


if __name__ == "__main__":
    main()
