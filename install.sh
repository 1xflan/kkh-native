#!/bin/bash
# Installs the game on a Mac using the bundled game data. Run it again to update.
set -euo pipefail
cd "$(dirname "$0")"
stop() { echo; echo "$1" >&2; exit 1; }
[ "$(uname)" = Darwin ] || stop "This is the Mac installer. On Windows, run install.cmd."
[ "$(uname -m)" = arm64 ] || [ "$(sysctl -n hw.optional.arm64 2>/dev/null)" = 1 ] || stop "This needs a Mac with an Apple chip (M1 or newer)."
[ "$(sw_vers -productVersion | cut -d. -f1)" -ge 12 ] || stop "This needs macOS 12 or newer."
if [ ! -f prebuilt/mac/kkh-native ] && ! xcode-select -p >/dev/null 2>&1; then
  xcode-select --install 2>/dev/null || true
  stop "Apple's command line tools are needed first. Choose Install in the window that opened, then run this again."
fi
NAME="KKH Native"; SAVES="${KKH_SAVES:-$HOME/Library/Application Support/KKHNative}"; TO="${KKH_APPS:-/Applications}"
[ -w "$TO" ] || { TO="$HOME/Applications"; mkdir -p "$TO"; }
if pgrep -f "^$TO/$NAME.app/Contents/MacOS/" >/dev/null; then stop "The game is running. Close it, then run this again."; fi

if [ -f prebuilt/mac/kkh-native ]; then ./package_mac.sh ready; else ./package_mac.sh; fi

# The old app goes only once the new one is in place
NEW="$TO/.$NAME.new.app"; rm -rf "$NEW"
mv "build/mac/$NAME.app" "$NEW"; rm -rf "$TO/$NAME.app"; mv "$NEW" "$TO/$NAME.app"

# Saves put in saves/ go to the folder the game looks in when it starts. They are taken once, or a later install would undo newer progress.
shopt -s nullglob; GIVEN=(); for f in saves/*; do case "$f" in saves/README.md|saves/done) ;; *) GIVEN+=("$f");; esac; done
if [ ${#GIVEN[@]} -gt 0 ]; then
  mkdir -p "$SAVES/Import" saves/done; for f in "${GIVEN[@]}"; do cp -R "$f" "$SAVES/Import/"; rm -rf "saves/done/$(basename "$f")"; mv "$f" saves/done/; done
  echo "Your save will be brought in when the game starts."
fi
echo; echo "Installed: $TO/$NAME.app"
[ -n "${KKH_NO_OPEN:-}" ] || open "$TO/$NAME.app"
