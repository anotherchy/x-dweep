#!/usr/bin/env bash
# Wraps build/main/dweep in build/Dweep Gold.app, so the game starts from
# Finder or `open` as a normal, focused Mac app. The bundle runs the
# build's executable in place (its libraries are in the build tree).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
APP="$ROOT/build/Dweep Gold.app"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleName</key><string>Dweep Gold</string>
  <key>CFBundleIdentifier</key><string>local.xdweep.dweep</string>
  <key>CFBundleExecutable</key><string>dweep</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>0.1</string>
  <key>NSHighResolutionCapable</key><true/>
</dict></plist>
PLIST
cat > "$APP/Contents/MacOS/dweep" <<SH
#!/bin/sh
exec "$ROOT/build/main/dweep" "\$@"
SH
chmod +x "$APP/Contents/MacOS/dweep"
echo "built $APP"
