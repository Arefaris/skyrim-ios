#!/bin/bash
# Unsigned IPA for the iPad. Same sources as the Catalyst build; the root is found from this
# script, so the tree can be moved or cloned anywhere.
set -u
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export DEVELOPER_DIR="${DEVELOPER_DIR:-$HOME/Documents/Xcode-beta.app/Contents/Developer}"
[ -x /opt/homebrew/bin/brew ] && eval "$(/opt/homebrew/bin/brew shellenv)"

GEN="${SKYRIM_GENERATED:-$HOME/Library/Caches/skyrim-macos/translate-d97eb0cc0cee/generated}"
EXE="${SKYRIM_EXE:-$HOME/Applications/Skyrim.app/Contents/Resources/GameData/TESV.exe}"
DEPS="${SKYRIM_DEPS:-$ROOT/deps}"
CACHE="${SKYRIM_OBJCACHE_IOS:-$ROOT/build/objcache-ios}"

for p in "$GEN" "$EXE" "$DEPS/codecs-ios/prefix" "$DEPS/ffmpeg-ios"; do
    [ -e "$p" ] || { echo "отсутствует: $p" >&2; exit 1; }
done

echo "корень: $ROOT"
echo "старт:  $(date '+%H:%M:%S')"
cd "$ROOT" || exit 1
python3 tools/build_ios.py game \
    --generated "$GEN" --exe "$EXE" \
    --codec-prefix "$DEPS/codecs-ios/prefix" --ffmpeg-prefix "$DEPS/ffmpeg-ios" \
    --cache "$CACHE" --jobs "${JOBS:-3}"
rc=$?
echo "exit=$rc  финиш $(date '+%H:%M:%S')"
ls -lh "$ROOT/build/"*.ipa 2>/dev/null
exit $rc
