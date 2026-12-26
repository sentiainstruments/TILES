#!/usr/bin/env python3
"""The four pages of sounds as TILES shows them, to hear and choose which
make room for the candidates (README.md).

    picker.py <build.sh's folder> <its folder with `today`> <out folder>
"""
import json, pathlib, re, sys
from concurrent.futures import ThreadPoolExecutor

import numpy as np

from audition import CHORDS, SOUNDS, SR, Hand, clip, play

HERE = pathlib.Path(__file__).parent
SOURCE = HERE / "../../../firmware/src/audio/factory_presets.c"
# Offered on the page, not decided: a near-twin of another, or hardly answers the hand.
SUGGESTED = []


def phrase(tag):
    """Seven seconds: the sound struck, then held and leaned on."""
    h, c, d = Hand(100, 5), CHORDS[0], CHORDS[3]
    if tag == "BASS":
        for at, ln, n, v in ((0, 0.8, 29, 108), (1, 0.3, 41, 78), (1.5, 0.8, 29, 98), (2.5, 0.35, 36, 88), (3, 0.9, 39, 104)):
            h.note(at, ln, n, v, 1)
        h.note(4, 4.5, 29, 108, 1, lean=(1.0, 2.4, 3.6))
    elif tag in ("LEAD", "BUBBLES"):
        for at, ln, n, v in ((0, 0.45, 72, 92), (0.5, 0.45, 75, 84), (1, 0.9, 79, 104), (2, 0.45, 77, 84), (2.5, 1.3, 75, 96)):
            h.note(at, ln, n, v, 1 + int(at * 2) % 2)
        h.note(4, 4.5, 72, 104, 3, lean=(1.0, 2.4, 3.6))
    elif tag == "PLUCK":
        for k, n in enumerate((60, 67, 75, 67, 72, 63, 67, 75, 60, 67, 75, 79)):
            h.note(k * 0.25, 0.22, n, (106, 66, 84, 60)[k % 4], 1 + k % 7)
        h.chord(3.5, 4.5, d, 96, lean=(0.4, 1.4, 3.0))
    elif tag == "KEYS":
        for at, ln, v in ((0, 0.9, 98), (1.5, 0.4, 68), (2.25, 1.5, 88)):
            h.chord(at, ln, c, v)
        h.chord(4, 4.5, d, 94, lean=(1.0, 2.4, 3.6))
    else:  # strings, pads, textures: held
        h.chord(0, 3.9, c, 84)
        h.chord(4, 5.2, d, 88, first=5, lean=(1.0, 2.6, 4.2))
    return h, 11.5 * h.beat


def near(players, sounds):
    """For each sound its two closest: loudness over time and pitch, struck,
    leaned on, tilted and an octave away, in dB apart."""
    n = 2048
    f = np.fft.rfftfreq(n, 1 / SR)
    hz = 700 * (10 ** (np.linspace(2595 * np.log10(1 + 40 / 700), 2595 * np.log10(1 + 16000 / 700), 43) / 2595) - 1)
    bands = np.array([np.clip(np.minimum((f - a) / (b - a), (c - f) / (c - b)), 0, None) for a, b, c in zip(hz, hz[1:], hz[2:])])
    at = np.unique(np.round(np.geomspace(0.015, 2.2, 26) * SR).astype(int))
    window = np.hanning(n)

    def look(s):
        name, tag, slot, new = s
        base, views = 36 if tag == "BASS" else 60, []
        for pitch, vel, lean, tilt, weight in ((base, 100, 0, 0, 2), (base, 45, 0, 0, 0.7), (base, 125, 0, 0, 0.7), (base, 100, 1, 0, 1.5),
                                               (base, 100, 0, 1, 0.8), (base + (24 if tag == "BASS" else -12), 100, 0, 0, 1.2)):
            h = Hand(60)
            h.rng.gauss = lambda mean, _: mean
            h.note(0, 1.8, pitch, vel, 1, lean=(0.4, 0.7, 9) if lean else None, tilt=(0.2, 0.5, 9) if tilt else None)
            x = np.vstack([play(players[new], h, 2.4, "sound 1 %d" % slot), np.zeros((n, 2))])
            views.append((weight, np.array([sum(bands @ np.abs(np.fft.rfft(x[a:a + n, c] * window)) ** 2 for c in (0, 1)) for a in at])))
        top = views[0][1].sum(1).max() + 1e-15
        return np.concatenate([w ** 0.5 * np.clip(10 * np.log10(v / top + 1e-12), -50, 10).ravel() for w, v in views])

    with ThreadPoolExecutor(8) as pool:
        v = np.array(list(pool.map(look, sounds)))
    d = np.sqrt(((v[:, None] - v[None]) ** 2).mean(2) / (6.9 / 6))
    np.fill_diagonal(d, 99)
    return {s[0]: [[sounds[j][0], round(float(d[i][j]), 1)] for j in np.argsort(d[i])[:2]] for i, s in enumerate(sounds)}


def main():
    players = {True: pathlib.Path(sys.argv[1]), False: pathlib.Path(sys.argv[2])}
    out = pathlib.Path(sys.argv[3])
    c = SOURCE.read_text()
    tagged = r'\.name = "(\w+)", \.tag = TILES_TAG_(\w+)'
    today = [(n, t, i + 1, False) for i, (n, t) in enumerate(re.findall(tagged, c[c.index("const synth_patch_t g_factory_presets["):]))]
    tags = dict(re.findall(tagged, (HERE / "sounds.inc").read_text()))
    new = [(r[0], tags[r[0]], r[1], True) for rows in SOUNDS.values() for r in rows]
    assert set(SUGGESTED) <= {s[0] for s in today}
    colours = {t: "#" + "".join("%02x" % round(255 * float(v)) for v in rgb.replace("f", "").split(","))
               for t, rgb in re.findall(r'\[TILES_TAG_(\w+)\] = \{"\w+", \{([^}]+)\}', c)}

    def make(s):
        hand, end = phrase(s[1])
        return clip(play(players[s[3]], hand, end, "sound 1 %d" % s[2]), "112k")

    closest = near(players, today + new)
    with ThreadPoolExecutor(6) as pool:
        clips = dict(zip([s[0] for s in today + new], pool.map(make, today + new)))
    data = {"today": [s[:2] for s in today], "new": [s[:2] for s in new], "colours": colours, "near": closest,
            "suggested": SUGGESTED, "clips": clips}
    out.mkdir(parents=True, exist_ok=True)
    page = (HERE / "picker.html").read_text().replace("/*DATA*/null", json.dumps(data).replace("<", "\\u003c"))
    (out / "index.html").write_text(page)
    print("%d sounds, %.1f MB: %s" % (len(clips), len(page) / 1e6, out / "index.html"))


main()
