#!/usr/bin/env bash
# Flashes SENTIA TILES firmware onto a board that is RUNNING the app -- no
# BOOTSEL button. Host-side (Mac/Linux), needs `picotool` (brew install picotool).
#
#   tools/flash.sh                          # the default build output, the only board connected
#   tools/flash.sh path/to/firmware.uf2
#   TILES_SERIAL=F1A60E66E44C9D4B tools/flash.sh   # pick one board when several are connected
#
# Why the --vid/--pid: `picotool load -f` only recognizes a running board by
# itself when it uses one of Raspberry Pi's own stock USB product IDs. TILES
# doesn't (firmware/src/midi/product_identity.h), and with no ID given picotool
# reports "No accessible RP-series devices in BOOTSEL mode were found" -- the
# long-standing "-f never finds board 2" problem. Given the ID, it finds the
# board through its standard reset interface, reboots it into BOOTSEL, follows
# it by USB serial number (the chip ID), flashes, verifies, and reboots it
# back into the app.
#
# Tries the current ID first, then the one firmware used before 2026-09-29,
# so an older board can still be updated. A board already sitting in BOOTSEL
# (button, or a crash into the ROM bootloader) is flashed as is.
set -euo pipefail

UF2="${1:-$(dirname "$0")/../firmware/build/src/sentia_tiles_firmware.uf2}"
[ -f "$UF2" ] || { echo "no such file: $UF2 (build first -- see firmware/AGENTS.md)" >&2; exit 1; }

SER_ARGS=()
[ -n "${TILES_SERIAL:-}" ] && SER_ARGS=(--ser "$TILES_SERIAL")

# macOS: the bootloader's disk (firmware before 2026-12-23, or BOOTSEL held)
# is unmounted as it appears, or the restart brings "Disk Not Ejected Properly".
unmount_boot_disk() {
    while sleep 0.3; do
        mount | sed -n 's|^\(/dev/disk[0-9s]*\) on /Volumes/RP2350.*|\1|p' | while read -r dev; do
            diskutil unmount "$dev" >/dev/null 2>&1 || true
        done
    done
}
if [ "$(uname)" = Darwin ]; then
    unmount_boot_disk &
    BOOT_DISK_PID=$!
    trap 'kill "$BOOT_DISK_PID" 2>/dev/null || true' EXIT
fi

# Must match firmware/src/midi/product_identity.h (current first, then legacy).
IDS=("0x1209 0x0001" "0x2e8a 0x100a")

if picotool info ${SER_ARGS[@]+"${SER_ARGS[@]}"} >/dev/null 2>&1; then
    echo "Board already in BOOTSEL -- flashing it."
    picotool load ${SER_ARGS[@]+"${SER_ARGS[@]}"} -x -v --ignore-partitions "$UF2"
    exit
fi

# Several running boards: picotool -f can only reboot a lone one (its --ser
# filters boards already in BOOTSEL, not running ones), so the chosen board
# is sent to BOOTSEL over its settings shell (tiles_control.py, needs the
# pyusb venv from tools/README.md; TILES_PYTHON overrides its path).
if [ -n "${TILES_SERIAL:-}" ]; then
    PY="${TILES_PYTHON:-$HOME/.venvs/tiles-tools/bin/python}"
    if [ -x "$PY" ] && "$PY" "$(dirname "$0")/tiles_control.py" reboot bootsel >/dev/null 2>&1; then
        echo "Sent board $TILES_SERIAL to BOOTSEL -- flashing it."
        # Up to 60 s: a hub can take over 10 s, and a Mac may first ask to
        # allow the accessory (once per board).
        for i in $(seq 1 120); do
            picotool info --ser "$TILES_SERIAL" >/dev/null 2>&1 && break
            [ "$i" = 8 ] && echo "Waiting for it. If the Mac asks to allow an accessory, click Allow."
            sleep 0.5
        done
        picotool load --ser "$TILES_SERIAL" -x -v --ignore-partitions "$UF2"
        exit
    fi
    # Not running (or not plugged in): never fall through to picotool -f,
    # which would send whichever other TILES is running to BOOTSEL. Only
    # wait for this one to arrive in BOOTSEL by hand.
    for _ in $(seq 1 20); do
        if picotool info --ser "$TILES_SERIAL" >/dev/null 2>&1; then
            echo "Board $TILES_SERIAL is in BOOTSEL -- flashing it."
            picotool load --ser "$TILES_SERIAL" -x -v --ignore-partitions "$UF2"
            exit
        fi
        sleep 0.5
    done
    echo "Board $TILES_SERIAL not found running or in BOOTSEL. Is it plugged in? (Other boards were left alone.)" >&2
    exit 1
fi

for id in "${IDS[@]}"; do
    read -r vid pid <<<"$id"
    echo "Trying a running board with USB ID $vid:$pid ..."
    if picotool load -f --vid "$vid" --pid "$pid" ${SER_ARGS[@]+"${SER_ARGS[@]}"} -x -v --ignore-partitions "$UF2"; then
        exit 0
    fi
done

# picotool -f stops waiting after ~9 s; a board behind a hub can reach
# BOOTSEL later than that.
echo "Waiting for it. If the Mac asks to allow an accessory, click Allow."
for _ in $(seq 1 100); do
    if picotool info ${SER_ARGS[@]+"${SER_ARGS[@]}"} >/dev/null 2>&1; then
        echo "Board reached BOOTSEL late -- flashing it."
        picotool load ${SER_ARGS[@]+"${SER_ARGS[@]}"} -x -v --ignore-partitions "$UF2"
        exit
    fi
    sleep 0.5
done

echo "No running TILES board found. Is it plugged in (and not frozen)? As a last resort, hold BOOTSEL while plugging in and run this again." >&2
exit 1
