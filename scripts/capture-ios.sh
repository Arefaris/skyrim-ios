#!/bin/bash
# Drive one scripted run on the attached iPad and bring its log back.
#
#   scripts/capture-ios.sh combat1 build/capture-ios/combat1-base
#   FNV_EXTRA='FNV_PIPELINE_SYNC=1' scripts/capture-ios.sh combat1 build/capture-ios/combat1-sync
#
# The second argument is a directory on this machine; the run's log lands in it as fnv.log.
# FNV_EXTRA holds any further lines for Documents/fnv.env, one per line -- that is how an A/B
# is done without rebuilding, since every diagnostic in this port is an environment variable.
#
# The container UUID is re-derived on every run rather than written down: it changes whenever
# the app is reinstalled, and a stale one does not fail loudly -- the game simply starts with
# no script and the run looks like a scenario that did nothing.
set -eu

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NAME="${1:?usage: capture-ios.sh <script-name> <output-dir>}"
OUT="${2:?usage: capture-ios.sh <script-name> <output-dir>}"
SCRIPT="$ROOT/scripts/capture/$NAME.script"
[ -f "$SCRIPT" ] || { echo "no such script: $SCRIPT" >&2; exit 1; }

UDID="${FNV_UDID:-00008120-001649813AA00032}"
BUNDLE="${FNV_BUNDLE:-dev.fnvshim.game.ZFKMK3658W}"
SLOW_MS="${FNV_SLOW_MS:-100}"
TIMEOUT="${FNV_TIMEOUT:-900}"
export DEVELOPER_DIR="${DEVELOPER_DIR:-$HOME/Documents/Xcode-beta.app/Contents/Developer}"

mkdir -p "$OUT"

echo "== deriving the container path"
CONTAINER="$(timeout 60 idevicedebug -d run "$BUNDLE" 2>&1 </dev/null |
             sed -n 's/^working_directory: //p' | head -1)"
[ -n "$CONTAINER" ] || { echo "could not derive the container path" >&2; exit 1; }
echo "   $CONTAINER"

ENVFILE="$OUT/fnv.env"
{
    echo "# written by scripts/capture-ios.sh for the run '$NAME'"
    echo "FNV_SLOW_FRAME_MS=$SLOW_MS"
    echo "FNV_INPUT_SCRIPT=$CONTAINER/Documents/$NAME.script"
    # The menu counter steps up when the console opens and down when it closes, so the log
    # says exactly which frames were spent typing rather than playing; the world flag says
    # which frame the save finished loading on. Both are one dword read per frame.
    echo "FNV_MENU_PROBE=0x012de6b4,0x01b3e428,0x01b39a72"
    # @CONTAINER@ in FNV_EXTRA becomes the container path this run derived. Without it a caller
    # cannot name a path inside the app at all -- the UUID is only known here, a few lines above
    # -- and anything that writes a file needs one. FNV_DUMP_DIR is the case that forced it: the
    # app chdirs into the game directory, so an unset FNV_DUMP_DIR drops screenshots among the
    # player's game data, which is the one place nothing of ours belongs.
    [ -n "${FNV_EXTRA:-}" ] && printf '%s\n' "${FNV_EXTRA//@CONTAINER@/$CONTAINER}"
} > "$ENVFILE"
echo "== fnv.env"; sed 's/^/   /' "$ENVFILE"

echo "== pushing"
afcclient --container "$BUNDLE" rm "Documents/$NAME.script" >/dev/null 2>&1 || true
afcclient --container "$BUNDLE" put "$SCRIPT" "Documents/$NAME.script" >/dev/null
afcclient --container "$BUNDLE" rm Documents/fnv.env >/dev/null 2>&1 || true
afcclient --container "$BUNDLE" put "$ENVFILE" Documents/fnv.env >/dev/null

# The previous run's log is still on the device and the game only overwrites it once it has
# started. Removing it first is what stops a launch that never happened from being read as a
# run that finished -- the stale log carries its own "script quit" line and matches every test
# below. It cost one wasted run to learn that.
afcclient --container "$BUNDLE" rm Documents/fnv.log >/dev/null 2>&1 || true

# Fetch the device log without ever leaving this machine without a copy.
fetch_log() {
    rm -f "$OUT/fnv.log.part"
    afcclient --container "$BUNDLE" get Documents/fnv.log "$OUT/fnv.log.part" >/dev/null 2>&1 || return 1
    [ -s "$OUT/fnv.log.part" ] || return 1
    mv -f "$OUT/fnv.log.part" "$OUT/fnv.log"
}

echo "== launching at $(date '+%H:%M:%S')"
# A locked screen refuses the launch outright, and the screen locks itself between runs.
launched=
for try in 1 2 3 4 5 6; do
    # `set -e` would take the whole script down on a refused launch, which is the one case
    # this loop exists to survive, so the status is swallowed deliberately.
    reply="$(xcrun devicectl device process launch --device "$UDID" --terminate-existing "$BUNDLE" 2>&1 || true)"
    if printf '%s' "$reply" | grep -q "Launched application"; then launched=yes; break; fi
    if printf '%s' "$reply" | grep -qi "could not be, unlocked"; then
        echo "   attempt $try: the iPad is locked, waiting"
        sleep 15
        continue
    fi
    printf '%s\n' "$reply" | grep -iE "error" | head -3 | sed 's/^/   /'
    sleep 10
done
[ -n "$launched" ] || { echo "!! could not launch: unlock the iPad and keep it awake" >&2; exit 2; }
echo "   launched"

echo "== waiting for the script to reach its quit"
deadline=$(( $(date +%s) + TIMEOUT ))
while [ "$(date +%s)" -lt "$deadline" ]; do
    sleep 20
    # afcclient refuses to overwrite an existing local file, and its "get" reports success
    # anyway -- so without clearing the destination the very first fetch is the only one that
    # ever lands, the loop re-reads that same twenty-second-old snapshot until the deadline,
    # never sees the quit line, and every run costs its whole timeout instead of stopping when
    # it is done. Fetch beside the real file and move it into place only once it has arrived:
    # deleting the destination first would mean a single failed fetch destroys the log of a run
    # that cannot be repeated.
    fetch_log || continue
    # It has to be this run's log, not one left behind: the loader prints the script it opened.
    grep -q "Documents/$NAME.script" "$OUT/fnv.log" || continue
    if grep -q "script quit at frame" "$OUT/fnv.log"; then
        echo "== finished at $(date '+%H:%M:%S')"
        break
    fi
done

fetch_log || true
if ! grep -q "Documents/$NAME.script" "$OUT/fnv.log" 2>/dev/null; then
    echo "   !! this log is not from '$NAME' -- the run did not start" >&2; exit 3
fi
if grep -q "script quit at frame" "$OUT/fnv.log"; then
    grep -E "^\[input\]" "$OUT/fnv.log" | sed 's/^/   /'
else
    echo "   !! the run did not reach its quit inside ${TIMEOUT}s -- the log is partial" >&2
fi
echo "== log in $OUT/fnv.log ($(wc -l < "$OUT/fnv.log" | tr -d ' ') lines)"
