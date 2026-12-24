#!/bin/sh
# Builds and flashes the firmware through the DevKit's COM port. Wi-Fi settings on the board are kept.
# Extra arguments go to `pio run`, e.g. --upload-port /dev/ttyACM0, or -t monitor to open the console after.
set -e
cd "$(dirname "$0")/.."
PATH="$PATH:$HOME/.platformio/penv/bin"  # where PlatformIO's installer puts pio, often not on PATH
command -v pio >/dev/null || { echo "PlatformIO not found: https://platformio.org/install/cli" >&2; exit 1; }
exec pio run -t upload "$@"
