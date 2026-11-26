#!/usr/bin/env bash
# Builds an unsigned IPA (build/Dweep-Gold.ipa) for iPhone and iPad from
# the lifted code in game/generated (scripts/build.sh makes it on this Mac)
# and the game files in game/install, which go into the app. Sign and
# install it with SideStore, AltStore or the like.
#
#   scripts/build.sh && scripts/ios/build_ipa.sh
#
# The iOS libraries are built first when they are not there yet
# (scripts/ios/build_deps.sh). Adapted from MacNativeGames'
# windows_games/ra2/scripts/ios/build_app.sh.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${IOS_BUILD_DIR:-$ROOT/build}"
# IOS_SIM=1: an app for the iOS Simulator (build/ios-sim/dweep.app), to
# test without a device; no IPA.
if [ "${IOS_SIM:-0}" = 1 ]; then
  PLAT=iPhoneSimulator PREFIX="$OUT/ios-sim-deps/prefix" BUILD="$OUT/ios-sim"
else
  PLAT=iPhoneOS PREFIX="$OUT/ios-deps/prefix" BUILD="$OUT/ios"
fi
IOS_MIN="${IOS_MIN:-17.0}"
INSTALL="${GAME_INSTALL:-$ROOT/game/install}"
DEVELOPER_DIR="${DEVELOPER_DIR:-$(xcode-select -p)}"
export DEVELOPER_DIR
SDK="$DEVELOPER_DIR/Platforms/$PLAT.platform/Developer/SDKs/$PLAT.sdk"
TOOLCHAIN="$DEVELOPER_DIR/Toolchains/XcodeDefault.xctoolchain/usr/bin"
[ -d "$SDK" ] && [ -x "$TOOLCHAIN/clang" ] || {
  echo "ERROR: no iOS SDK in $DEVELOPER_DIR: install Xcode with the iOS platform" >&2
  exit 1
}
GENERATED_DIR="$ROOT/game/generated"
[ -f "$GENERATED_DIR/dweep/table.cpp" ] || {
  echo "ERROR: no lifted code in $GENERATED_DIR/dweep: run scripts/build.sh first" >&2
  exit 1
}
[ -f "$INSTALL/Dweep.exe" ] || {
  echo "ERROR: no Dweep.exe in $INSTALL" >&2
  exit 1
}
"$ROOT/scripts/ios/build_deps.sh"   # skips the libraries already built
# pkg-config (ffmpeg) must see only the iOS builds.
export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig"
export PKG_CONFIG_PATH=""
cmake -S "$ROOT" -B "$BUILD" -G Ninja -U '__pkg_config_checked_*' -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$SDK" -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET="$IOS_MIN" \
  -DCMAKE_PREFIX_PATH="$PREFIX" -DCMAKE_FIND_ROOT_PATH="$PREFIX" \
  -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER \
  -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=BOTH \
  -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=BOTH \
  -DCMAKE_C_COMPILER="$TOOLCHAIN/clang" -DCMAKE_CXX_COMPILER="$TOOLCHAIN/clang++" \
  -DRECOMP_STATIC=ON -DRECOMP_HOST_TOOLS=OFF -DRECOMP_UCRT=OFF \
  -DDWEEP_GENERATED="$GENERATED_DIR/dweep" > /dev/null
cmake --build "$BUILD" --target dweep -j "${JOBS:-8}"
APP="$BUILD/dweep.app"

# The game files, read-only in the app (what the game writes goes to the
# app's Documents). The uninstaller and web links are left out.
rm -rf "$APP/Game"
mkdir -p "$APP/Game"
rsync -a --exclude 'unins000.*' --exclude '*.url' --exclude '*.URL' "$INSTALL/" "$APP/Game/"

# The General MIDI sound bank for the music (winmm_mci.cpp): macOS's own,
# copied from this Mac into the app for the player's own use (it is
# Apple's, never committed or distributed). Without it the music plays on
# iOS's plain default synthesizer.
DLS=/System/Library/Components/CoreAudio.component/Contents/Resources/gs_instruments.dls
if [ -f "$DLS" ]; then
  cp "$DLS" "$APP/"
else
  echo "warning: no $DLS: the music will use iOS's default synthesizer" >&2
fi

# The app icon: src/ios/AppIcon.png (1024x1024) if there is one, else
# the game's own icon from Dweep.exe, scaled up (made here from the
# player's file, never committed).
ICON_DIR="$BUILD/icon"
rm -rf "${ICON_DIR:?}"
mkdir -p "$ICON_DIR/Assets.xcassets/AppIcon.appiconset"
ICON_PNG="$ICON_DIR/Assets.xcassets/AppIcon.appiconset/AppIcon.png"
if [ -f "$ROOT/src/ios/AppIcon.png" ]; then
  cp "$ROOT/src/ios/AppIcon.png" "$ICON_PNG"
else
  python3 -I "$ROOT/tools/extract_icon.py" "$INSTALL/Dweep.exe" "$ICON_DIR/dweep.ico"
  sips -s format png "$ICON_DIR/dweep.ico" --out "$ICON_DIR/small.png" > /dev/null
  [ -x "$OUT/upscale_icon" ] || swiftc -O "$ROOT/tools/upscale_icon.swift" -o "$OUT/upscale_icon"
  "$OUT/upscale_icon" "$ICON_DIR/small.png" "$ICON_PNG"
fi
echo '{ "info" : { "author" : "xcode", "version" : 1 } }' > "$ICON_DIR/Assets.xcassets/Contents.json"
cat > "$ICON_DIR/Assets.xcassets/AppIcon.appiconset/Contents.json" <<'JSON'
{
  "images" : [
    { "filename" : "AppIcon.png", "idiom" : "universal", "platform" : "ios", "size" : "1024x1024" }
  ],
  "info" : { "author" : "xcode", "version" : 1 }
}
JSON
xcrun actool --compile "$APP" --platform "$(echo "$PLAT" | tr A-Z a-z)" \
  --minimum-deployment-target "$IOS_MIN" --target-device iphone --target-device ipad \
  --app-icon AppIcon --output-partial-info-plist "$ICON_DIR/partial.plist" \
  --output-format human-readable-text --notices --warnings --errors \
  "$ICON_DIR/Assets.xcassets" > "$ICON_DIR/actool.log"

if [ "$PLAT" = iPhoneSimulator ]; then
  codesign -f -s - "$APP"   # the Simulator runs signed apps only (ad hoc will do)
  echo "built $APP"
  exit 0
fi

# The IPA: Payload/dweep.app, zipped.
STAGE="$BUILD/ipa"
rm -rf "$STAGE"
mkdir -p "$STAGE/Payload"
cp -R "$APP" "$STAGE/Payload/"
IPA="$OUT/Dweep-Gold.ipa"
rm -f "$IPA"
(cd "$STAGE" && zip -qry "$IPA" Payload)
echo "built $IPA"
