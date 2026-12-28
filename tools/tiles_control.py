#!/usr/bin/env python3
"""Host-side (Mac/Linux), not firmware -- a plain script that talks to
SENTIA TILES' USB vendor control interface (see
shared/protocol/README.md for the wire format this implements, and
firmware/src/usb_vendor/usb_vendor.c for the device side). This is the
"prove it end-to-end" tool for that protocol's first version, not the
real Electron companion app (companion-app/ -- not built yet).

Real feedback: "keep cv gate implemented but off rn. we need the
control software."

Setup (see tools/README.md):
    brew install libusb                      # macOS libusb backend (picotool usually pulls it in)
    python3 -m venv ~/.venvs/tiles-tools     # Homebrew Python refuses a system-wide pip install
    ~/.venvs/tiles-tools/bin/pip install pyusb
    # then run this script as ~/.venvs/tiles-tools/bin/python tools/tiles_control.py ...
    # First run may prompt for the OS's own USB-device access
    # permission for this device/interface -- allow it once.

Usage:
    python3 tools/tiles_control.py list                  # every setting's current value
    python3 tools/tiles_control.py schema                # id / type / range / default of every setting
    python3 tools/tiles_control.py get color.root
    python3 tools/tiles_control.py set color.third 00FF66           # colour scheme: RRGGBB, or none
    python3 tools/tiles_control.py set pedal.mode expression
    python3 tools/tiles_control.py reset color.root                 # one setting back to its default
    python3 tools/tiles_control.py reset ALL
    python3 tools/tiles_control.py save                  # write unsaved changes to flash now
    python3 tools/tiles_control.py info                  # flash-store status
    python3 tools/tiles_control.py fault clear           # forget the saved crash (INFO fault.saved)
    python3 tools/tiles_control.py flash crc firmware.bin # read the program back from flash, compare with the build's
    python3 tools/tiles_control.py reboot bootsel         # reboot into the ROM bootloader (for picotool)
    python3 tools/tiles_control.py reboot app             # plain warm restart back into this firmware
    TILES_SERIAL=F1A60E66E44C9D4B python3 tools/tiles_control.py info   # one of several boards (serial = chip ID)
    python3 tools/tiles_control.py test leds 50          # bench: every LED white at 50% (current tests)
    python3 tools/tiles_control.py test motors 4 100     # bench: pads 1-4's motors at 100% for 8 s
    python3 tools/tiles_control.py test motor 17 80      # one pad's motor (17) at 80% for 1 s
    python3 tools/tiles_control.py haptics               # per-pad haptic counts: asked, started, stopped... (haptics reset clears)
    python3 tools/tiles_control.py touch                 # every pad's touch electrode: reading, baseline, delta (a touch needs > 12)
    python3 tools/tiles_control.py test mode drums       # bench: switch mode (loop.* timing per mode)
    python3 tools/tiles_control.py test off              # bench: back to normal
    python3 tools/tiles_control.py scales                # custom scales on the device (picker pads 16-24)
    python3 tools/tiles_control.py scale get 1
    python3 tools/tiles_control.py scale put 1 Hirajoshi 0,2,3,7,8 pack=japan item=hirajoshi version=1
    python3 tools/tiles_control.py scale delete 1
    python3 tools/tiles_control.py content list          # everything in the content store
    python3 tools/tiles_control.py content clear         # wipe it (custom scales, the menus' order)
    python3 tools/tiles_control.py menu modes            # the mode menu: each pad's mode
    python3 tools/tiles_control.py menu modes 6 sand     # put sand on pad 6 (what was there takes sand's old pad)
    python3 tools/tiles_control.py menu sounds           # the sound menu: each pad's preset slot, page by page
    python3 tools/tiles_control.py menu sounds 1 44      # slot 44 first on page 1
    python3 tools/tiles_control.py menu drums            # the drum pads: each pad's drum (1-8), in reading order
    python3 tools/tiles_control.py menu drums 1 4        # drum 4 on the first drum pad (swapped with what was there)
    python3 tools/tiles_control.py menu reset modes      # back to how TILES ships (or: menu reset sounds / drums)
    python3 tools/tiles_control.py capture 7 6 press.csv # record pad 7's raw Hall data for 6 s
    python3 tools/tiles_control.py tune                  # live tuning: every key, value, default, range
    python3 tools/tiles_control.py tune set bend.deadzone 0.03   # until power-off (the studio does this)
    python3 tools/tiles_control.py tune reset            # all keys back to their defaults (or: tune reset <key>)
    python3 tools/tiles_control.py bench                 # DSP stress test (a -DTILES_DSP_BENCH=ON build only)
    python3 tools/tiles_control.py mode                  # controller or standalone mode (TILES's own sound)
    python3 tools/tiles_control.py mode standalone       # switch: TILES restarts into it (or tap triangle during the boot animation)
    python3 tools/tiles_control.py sample list           # the drum sampler's 8 slots
    python3 tools/tiles_control.py sample put 1 kick.wav # load slot 1 (drum 1); --mono --normalize --keep-silence --name NAME
    python3 tools/tiles_control.py sample put 8 pad.wav --long   # up to 6.5 s, for the granular sounds only
    python3 tools/tiles_control.py sample play 1 100     # hear slot 1 at velocity 100 (TILES's own sound)
    python3 tools/tiles_control.py sample delete 1
    python3 tools/tiles_control.py wavetable list        # the 8 imported wavetables (banks 16-23)
    python3 tools/tiles_control.py wavetable banks       # every wavetable a sound can read, factory and imported
    python3 tools/tiles_control.py wavetable get 1 out.bin # an imported one's 16,384 bytes (no file: a summary)
    python3 tools/tiles_control.py wavetable put 1 morph.wav # cycles of 2048 (--cycle N), 8 picked; --name NAME
    python3 tools/tiles_control.py wavetable delete 1
    python3 tools/tiles_control.py preset list           # the preset slots holding a sound (factory or stored)
    python3 tools/tiles_control.py preset get 1 acid.tpr # slot 1's 508-byte record into a file (no file: hex)
    python3 tools/tiles_control.py preset put 31 acid.tpr # a record into slot 31 (quiet: nothing playing)
    python3 tools/tiles_control.py preset clear 31       # slot 31 back to its factory sound, or empty
    python3 tools/tiles_control.py synth list            # the synth sounds and each track's (standalone mode)
    python3 tools/tiles_control.py synth patch 2 haze    # track 2 plays "haze"
    python3 tools/tiles_control.py synth wavetable 2 17  # track 2's sound reads wavetable 17 now (RAM only; no args: each track's)
    python3 tools/tiles_control.py synth bench           # cycles per sample of one voice of each sound
    python3 tools/tiles_control.py synth bank put rom1a.syx # load a DX7 32-voice bank (standalone mode)
    python3 tools/tiles_control.py synth bank             # the bank's voices
    python3 tools/tiles_control.py synth voice 2 11       # track 2 plays the bank's voice 11
    python3 tools/tiles_control.py synth fx              # each track's effects and the shared ones' settings
    python3 tools/tiles_control.py synth fx 2 reverb 60  # track 2's reverb send to 60 %
    python3 tools/tiles_control.py synth fx bus decay 80 # the plate's decay
    python3 tools/tiles_control.py synth play 2 60,64,67 100 2 [pressure]  # notes on track 2's lane for 2 s

Changes apply immediately and are saved to flash automatically a couple of
seconds after the last one (only while no pad is being touched); `save` just
skips the wait. Settings survive reboots and reflashing. Scale and content
changes are saved before the device answers OK.
"""

import os
import sys
import time

try:
    import usb.core
    import usb.util
except ImportError:
    print("pyusb is required: pip install pyusb (and `brew install libusb` on macOS)", file=sys.stderr)
    sys.exit(1)

# Must match firmware/src/midi/product_identity.h's TILES_USB_VID/_PID -- the
# pid.codes test ID while TILES is pre-production (see that file). Firmware
# from before 2026-09-29 used 0x2E8A:0x100A, which turned out to be another
# product's ID; it's still recognized so an older board can be updated.
USB_IDS = [(0x1209, 0x0001), (0x2E8A, 0x100A)]

# Must match firmware/src/midi/usb_descriptors.c's own vendor interface
# string ("SENTIA TILES Control") -- used to pick the right interface out
# of the device's composite CDC+MIDI+Vendor descriptor set, and it's what
# actually identifies a TILES board (the IDs above only narrow the search),
# so a future change of USB ID doesn't strand this tool.
VENDOR_INTERFACE_STRING = "SENTIA TILES Control"

TIMEOUT_MS = 2000


def serial_of(device):
    try:
        return usb.util.get_string(device, device.iSerialNumber)
    except (usb.core.USBError, ValueError):
        return None


def find_device():
    # TILES_SERIAL (the USB serial = chip ID, as for tools/flash.sh) picks
    # one board when several are connected; otherwise the first one found.
    want = os.environ.get("TILES_SERIAL", "").strip().upper()
    for vid, pid in USB_IDS:
        for device in usb.core.find(find_all=True, idVendor=vid, idProduct=pid):
            if not want or (serial_of(device) or "").upper() == want:
                return device
    ids = ", ".join(f"{vid:04X}:{pid:04X}" for vid, pid in USB_IDS)
    which = f" with serial {want}" if want else ""
    print(f"No SENTIA TILES device found{which} (looked for USB IDs {ids}). Is it plugged in?", file=sys.stderr)
    sys.exit(1)


def find_vendor_endpoints():
    device = find_device()

    for cfg in device:
        for interface in cfg:
            try:
                name = usb.util.get_string(device, interface.iInterface)
            except (usb.core.USBError, ValueError):
                name = None
            if name != VENDOR_INTERFACE_STRING:
                continue

            # pyusb/libusb (not the OS) needs to detach the interface
            # from any kernel driver before claiming it -- harmless
            # no-op on macOS/Windows, where no kernel driver claims an
            # unrecognized vendor interface in the first place.
            try:
                if device.is_kernel_driver_active(interface.bInterfaceNumber):
                    device.detach_kernel_driver(interface.bInterfaceNumber)
            except (usb.core.USBError, NotImplementedError):
                pass

            usb.util.claim_interface(device, interface.bInterfaceNumber)

            ep_out = usb.util.find_descriptor(
                interface, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT
            )
            ep_in = usb.util.find_descriptor(
                interface, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN
            )
            if ep_out is None or ep_in is None:
                print("Vendor interface found but missing an endpoint -- descriptor mismatch?", file=sys.stderr)
                sys.exit(1)
            return ep_out, ep_in

    print(f'No interface named "{VENDOR_INTERFACE_STRING}" found on the device.', file=sys.stderr)
    sys.exit(1)


class Session:
    """A byte stream over the vendor endpoints, split into lines. The device streams a response as
    fast as the USB FIFO drains, so a line can straddle two 64-byte packets -- read lines, not packets."""

    def __init__(self, ep_out, ep_in):
        self.ep_out = ep_out
        self.ep_in = ep_in
        self.buf = b""

    def read_line(self, what, timeout_ms=TIMEOUT_MS):
        while b"\n" not in self.buf:
            try:
                self.buf += bytes(self.ep_in.read(64, timeout=timeout_ms))
            except usb.core.USBError as exc:
                print(f"USB read timed out/failed waiting for a response to {what!r}: {exc}", file=sys.stderr)
                sys.exit(1)
        line, self.buf = self.buf.split(b"\n", 1)
        return line.decode("ascii", errors="replace").strip("\r")

    def drain(self):
        """Discards whatever an earlier, interrupted run left unread in the device's reply buffer. Found the
        hard way: a SCHEMA piped through `grep` right after a reboot left ~2 KB queued, the next command read
        that stale text as its own reply, and the one after that timed out on write (the device won't take
        a new command while its reply buffer is full)."""
        while True:
            try:
                self.ep_in.read(64, timeout=50)
            except usb.core.USBError:
                return

    def command(self, line, multi_line=False, timeout_ms=TIMEOUT_MS):
        """Sends one command. multi_line: LIST/SCHEMA/INFO/SCALES/SCALE GET/CONTENT LIST send lines then a
        final OK; everything else is answered by exactly one line (a value, OK, or ERR ...). timeout_ms:
        the longest wait for a line (SYNTH BENCH answers after ~3 s)."""
        self.drain()
        self.buf = b""
        self.ep_out.write((line + "\n").encode("ascii"), timeout=TIMEOUT_MS)
        lines = []
        while True:
            text = self.read_line(line, timeout_ms)
            if multi_line and text == "OK":
                return lines
            lines.append(text)
            if not multi_line or text.startswith("ERR "):
                return lines


CAPTURE_COLUMNS = "t_ms,x,y,z,depth,smoothed_depth,bend,flags,state,velocity,aftertouch,strike_ms,peak_depth"


def capture(session, pad, seconds, path):
    """Records one pad's raw Hall readings (and what the pitch bend code got) for `seconds`, then
    saves them as CSV for firmware/test/bend_replay.c. Play the pad meanwhile; the device keeps
    about 8 s."""
    for line in session.command(f"CAPTURE START {pad}"):
        if line != "OK":
            sys.exit(f"capture: {line}")
    print(f"Recording pad {pad} for {seconds:g} s: play it now.")
    time.sleep(seconds)
    session.command("CAPTURE STOP")
    status = session.command("CAPTURE STATUS", multi_line=True)
    # Alpha 6.8: live tuning away from the defaults, so the replay uses it too.
    tune = [dict(w.split("=", 1) for w in row.split()) for row in session.command("TUNE", multi_line=True)
            if row.startswith("key=")]
    changed = " ".join(f"{t['key']}={t['value']}" for t in tune if float(t["value"]) != float(t["default"]))
    rows = session.command("CAPTURE READ", multi_line=True)
    session.command("CAPTURE RELEASE")  # its memory back to TILES's reverb and delay
    with open(path, "w") as f:
        # Alpha 6.7: the bend mode and pad's learned path at the start, so a replay starts there too.
        f.writelines("# " + line + "\n" for line in status if line.startswith("bend "))
        if changed:
            f.write(f"# tune {changed}\n")
        f.write(CAPTURE_COLUMNS + "\n")
        f.writelines(row + "\n" for row in rows)
    print(f"{len(rows)} samples saved to {path} ({status[0] if status else ''})")


def bench(session):
    """Runs the DSP stress test on core 1 (docs/architecture/audio-engine.md) and prints
    every kernel's cycles per sample; only a firmware built with -DTILES_DSP_BENCH=ON has it."""
    reply = session.command("BENCH START")
    if reply != ["OK"]:
        sys.exit(f"bench: {' '.join(reply)} (not a TILES_DSP_BENCH build?)")
    deadline = time.time() + 180
    while time.time() < deadline:
        time.sleep(1.0)
        lines = session.command("BENCH", multi_line=True)
        if lines and lines[0] != "running":
            print("\n".join(lines))
            break
    else:
        sys.exit("bench: no result after 180 s")
    # Core 0's loop while core 1 streams the 8 sample slots from flash in real time
    # (loop.* is the last whole second).
    def loop_now():
        info = dict(line.split("=", 1) for line in session.command("INFO", multi_line=True) if "=" in line)
        return f"avg {info.get('loop.avg_us')} us, max {info.get('loop.max_us')} us"
    time.sleep(2.2)
    print(f"core0_loop idle: {loop_now()}")
    for cached, label in ((1, "cached"), (0, "uncached")):
        session.command(f"BENCH SOAK 3500 {cached}")
        time.sleep(2.6)
        print(f"core0_loop streaming {label}: {loop_now()}")
        time.sleep(1.4)


def sample_put(session, slot, path, options):
    """Converts a WAV (tiles_sample.py), then loads it: SAMPLE BEGIN, the
    audio as raw bytes, and the device's verdict once it has checked them."""
    import tiles_sample

    name = None
    if "--name" in options:
        at = options.index("--name")
        if at + 1 >= len(options):
            sys.exit("sample put: --name needs a name")
        name = options[at + 1]
    try:
        channels, frames, data, name, notes = tiles_sample.prepare(
            path, mono="--mono" in options, normalize="--normalize" in options,
            keep_silence="--keep-silence" in options, name=name, long="--long" in options)
    except (OSError, tiles_sample.SampleError) as exc:
        sys.exit(f"sample put: {exc}")
    crc = tiles_sample.crc32(data)
    reply = session.command(f"SAMPLE BEGIN {slot} {channels} {frames} {crc:08x} {name}")
    if not reply or not reply[0].startswith("OK "):
        sys.exit(f"sample put: {' '.join(reply)}" + (" (stop playback first)" if reply == ["ERR playing"] else ""))
    started = time.time()
    for i in range(0, len(data), 4096):
        session.ep_out.write(data[i:i + 4096], timeout=10000)
    verdict = session.read_line("SAMPLE BEGIN")
    if verdict != "OK":
        sys.exit(f"sample put: {verdict}")
    kind = {1: "mono", 2: "stereo"}.get(channels, "long")
    print(f"slot {slot}: {name}, {kind}, {frames / tiles_sample.RATE:.3f} s, {len(data) // 1024} KB "
          f"in {time.time() - started:.1f} s ({'; '.join(notes)})")


# A track's sequencer lane channel (firmware/src/services/midi_channels.h): lane N is track N.
LANE_CHANNEL = {1: 15, 2: 14, 3: 13, 4: 12}


def dx7_bank(path):
    """A DX7 32-voice bank (.syx) checked here first: (the 4,104 bytes, the voices' names)."""
    with open(path, "rb") as f:
        data = f.read()
    start = data.find(bytes([0xF0, 0x43]))
    if start < 0 or len(data) - start < 4104 or data[start + 3:start + 6] != bytes([0x09, 0x20, 0x00]):
        sys.exit("synth bank put: not a DX7 32-voice bank (4,104-byte sysex: F0 43 0n 09 20 00 ...)")
    data = data[start:start + 4104]
    if data[-1] != 0xF7 or (128 - sum(data[6:4102]) % 128) % 128 != data[4102]:
        sys.exit("synth bank put: its checksum doesn't match (a damaged file?)")
    names = [data[6 + n * 128 + 118:6 + n * 128 + 128].decode("ascii", "replace").rstrip() for n in range(32)]
    return data, names


def preset(session, args):
    """The 144 preset slots (firmware/src/audio/README.md, "Preset record"): list | get <slot> [file]
    | put <slot> <file> | clear <slot>. Slots 1-144; a record is 508 bytes."""
    import zlib
    verb = args[0].lower() if args else ""
    if verb == "list" and len(args) == 1:
        for line in session.command("PRESET LIST", multi_line=True):
            print(line)
    elif verb == "get" and len(args) in (2, 3):
        lines = session.command(f"PRESET GET {args[1]}", multi_line=True)
        if not lines or not lines[0].startswith("bytes="):
            sys.exit(f"preset get: {' '.join(lines)}")
        data = bytes.fromhex("".join(lines[1:]))
        if len(data) != int(lines[0].split("=")[1]):
            sys.exit("preset get: the record came back short")
        if len(args) == 3:
            with open(args[2], "wb") as f:
                f.write(data)
            print(f"slot {args[1]}: {data[4:14].rstrip(bytes(1)).decode('ascii', 'replace')} -> {args[2]}")
        else:
            print(data.hex())
    elif verb == "put" and len(args) == 3:
        with open(args[2], "rb") as f:
            data = f.read()
        if len(data) != 508 or data[:2] != b"TP":
            sys.exit("preset put: not a 508-byte preset record")
        reply = session.command(f"PRESET PUT {args[1]} {zlib.crc32(data) & 0xFFFFFFFF:08x}")
        if not reply or not reply[0].startswith("OK "):
            sys.exit(f"preset put: {' '.join(reply)}" + (" (stop playback first)" if reply == ["ERR playing"] else ""))
        session.ep_out.write(data, timeout=5000)
        verdict = session.read_line("PRESET PUT")
        if verdict != "OK":
            sys.exit(f"preset put: {verdict}")
        print(f"slot {args[1]}: {data[4:14].rstrip(bytes(1)).decode('ascii', 'replace')}")
    elif verb == "clear" and len(args) == 2:
        print(session.command(f"PRESET CLEAR {args[1]}")[0])
    else:
        sys.exit(preset.__doc__)


def synth(session, args):
    if len(args) == 1 and args[0].lower() in ("list", "bench"):
        # The bench times every slot, building their wavetables: seconds.
        for line in session.command("SYNTH " + args[0].upper(), multi_line=True, timeout_ms=20000):
            print(line)
    elif len(args) == 1 and args[0].lower() == "bank":
        for line in session.command("SYNTH BANK", multi_line=True):
            print(line)
    elif len(args) == 3 and args[0].lower() == "bank" and args[1].lower() == "put":
        import zlib
        data, names = dx7_bank(args[2])
        reply = session.command(f"SYNTH BANK PUT {zlib.crc32(data) & 0xFFFFFFFF:08x}")
        if not reply or not reply[0].startswith("OK "):
            sys.exit(f"synth bank put: {' '.join(reply)}" + (" (stop playback first)" if reply == ["ERR playing"] else ""))
        session.ep_out.write(data, timeout=10000)
        verdict = session.read_line("SYNTH BANK PUT")
        if verdict != "OK":
            sys.exit(f"synth bank put: {verdict}")
        print("bank loaded: " + ", ".join(f"{n + 1} {name}" for n, name in enumerate(names)))
    elif len(args) == 3 and args[0].lower() == "voice":
        print(session.command(f"SYNTH VOICE {args[1]} {args[2]}")[0])
    elif len(args) == 3 and args[0].lower() == "patch":
        print(session.command(f"SYNTH PATCH {args[1]} {args[2]}")[0])
    elif len(args) >= 3 and args[0].lower() == "play":
        channel = LANE_CHANNEL.get(int(args[1]))
        if channel is None:
            sys.exit("synth play: track 1-4")
        notes = [int(n) for n in args[2].split(",")]
        velocity = int(args[3]) if len(args) > 3 else 100
        seconds = float(args[4]) if len(args) > 4 else 1.0
        pressure = int(args[5]) if len(args) > 5 else 0
        for n in notes:
            session.command(f"SYNTH MIDI {0x90 | channel:02X} {n} {velocity}")
        if pressure:
            session.command(f"SYNTH MIDI {0xD0 | channel:02X} {pressure} 0")
        time.sleep(seconds)
        for n in notes:
            session.command(f"SYNTH MIDI {0x80 | channel:02X} {n} 0")
        if pressure:
            session.command(f"SYNTH MIDI {0xD0 | channel:02X} 0 0")
        print("OK")
    elif len(args) == 1 and args[0].lower() == "fx":
        for line in session.command("SYNTH FX", multi_line=True):
            print(line)
    elif len(args) == 4 and args[0].lower() == "fx":
        print(session.command(f"SYNTH FX {args[1].upper()} {args[2].lower()} {args[3]}")[0])
    elif len(args) in (3, 4) and args[0].lower() == "midi":
        print(session.command("SYNTH MIDI " + " ".join(args[1:]))[0])
    elif len(args) == 1 and args[0].lower() == "wavetable":
        for line in session.command("SYNTH WAVETABLE", multi_line=True):
            print(line)
    elif len(args) == 3 and args[0].lower() == "wavetable":
        print(session.command(f"SYNTH WAVETABLE {args[1]} {args[2]}")[0])
    else:
        sys.exit("synth: list | bench | fx [<1-4|bus> <name> <value>] | patch <track> <name> | wavetable [<track> <bank>] | play <track> <notes,...> [velocity] [seconds] [pressure] | midi <status hex> <d1> [d2]")


def sample(session, args):
    verb = args[0].lower() if args else ""
    if verb == "list" and len(args) == 1:
        for line in session.command("SAMPLE LIST", multi_line=True):
            parts = line.split()
            if len(parts) == 4:
                print(f"{parts[0]}  {parts[1]:<24}{parts[2]:<8}{int(parts[3]) / 48000:.3f} s")
            else:
                print("  ".join(parts))
    elif verb == "put" and len(args) >= 3:
        sample_put(session, args[1], args[2], args[3:])
    elif verb == "play" and len(args) in (2, 3):
        print(" ".join(session.command(" ".join(["SAMPLE PLAY"] + args[1:]))))
    elif verb == "delete" and len(args) == 2:
        print(" ".join(session.command(f"SAMPLE DELETE {args[1]}")))
    else:
        print(__doc__)
        sys.exit(1)


def wavetable(session, args):
    """WAVETABLE LIST | PUT | DELETE (firmware/src/audio/wt_store.h): slot n plays as bank 15 + n."""
    import tiles_sample
    import tiles_wavetable

    verb = args[0].lower() if args else ""
    if verb == "list" and len(args) == 1:
        for line in session.command("WAVETABLE LIST", multi_line=True):
            parts = line.split()
            bank = f"bank {15 + int(parts[0])}" if parts and parts[0].isdigit() else ""
            print(f"{parts[0]}  {' '.join(parts[1:]):<24}{bank}")
    elif verb == "put" and len(args) >= 3:
        options = args[3:]

        def option(flag):
            if flag not in options:
                return None
            at = options.index(flag)
            if at + 1 >= len(options):
                sys.exit(f"wavetable put: {flag} needs a value")
            return options[at + 1]

        cycle = option("--cycle")
        try:
            data, name, notes = tiles_wavetable.prepare(args[2], cycle=int(cycle) if cycle else None,
                                                        name=option("--name"))
        except (OSError, ValueError, tiles_sample.SampleError) as exc:
            sys.exit(f"wavetable put: {exc}")
        reply = session.command(f"WAVETABLE PUT {args[1]} {tiles_sample.crc32(data):08x} {name}")
        if not reply or not reply[0].startswith("OK "):
            sys.exit(f"wavetable put: {' '.join(reply)}" + (" (stop playback first)" if reply == ["ERR playing"] else ""))
        for i in range(0, len(data), 4096):
            session.ep_out.write(data[i:i + 4096], timeout=10000)
        verdict = session.read_line("WAVETABLE PUT")
        if verdict != "OK":
            sys.exit(f"wavetable put: {verdict}")
        print(f"slot {args[1]} (bank {15 + int(args[1])}): {name} ({'; '.join(notes)})")
    elif verb == "delete" and len(args) == 2:
        print(" ".join(session.command(f"WAVETABLE DELETE {args[1]}")))
    elif verb == "banks" and len(args) == 1:
        for line in session.command("WAVETABLE BANKS", multi_line=True):
            print(line)
    elif verb == "get" and len(args) in (2, 3):
        lines = session.command(f"WAVETABLE GET {args[1]}", multi_line=True)
        if not lines or not lines[0].startswith("bytes="):
            sys.exit(f"wavetable get: {' '.join(lines)}")
        data = bytes.fromhex("".join(lines[1:]))
        if len(data) != int(lines[0][6:]):
            sys.exit(f"wavetable get: {len(data)} bytes, expected {lines[0][6:]}")
        if len(args) == 3:
            with open(args[2], "wb") as f:
                f.write(data)
        print(f"slot {args[1]}: {len(data)} bytes, crc32 {tiles_sample.crc32(data):08x}")
    else:
        print(__doc__)
        sys.exit(1)


def mode(session, want):
    """Shows or switches controller/standalone mode (firmware services/device_mode.h).
    A switch restarts TILES, which comes back in the other mode."""
    info = dict(line.split("=", 1) for line in session.command("INFO", multi_line=True) if "=" in line)
    now = info.get("device.mode", "controller")
    if want is None or want == now:
        print(f"{now} mode")
        return
    reply = session.command(f"SET device.mode {want}")
    if reply != ["OK"]:
        sys.exit(f"mode: {' '.join(reply)}")
    print(f"switching to {want} mode: TILES restarts (give it a few seconds)")


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)

    session = Session(*find_vendor_endpoints())
    command = sys.argv[1].lower()
    argc = len(sys.argv)

    if command in ("list", "schema", "info") and argc == 2:
        request, multi = command.upper(), True
    elif command == "save" and argc == 2:
        request, multi = "SAVE", False
    elif command == "fault" and argc == 3 and sys.argv[2].lower() == "clear":
        request, multi = "FAULT CLEAR", False
    elif command == "flash" and argc in (3, 4) and sys.argv[2].lower() == "crc":
        # The device reads its program back uncached; given the build's .bin, a mismatch is a flash read error.
        reply = session.command("FLASH CRC")[0]
        print(reply)
        if argc == 4:
            import zlib
            with open(sys.argv[3], "rb") as f:
                data = f.read()
            fields = dict(kv.split("=", 1) for kv in reply.split() if "=" in kv)
            n = int(fields.get("bytes", "0"))
            want = zlib.crc32(data[:n]) & 0xFFFFFFFF
            same = fields.get("crc") == f"{want:08x}" and n <= len(data)
            print(f"build: crc={want:08x} bytes={len(data)} -> {'MATCH' if same else 'MISMATCH'}")
            sys.exit(0 if same else 1)
        sys.exit(0)
    elif command == "get" and argc == 3:
        request, multi = f"GET {sys.argv[2]}", False
    elif command == "set" and argc == 4:
        request, multi = f"SET {sys.argv[2]} {sys.argv[3]}", False
    elif command == "reset" and argc == 3:
        request, multi = f"RESET {sys.argv[2]}", False
    elif command == "reboot" and argc == 3 and sys.argv[2].lower() in ("bootsel", "app"):
        request, multi = f"REBOOT {sys.argv[2].upper()}", False
    elif command == "test" and argc >= 3:
        # Bench tests: test leds 37 | test motors 4 [duty%] | test mode drums | test off. The mode
        # name stays lowercase (the device matches it as written).
        request, multi = " ".join(["TEST", sys.argv[2].upper()] + sys.argv[3:]), sys.argv[2].lower() == "motors"
    elif command == "touch" and argc == 2:
        request, multi = "TOUCH", True
    elif command == "haptics" and argc in (2, 3):
        request = "HAPTICS RESET" if argc == 3 and sys.argv[2].lower() == "reset" else "HAPTICS"
        multi = request == "HAPTICS"
    elif command == "scales" and argc == 2:
        request, multi = "SCALES", True
    elif command == "scale" and argc >= 4 and sys.argv[2].lower() in ("get", "put", "delete"):
        # Names, packs and items keep their case; only the verb is upper-cased.
        request = f"SCALE {sys.argv[2].upper()} " + " ".join(sys.argv[3:])
        multi = sys.argv[2].lower() == "get"
    elif command == "content" and argc == 3 and sys.argv[2].lower() in ("list", "clear"):
        request, multi = f"CONTENT {sys.argv[2].upper()}", sys.argv[2].lower() == "list"
    elif command == "menu" and argc in (3, 5) and sys.argv[2].lower() in ("modes", "sounds", "drums"):
        # Mode names stay lowercase; only the verb is upper-cased.
        request = f"MENU {sys.argv[2].upper()} " + " ".join(sys.argv[3:])
        multi = argc == 3
    elif command == "menu" and argc == 4 and sys.argv[2].lower() == "reset":
        request, multi = f"MENU RESET {sys.argv[3].upper()}", False
    elif command == "tune" and argc == 2:
        request, multi = "TUNE", True
    elif command == "tune" and argc == 5 and sys.argv[2].lower() == "set":
        request, multi = f"TUNE SET {sys.argv[3]} {sys.argv[4]}", False
    elif command == "tune" and argc in (3, 4) and sys.argv[2].lower() == "reset":
        request, multi = " ".join(["TUNE RESET"] + sys.argv[3:]), False
    elif command == "bench" and argc == 2:
        bench(session)
        return
    elif command == "mode" and argc in (2, 3):
        want = sys.argv[2].lower() if argc == 3 else None
        if want not in (None, "standalone", "controller"):
            sys.exit("mode: standalone or controller")
        mode(session, want)
        return
    elif command == "sample":
        sample(session, sys.argv[2:])
        return
    elif command == "wavetable":
        wavetable(session, sys.argv[2:])
        return
    elif command == "preset":
        preset(session, sys.argv[2:])
        return
    elif command == "synth":
        synth(session, sys.argv[2:])
        return
    elif command == "capture" and argc == 5:
        capture(session, int(sys.argv[2]), float(sys.argv[3]), sys.argv[4])
        return
    else:
        print(__doc__)
        sys.exit(1)

    if request == "REBOOT BOOTSEL":
        # The device does its best to reply OK, but reset_usb_boot() can make it
        # vanish from USB before that reply arrives -- a read timeout/USB error
        # here means it worked, not that it failed. See shared/protocol/README.md's
        # own "REBOOT" section.
        try:
            for line in session.command(request, multi_line=multi):
                print(line)
        except SystemExit:
            print("(no reply -- the device likely rebooted into BOOTSEL before it could send one, which is expected)")
        return

    for line in session.command(request, multi_line=multi):
        print(line)


if __name__ == "__main__":
    main()
