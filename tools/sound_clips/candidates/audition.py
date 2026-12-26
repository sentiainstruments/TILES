#!/usr/bin/env python3
"""The candidates played beside today's closest sounds: the same hands, the
same notes, the same loudness (README.md).

    audition.py <build.sh's folder> <out folder>

Needs numpy and ffmpeg. Writes <out>/index.html, one file with every clip.
"""
import base64, json, pathlib, random, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

import numpy as np

SR = 48000
# group: [(name, the slot it borrows from 1, today's closest, its slot, phrase, what it is, leaned on)]
SOUNDS = {}
# name: (glossy, tempo, the new sounds: bass chords lead air, today's four)
SONGS = {}
CHORDS = [(53, 60, 63, 67), (49, 56, 60, 65), (56, 60, 63, 70), (51, 58, 62, 67)]  # Fm9 Dbmaj7 Ab Eb


class Hand:
    """Notes as a hand plays them: a few ms and a little strength astray,
    pressure resting where a strike leaves it, then leaning in from there."""

    def __init__(self, bpm, seed=7):
        self.beat, self.ev, self.rng = 60.0 / bpm, [], random.Random(seed)

    def add(self, t, *e):
        self.ev.append((max(t, 0.0), e))

    def note(self, at, length, pitch, vel, ch, lean=None, tilt=None, bend=None, late=0.0):
        t = 0.03 + at * self.beat + self.rng.gauss(0, 0.005) + late
        end = 0.03 + (at + length) * self.beat + self.rng.gauss(0, 0.008)
        v = max(1, min(127, round(vel + self.rng.gauss(0, 4))))
        for s, a, b in ((0xE0, 0, 64), (0xB0, 74, 0), (0xD0, 83, 0)):
            self.add(t - 0.001, "midi", s | ch, a, b)
        self.add(t, "midi", 0x90 | ch, pitch, v)
        self.add(end, "midi", 0x80 | ch, pitch, 64)
        self.move(t, end, lean, lambda x: (0xD0 | ch, round(83 + 44 * x), 0))
        self.move(t, end, tilt, lambda x: (0xB0 | ch, 74, round(127 * x)))
        if bend is not None:  # from this many semitones under, up into the note
            for k in range(25):
                v14 = 8192 + round(bend * (1 - k / 24.0) / 12.0 * 8191)
                self.add(t + 0.0005 + k * 0.006, "midi", 0xE0 | ch, v14 & 127, v14 >> 7)

    def move(self, t, end, shape, message):
        """shape: (beats after the note to start, to be there, to let go)."""
        if shape is None:
            return
        a, b, c = (t + x * self.beat for x in shape)
        k = t
        while k < end:
            x = 0.0 if k < a else (k - a) / (b - a) if k < b else 1.0 if k < c else max(0.0, 1 - (k - c) / 0.35)
            if k >= a:
                self.add(k, "midi", *message(x * x * (3 - 2 * x)))
            k += 0.01

    def chord(self, at, length, notes, vel, first=1, **moves):
        for i, n in enumerate(notes):
            self.note(at, length, n, vel - 3 * (i == 1), first + i, late=0.006 * i, **moves)


def phrase(kind):
    if kind == "keys":
        h = Hand(92)
        for bar, c in enumerate(CHORDS[:3]):
            h.chord(4 * bar, 0.9, c, 96)
            h.chord(4 * bar + 1.5, 0.4, c, 66)
            h.chord(4 * bar + 2.25, 1.6, c, 86)
        for at, n, v in ((2.75, 72, 88), (3.25, 75, 94), (6.75, 77, 98), (7.25, 75, 82), (10.75, 79, 104), (11.5, 75, 84)):
            h.note(at, 0.7, n, v, 7)
        h.chord(12, 5.4, CHORDS[3], 92, lean=(0.8, 2.2, 3.6), tilt=(3.2, 4.2, 5.0))
        return h, 19.5
    if kind == "pad":
        h = Hand(80)
        for bar, c in enumerate(CHORDS):
            h.chord(4 * bar, 3.9, c, 82, first=1 + 4 * (bar % 2), lean=(1.0, 2.6, 3.4) if bar % 2 else None,
                    tilt=(2.0, 3.2, 3.6) if bar == 3 else None)
        return h, 19.5
    if kind == "bass":
        h = Hand(100)
        for bar, r in enumerate((29, 25, 32, 27)):
            r += 12 if bar in (1, 3) else 0
            h.note(4 * bar, 0.8, r, 108, 1)
            h.note(4 * bar + 1.0, 0.3, r + 12, 78, 1)
            h.note(4 * bar + 1.5, 0.8, r, 96, 1)
            h.note(4 * bar + 2.5, 0.35, r + 7, 88, 1)
            h.note(4 * bar + 3.0, 1.05 if bar < 3 else 3.6, r + (10 if bar < 3 else 0), 104, 1,
                   lean=(0.2, 0.8, 0.9) if bar < 3 else (0.6, 1.8, 2.8))
        return h, 19.5
    if kind == "lead":
        h = Hand(88)
        for at, ln, n, v, lean, bend in (
                (0, 0.8, 72, 92, None, None), (0.75, 0.8, 75, 88, None, None), (1.5, 2.2, 77, 104, (0.6, 1.4, 1.9), -2),
                (4, 0.55, 79, 98, None, None), (4.5, 0.55, 77, 84, None, None), (5, 0.55, 75, 88, None, None),
                (5.5, 2.3, 72, 100, (0.7, 1.6, 2.0), None), (8, 0.8, 75, 90, None, None), (8.75, 0.8, 77, 96, None, None),
                (9.5, 0.55, 80, 104, None, None), (10, 5.0, 79, 112, (1.0, 2.6, 4.2), -2)):
            h.note(at, ln, n, v, 1, lean=lean, bend=bend)
        return h, 17.5
    h = Hand(104)  # pluck: sixteenths, some struck harder
    for bar, c in enumerate(CHORDS):
        line = [c[1], c[3], c[2] + 12, c[3], c[1] + 12, c[2], c[3], c[2] + 12]
        for k in range(16 if bar < 3 else 8):
            if k % 8 != 5:
                h.note(4 * bar + k * 0.25, 0.22, line[(k + bar) % 8], (108, 66, 82, 58)[k % 4], 1 + k % 7)
    h.chord(14, 3.0, [n + 12 for n in CHORDS[3]], 96, lean=(0.3, 1.2, 2.4))
    return h, 18.5


def song(bpm, glossy):
    """Eight bars, a sound a track and the drums."""
    h = Hand(bpm, 3)
    bars = 8
    for bar in range(bars):
        c, b = CHORDS[bar % 4], 4 * bar
        root = (29, 25, 32, 27)[bar % 4]
        root += 12 if root < 29 else 0
        for at, v in ((0, 118), (1.75, 86), (2.5, 108)) if not glossy else ((0, 118), (1, 112), (2, 118), (3, 112)):
            h.add(0.03 + (b + at) * h.beat, "drum", 0, v)
        for at in (1, 3):
            h.add(0.03 + (b + at) * h.beat, "drum", 1 if not glossy else 3, 104)
        for k in range(8):
            h.add(0.03 + (b + 0.5 * k + (0.03 if k % 2 else 0)) * h.beat, "drum", 2, 78 if k % 2 else 52)
        for at, ln, n, v in ((0, 0.8, 0, 108), (1.5, 0.45, 12, 82), (2.5, 0.9, 0, 100), (3.5, 0.45, 7, 86)):
            h.note(b + at, ln, root + n, v, 15)
        deep = bar in (3, 7)
        if glossy:
            h.chord_on(b, 0.8, c, 98, 14), h.chord_on(b + 1.5, 0.45, c, 80, 14), h.chord_on(b + 2.75, 1.1, c, 92, 14)
            line = [c[1], c[3], c[2] + 12, c[3], c[1] + 12, c[2], c[3], c[2] + 12]
            for k in range(16):
                if bar >= 2 and k % 8 not in (3, 5):
                    h.note(b + k * 0.25, 0.22, line[(k + bar) % 8], (104, 62, 84, 58)[k % 4], 13)
        else:
            h.chord_on(b, 1.3, c, 92, 14), h.chord_on(b + 1.75, 0.5, c, 72, 14)
            h.chord_on(b + 2.5, 1.45, c, 88, 14, lean=(0.2, 1.0, 1.3) if deep else None)
        h.chord_on(b, 3.95, [n + 12 for n in c[1:]], 72, 12, lean=(0.8, 2.6, 3.4) if deep else None)
    if not glossy:
        for at, ln, n, v, lean in ((16, 1.4, 72, 96, None), (17.5, 0.5, 75, 88, None), (18, 1.9, 77, 104, (0.5, 1.2, 1.6)),
                                   (20, 0.9, 75, 92, None), (21, 2.8, 72, 100, (0.8, 1.8, 2.4)), (24, 0.9, 75, 94, None),
                                   (25, 0.9, 77, 98, None), (26, 1.9, 80, 108, (0.4, 1.1, 1.5)), (28, 3.8, 79, 112, (0.8, 2.2, 3.2))):
            h.note(at, ln, n, v, 13, lean=lean, bend=-2 if n == 77 else None)
    return h, 0.03 + 4 * bars * h.beat + 2.5


def chord_on(self, at, length, notes, vel, ch, lean=None):
    """A chord on one channel (a sequencer lane's: one pressure for all)."""
    for i, n in enumerate(notes):
        self.note(at, length, n, vel, ch, late=0.004 * i, lean=lean if i == 0 else None)


Hand.chord_on = chord_on


def play(w, hand, seconds, head):
    lines = [head] + ["%.5f %s" % (t, " ".join(map(str, e))) for t, e in sorted(hand.ev, key=lambda x: x[0])]
    out = subprocess.run([str(w / "play")], input=("\n".join(lines) + "\n%.3f end\n" % seconds).encode(),
                         stdout=subprocess.PIPE, check=True).stdout
    return np.frombuffer(out, "<f4").reshape(-1, 2).astype(np.float64)


def loudness(x):
    """Gated K-weighted loudness (ITU-R BS.1770), dB."""
    z = np.exp(-2j * np.pi * np.fft.rfftfreq(len(x)))
    k = (1.53512485958697 - 2.69169618940638 * z + 1.19839281085285 * z * z) / \
        (1 - 1.69065929318241 * z + 0.73248077421585 * z * z) * (1 - 2 * z + z * z) / \
        (1 - 1.99004745483398 * z + 0.99007225036621 * z * z)
    y = np.fft.irfft(np.fft.rfft(x, axis=0) * k[:, None], len(x), axis=0)
    n = int(0.4 * SR)
    p = np.array([(y[i:i + n] ** 2).mean(0).sum() for i in range(0, len(y) - n, n // 4)])
    p = p[p > 1e-7]
    return -0.691 + 10 * np.log10(p[p > 0.1 * p.mean()].mean())


def clip(x, rate="160k"):
    """To -18 LUFS (less if it would clip), a fade out, MP3."""
    x = x * 10 ** ((-18.0 - loudness(x)) / 20)
    x = x * min(1.0, 0.94 / np.abs(x).max())
    x[-SR // 2:] *= np.linspace(1, 0, SR // 2)[:, None]
    with tempfile.NamedTemporaryFile(suffix=".mp3") as f:
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-f", "f32le", "-ar", "48000", "-ac", "2", "-i", "-",
                        "-codec:a", "libmp3lame", "-b:a", rate, f.name], input=x.astype("<f4").tobytes(), check=True)
        return base64.b64encode(pathlib.Path(f.name).read_bytes()).decode()


def main():
    if not SOUNDS:
        sys.exit("no candidates: fill in SOUNDS and sounds.inc")
    w, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    jobs = {}
    for rows in SOUNDS.values():
        for name, slot, today, today_slot, kind, *_ in rows:
            hand, end = phrase(kind)
            jobs[name] = (hand, end * hand.beat + 0.5, "sound 1 %d" % slot)
            jobs[today] = (hand, end * hand.beat + 0.5, "sound 1 %d" % today_slot)
    slot = {r[0]: r[1] for rows in SOUNDS.values() for r in rows}
    slot |= {r[2]: r[3] for rows in SOUNDS.values() for r in rows}
    for key, (glossy, bpm, new, today) in SONGS.items():
        for tag, names in (("new", new), ("today", today)):
            slots = [slot[n] for n in names]
            hand, end = song(bpm, glossy)
            jobs["song-%s-%s" % (key, tag)] = (hand, end, "tempo %d\n" % bpm + "\n".join(
                "sound %d %d" % (t, s) for t, s in enumerate(slots)))
    with ThreadPoolExecutor(6) as pool:
        made = dict(zip(jobs, pool.map(lambda j: clip(play(w, *j)), jobs.values())))
    page = (pathlib.Path(__file__).parent / "page.html").read_text()
    data = {"clips": made, "songs": [[key, ", ".join(s[2])] for key, s in SONGS.items()],
            "groups": [[g, [[r[0], r[2], r[5], r[6]] for r in rows]] for g, rows in SOUNDS.items()]}
    out.mkdir(parents=True, exist_ok=True)
    (out / "index.html").write_text(page.replace("/*DATA*/null", json.dumps(data).replace("<", "\\u003c")))
    print("%d clips, %.1f MB: %s" % (len(made), (out / "index.html").stat().st_size / 1e6, out / "index.html"))


if __name__ == "__main__":
    main()
