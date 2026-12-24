#!/usr/bin/env python3
"""A page to audition the clips (dist/sound_clips/index.html): the sounds group by group, as the sound
menu has them, a player a sound. For choosing what goes on the website; not itself published."""

import html
import sys
from pathlib import Path

GROUPS = {"bass": "Bass", "keys": "Keys and chords", "pluck": "Plucks and mallets", "lead": "Leads",
          "strings": "Strings", "pad": "Pads", "texture": "Textures and effects", "bubbles": "Bubbles"}


def main(out):
    out = Path(out)
    groups = {}
    for line in (out / "clips.txt").read_text().splitlines():
        path, kind, length, peak, tag = line.split("\t")[:5]
        mp3 = Path(path).with_suffix(".mp3").name
        if (out / mp3).exists():
            slot = int(mp3.split("-", 1)[0]) - 1
            groups.setdefault(tag, []).append((slot, mp3, mp3.split("-", 1)[1][:-4], length, peak.replace("peak ", "")))
    body = []
    for tag, clips in groups.items():
        cells = []
        for slot, mp3, name, length, peak in clips:
            cells.append(f'<div class="cell"><b>{html.escape(name)}</b><span>{slot + 1} &middot; {length} &middot; '
                         f'{peak}</span><audio controls preload="none" src="{html.escape(mp3)}"></audio></div>')
        body.append(f'<h2>{html.escape(GROUPS.get(tag, tag))}</h2><div class="row">{"".join(cells)}</div>')
    page = f"""<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>TILES sounds</title>
<link href="https://fonts.googleapis.com/css2?family=Exo+2:wght@600;700&family=Sora:wght@300;400&display=swap" rel="stylesheet">
<style>
  :root {{ --ink: #171d3a; --ink-light: #e6e9f6; --ink-2: #9ca3c6; --line: rgba(201, 207, 238, .16); --peri: #94abf9; }}
  body {{ margin: 0; padding: 32px 40px 60px; background: var(--ink); color: var(--ink-light); font: 300 14px/1.5 Sora, sans-serif; }}
  h1 {{ font: 700 28px "Exo 2", sans-serif; margin: 0 0 4px; }}
  .lede {{ color: var(--ink-2); margin: 0 0 24px; }}
  h2 {{ font: 700 20px "Exo 2", sans-serif; margin: 36px 0 4px; }}
  h3 {{ font: 600 12px "Exo 2", sans-serif; letter-spacing: .12em; text-transform: uppercase; color: var(--ink-2); margin: 18px 0 8px; }}
  .row {{ display: grid; grid-template-columns: repeat(6, minmax(0, 1fr)); gap: 10px; }}
  .cell {{ border: 1px solid var(--line); border-radius: 10px; padding: 10px; }}
  .cell b {{ display: block; font: 600 15px "Exo 2", sans-serif; }}
  .cell span {{ color: var(--ink-2); font-size: 11px; }}
  .cell.empty {{ opacity: .4; }}
  audio {{ width: 100%; margin-top: 8px; height: 30px; }}
</style></head><body>
<h1>TILES sounds</h1>
<p class="lede">Every factory sound, played by TILES's own engine on this computer: the same code the board runs,
pressure swells and bends included. A phrase a kind of sound. Slot, length, loudest peak.</p>
{"".join(body)}
<script>
  // One at a time.
  document.addEventListener("play", e => {{
    for (const a of document.querySelectorAll("audio")) if (a !== e.target) a.pause();
  }}, true);
</script>
</body></html>
"""
    (out / "index.html").write_text(page)


if __name__ == "__main__":
    main(sys.argv[1])
