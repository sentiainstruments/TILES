#!/usr/bin/env python3
"""The First Edition's side wheel (turn, click), encoder (turn, push: shift)
and volume knob on the computer, for the pre-production units that have
none: a page that plays them on a TILES over USB (INPUT, usb_vendor.c),
with the shift light, the Deck's state (TEST DECK STATE) and the screen
(INFO) beside them, and TILES's USB audio played on the computer.

    ~/.venvs/tiles-tools/bin/python tools/controls/controls.py    # then open http://localhost:8771

Close the companion app, the studio or any other tool using the settings
interface first. TILES_CONTROLS_PORT picks another port; TILES_SERIAL picks
a board when several are connected. See README.md."""

import json
import os
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
PORT = int(os.environ.get("TILES_CONTROLS_PORT", "8771"))
CONTROLS = ("WHEEL", "ENC", "POT")
ACTIONS = ("TURN", "DOWN", "UP", "CLICK", "SET")


class Board:
    """One settings session, opened on demand and again after a failure."""

    def __init__(self):
        self.lock = threading.Lock()
        self.session = None
        self.message = "Looking for TILES..."

    def _open(self):
        try:
            import tiles_control
        except SystemExit:
            raise RuntimeError("pyusb is missing: run with ~/.venvs/tiles-tools/bin/python")
        try:
            self.session = tiles_control.Session(*tiles_control.find_vendor_endpoints())
        except SystemExit:
            raise RuntimeError("No TILES found on USB. Plug one in (standalone mode).")
        self.session.drain()

    def _drop(self, exc):
        """Lets go of a board that stopped answering (a restart, a flash): the
        old handle must be released, or macOS refuses the new one."""
        if self.session is not None:
            try:
                import usb.util
                usb.util.dispose_resources(self.session.ep_out.device)
            except Exception:
                pass
        self.session = None
        self.message = f"TILES stopped answering ({exc}). Unplugged?"

    def command(self, line):
        """One line out, one line back (no drain per command: fast enough to follow a wheel)."""
        with self.lock:
            try:
                if self.session is None:
                    self._open()
                self.session.ep_out.write((line + "\n").encode("ascii"), timeout=2000)
                reply = self.session.read_line(line)
                self.message = ""
                return reply
            except RuntimeError as exc:
                self.message = str(exc)
            except (SystemExit, Exception) as exc:  # usb.core.USBError, a board gone
                self._drop(exc)
            return None

    def info(self):
        """INFO as key=value pairs (the nav line split into its own), or None."""
        with self.lock:
            try:
                if self.session is None:
                    self._open()
                lines = self.session.command("INFO", multi_line=True)
            except (SystemExit, Exception) as exc:
                self._drop(exc)
                return None
        info = {}
        for line in lines or []:
            for word in line.split() if line.startswith("nav=") else [line]:
                if "=" in word:
                    key, value = word.split("=", 1)
                    info[key] = value
        return info


BOARD = Board()
INFO_KEYS = ("nav", "wheel", "track", "preview", "device.mode", "audio.streaming", "audio.packets",
             "audio.underruns", "audio.late_frames", "audio.load_pct", "audio.voices")


def deck_state():
    """TEST DECK STATE as a dict: the five tracks' rows, then key=value pairs."""
    line = BOARD.command("TEST DECK STATE")
    if line is None or not line.startswith("playing"):
        return None
    words = line.split()
    tracks = words[1:6]
    state = dict(w.split("=", 1) for w in words[6:] if "=" in w)
    state["tracks"] = tracks
    return state


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def _json(self, obj, code=200):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path in ("/", "/index.html"):
            body = (HERE / "index.html").read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path == "/api/state":
            deck = deck_state()
            self._json({"connected": deck is not None, "message": BOARD.message, "deck": deck})
        elif self.path == "/api/info":
            info = BOARD.info()
            self._json({"info": None if info is None else {k: info.get(k) for k in INFO_KEYS}})
        else:
            self.send_error(404)

    def do_POST(self):
        if self.path != "/api/input":
            self.send_error(404)
            return
        try:
            msg = json.loads(self.rfile.read(int(self.headers.get("Content-Length", "0"))) or b"{}")
            control, action = str(msg.get("control", "")).upper(), str(msg.get("action", "")).upper()
            if control not in CONTROLS or action not in ACTIONS:
                raise ValueError("control or action")
            if (control == "POT") != (action == "SET"):
                raise ValueError("the knob is SET to a level, the others turn and click")
            line = f"INPUT {control} {action}"
            if action == "TURN":
                line += f" {max(-100, min(100, int(msg.get('amount', 0))))}"
            elif action == "SET":
                line = f"INPUT POT {max(0, min(1000, int(msg.get('amount', 0))))}"
        except (ValueError, TypeError) as exc:
            self._json({"ok": False, "error": str(exc)}, 400)
            return
        reply = BOARD.command(line)
        self._json({"ok": reply == "OK", "reply": reply, "message": BOARD.message})


def main():
    server = ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
    print(f"TILES controls: http://localhost:{PORT}  (Ctrl-C to stop)")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
