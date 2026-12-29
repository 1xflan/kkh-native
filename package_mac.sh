#!/bin/bash
# Packages the Mac app with the game data in game/game.kkh. install.sh does all of it.
#   package_mac.sh          with the program compiled here: needs Xcode's command line tools and Rust
#   package_mac.sh ready    with the ready-made program in prebuilt/
#   package_mac.sh prebuilt compiles the program and puts it in prebuilt/, nothing else
set -euo pipefail
cd "$(dirname "$0")"
APP="build/mac/KKH Native.app"; C="$APP/Contents"; BIN=prebuilt/mac/kkh-native
GAME=game/game.kkh
if [ "${1:-}" != prebuilt ]; then
  if [ ! -f "$GAME" ] || [ "$(head -c 4 "$GAME")" != $'PK\x03\x04' ]; then
    echo "The bundled game data is missing or unreadable. Run git lfs pull --include=game/game.kkh and try again." >&2
    exit 1
  fi
fi
if [ "${1:-}" != ready ]; then
  make -C host -j4 all
  mkdir -p build prebuilt/mac; BIN=build/kkh-native; [ "${1:-}" != prebuilt ] || BIN=prebuilt/mac/kkh-native
  rm -f "$BIN"; cp host/build/mac/kkh-native "$BIN"; strip -S -x "$BIN"; codesign --force --sign - "$BIN"
  [ "${1:-}" != prebuilt ] || { ls -la "$BIN"; exit; }
fi
rm -rf "$APP"; mkdir -p "$C/MacOS" "$C/Resources"
cp "$BIN" "$C/MacOS/KKH Native"; chmod 755 "$C/MacOS/KKH Native"
cp icon/kkh.icns "$C/Resources/kkh.icns"
cp -c "$GAME" "$C/Resources/game.kkh" 2>/dev/null || cp "$GAME" "$C/Resources/game.kkh"       # a clone takes no further disk space
cat > "$C/Info.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>KKH Native</string>
<key>CFBundleIdentifier</key><string>local.kkh.native</string>
<key>CFBundleName</key><string>KKH Native</string>
<key>CFBundleIconFile</key><string>kkh</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>13.6.1</string>
<key>CFBundleVersion</key><string>1</string>
<key>LSMinimumSystemVersion</key><string>12.0</string>
<key>LSArchitecturePriority</key><array><string>arm64</string></array>
<key>LSApplicationCategoryType</key><string>public.app-category.games</string>
<key>NSHighResolutionCapable</key><true/>
<key>NSSupportsAutomaticGraphicsSwitching</key><true/>
</dict></plist>
P
codesign --force --sign - "$APP" 2>/dev/null; codesign --verify --strict "$APP"
echo "Built $APP"
