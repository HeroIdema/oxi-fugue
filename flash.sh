#!/bin/sh
# Restart the OXI ONE in update mode over USB MIDI, if it isn't already, and upload the build.
cd "$(dirname "$0")" || exit 1
# A Python with python-rtmidi: $PYTHON, or .venv here, or the one of the USB host test.
PY=${PYTHON:-.venv/bin/python}
[ -n "$PYTHON" ] || [ -x "$PY" ] || PY=../oxi-host-test/.venv/bin/python
TOOLS=../OXI-ONE-MK1-SDK/tools
BIN=build/oxi_fugue.bin
[ -f "$BIN" ] || { echo "no $BIN: build it first"; exit 1; }

in_update_mode() {
    "$PY" -c 'import rtmidi, sys; sys.exit(not any("OXI ONE FW Update" in p for p in rtmidi.MidiOut().get_ports()))'
}

if ! in_update_mode; then
    "$PY" "$TOOLS/oxi_one_debug.py" --port "OXI Fugue" bootloader ||
        { echo "Hold Mute while switching the OXI ONE on, then run this again."; exit 1; }
    n=0
    until in_update_mode; do
        n=$((n + 1))
        [ $n -lt 20 ] || { echo "It did not come back in update mode. Allow the accessory if macOS asks, or hold Mute while switching it on."; exit 1; }
        sleep 0.5
    done
fi
"$PY" "$TOOLS/oxi_one_upload.py" upload "$BIN"
