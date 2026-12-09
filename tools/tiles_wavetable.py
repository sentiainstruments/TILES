"""Turns a WAV of single cycles into what a TILES wavetable slot holds:
8 frames of 1024 samples, 16-bit little-endian mono, frame after frame
(firmware/src/audio/wt_store.h). The file is cycle after cycle, 2048
samples each unless told (--cycle); eight are picked evenly from first to
last (fewer than eight: blended between them), each resampled to 1024
and the whole table normalised. Plain Python (no numpy); used by
tiles_control.py `wavetable put`."""

import os
import struct

import tiles_sample

FRAMES = 8
FRAME_SAMPLES = 1024
DEFAULT_CYCLE = 2048


def _cycles(samples, cycle):
    count = len(samples) // cycle
    if count == 0:
        raise tiles_sample.SampleError(f"shorter than one {cycle}-sample cycle (set --cycle)")
    return [samples[i * cycle:(i + 1) * cycle] for i in range(count)]


def _resample_cycle(cycle):
    """One period to FRAME_SAMPLES, band-limited: three copies end to end
    so the filter sees it wrap, then the middle one."""
    n = len(cycle)
    if n == FRAME_SAMPLES:
        return list(cycle)
    out = tiles_sample.resample(list(cycle) * 3, n, FRAME_SAMPLES)
    return out[FRAME_SAMPLES:2 * FRAME_SAMPLES]


def _pick(frames):
    """Eight frames, evenly from the first to the last; between two
    neighbours when there are fewer."""
    k = len(frames)
    picked = []
    for i in range(FRAMES):
        at = i * (k - 1) / (FRAMES - 1) if k > 1 else 0.0
        lo = int(at)
        hi = min(lo + 1, k - 1)
        t = at - lo
        picked.append([a + (b - a) * t for a, b in zip(frames[lo], frames[hi])])
    return picked


def prepare(path, cycle=None, name=None):
    """(the table's bytes, name, notes)."""
    rate, bits, chans = tiles_sample.read_wav(path)
    if not chans or not chans[0]:
        raise tiles_sample.SampleError("no audio in the file")
    mono = [sum(s) / len(chans) for s in zip(*chans)]
    cycle = cycle or (DEFAULT_CYCLE if len(mono) >= DEFAULT_CYCLE else len(mono))
    found = _cycles(mono, cycle)
    frames = _pick([_resample_cycle(c) for c in found])
    for f in frames:  # no DC: the engine builds from harmonics 1 and up
        mean = sum(f) / len(f)
        f[:] = [v - mean for v in f]
    peak = max(max(abs(v) for v in f) for f in frames)
    if peak < 1e-6:
        raise tiles_sample.SampleError("the cycles are silent")
    gain = 0.98 / peak
    data = b"".join(struct.pack("<h", max(-32768, min(32767, round(v * gain * 32767)))) for f in frames for v in f)
    name = tiles_sample.safe_name(name or os.path.splitext(os.path.basename(path))[0])
    notes = [f"{len(found)} cycle{'s' if len(found) != 1 else ''} of {cycle}", f"{bits}-bit", f"{rate / 1000:g} kHz"]
    return data, name, notes
