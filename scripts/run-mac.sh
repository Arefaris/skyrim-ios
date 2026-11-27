#!/bin/bash
# Run the Catalyst build. Game data comes from the player's installed Skyrim.app, so nothing
# is copied. stderr goes to ~/Documents/fnv.log, not to this terminal.
set -u
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APP="$ROOT/build-catalyst/FNVGame.app"
export SKYRIM_ROOT="${SKYRIM_ROOT:-$HOME/Applications/Skyrim.app/Contents/Resources/GameData}"
[ -d "$APP" ] || { echo "сборки ещё нет: $APP" >&2; echo "сначала: scripts/build-mac.sh" >&2; exit 1; }
[ -d "$SKYRIM_ROOT" ] || { echo "нет данных игры: $SKYRIM_ROOT" >&2; exit 1; }
echo "SKYRIM_ROOT=$SKYRIM_ROOT"
echo "лог: $HOME/Documents/fnv.log"
exec "$APP/Contents/MacOS/FNVGame" "$@"
