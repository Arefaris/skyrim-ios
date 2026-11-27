#!/bin/bash
# Drive the Catalyst build from an input script and collect what it produced.
#   scripts/capture.sh tour [addr,addr,...]
# Frames and memory dumps land in build/capture/<name>/; the probe watches the given guest
# addresses and logs every change to ~/Documents/fnv.log.
set -u
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NAME="${1:?usage: capture.sh <script-name> [probe-addresses]}"
SCRIPT="$ROOT/scripts/capture/$NAME.script"
[ -f "$SCRIPT" ] || { echo "нет сценария: $SCRIPT" >&2; exit 1; }
export FNV_INPUT_SCRIPT="$SCRIPT"
export FNV_DUMP_DIR="$ROOT/build/capture/$NAME"
export FNV_NOVSYNC=1
[ $# -ge 2 ] && export FNV_MENU_PROBE="$2"
# Keep the previous run rather than deleting it: a capture is often the only copy of a state
# that took several minutes to reach, and someone comparing two runs should not have to think
# about whether starting the second destroys the first.
if [ -d "$FNV_DUMP_DIR" ] && [ -n "$(ls -A "$FNV_DUMP_DIR" 2>/dev/null)" ]; then
    rm -rf "$FNV_DUMP_DIR.prev"
    mv "$FNV_DUMP_DIR" "$FNV_DUMP_DIR.prev"
    echo "предыдущий прогон сохранён в $(basename "$FNV_DUMP_DIR").prev"
fi
mkdir -p "$FNV_DUMP_DIR"
echo "старт $(date '+%H:%M:%S')"
timeout "${TIMEOUT:-420}" "$ROOT/scripts/run-mac.sh" >/dev/null 2>&1
echo "exit=$? $(date '+%H:%M:%S')  снимков: $(ls "$FNV_DUMP_DIR"/mem_*.bin 2>/dev/null | wc -l | tr -d ' ')"
# downscaled copies, so a frame can be looked at without opening a 9 MB png
for f in "$FNV_DUMP_DIR"/frame_*.png; do
    case "$f" in *_s.png) continue;; esac
    [ -f "$f" ] || continue
    /opt/homebrew/bin/ffmpeg -y -loglevel error -i "$f" -vf scale=420:-1 "${f%.png}_s.png" 2>/dev/null
done
