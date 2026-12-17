#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

if [[ "${GDMUSIC_UNIVERSAL:-0}" == "1" ]]; then
    swift build -c release --product GDmusic --arch arm64 --arch x86_64
    BIN_DIR="$(swift build -c release --show-bin-path --arch arm64 --arch x86_64)"
else
    swift build -c release --product GDmusic
    BIN_DIR="$(swift build -c release --show-bin-path)"
fi

APP="$ROOT/dist/GDmusic.app"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"

cp "$BIN_DIR/GDmusic" "$APP/Contents/MacOS/GDmusic"
cp "$ROOT/macOS/Info.plist" "$APP/Contents/Info.plist"
chmod +x "$APP/Contents/MacOS/GDmusic"

ICON_SOURCE="$ROOT/macOS/AppIcon.png"
if [[ -f "$ICON_SOURCE" ]] && command -v sips >/dev/null 2>&1 && command -v iconutil >/dev/null 2>&1; then
    ICONSET="$ROOT/dist/GDmusic.iconset"
    rm -rf "$ICONSET"
    mkdir -p "$ICONSET"
    sips -z 16 16 "$ICON_SOURCE" --out "$ICONSET/icon_16x16.png" >/dev/null
    sips -z 32 32 "$ICON_SOURCE" --out "$ICONSET/icon_16x16@2x.png" >/dev/null
    sips -z 32 32 "$ICON_SOURCE" --out "$ICONSET/icon_32x32.png" >/dev/null
    sips -z 64 64 "$ICON_SOURCE" --out "$ICONSET/icon_32x32@2x.png" >/dev/null
    sips -z 128 128 "$ICON_SOURCE" --out "$ICONSET/icon_128x128.png" >/dev/null
    sips -z 256 256 "$ICON_SOURCE" --out "$ICONSET/icon_128x128@2x.png" >/dev/null
    sips -z 256 256 "$ICON_SOURCE" --out "$ICONSET/icon_256x256.png" >/dev/null
    sips -z 512 512 "$ICON_SOURCE" --out "$ICONSET/icon_256x256@2x.png" >/dev/null
    sips -z 512 512 "$ICON_SOURCE" --out "$ICONSET/icon_512x512.png" >/dev/null
    sips -z 1024 1024 "$ICON_SOURCE" --out "$ICONSET/icon_512x512@2x.png" >/dev/null
    iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/GDmusic.icns"
    rm -rf "$ICONSET"
fi

if [[ -f "$ROOT/LICENSE" ]]; then
    cp "$ROOT/LICENSE" "$APP/Contents/Resources/LICENSE.txt"
fi

if command -v codesign >/dev/null 2>&1; then
    codesign --force --deep --sign - "$APP"
fi

echo "Built app bundle: $APP"
echo "Run with: open \"$APP\""