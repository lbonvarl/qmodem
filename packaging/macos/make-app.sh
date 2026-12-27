#!/bin/bash
# Assemble a self-contained, ad-hoc signed qmodem.app (the GUI, qmodemctl and
# qmodem-sim) from a macOS build, then zip it.
#   packaging/macos/make-app.sh <build-dir> <out-dir>
# Needs Qt's macdeployqt and qmake, and python3, on PATH. Prints the zip's path.
set -euo pipefail

BUILD=${1:?usage: make-app.sh <build-dir> <out-dir>}
OUT=${2:?usage: make-app.sh <build-dir> <out-dir>}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
VERSION=$("$BUILD/src/cli/qmodemctl" --version | awk '{ print $NF }')
MINIMUM=$(sed -n 's/^CMAKE_OSX_DEPLOYMENT_TARGET:[A-Z]*=//p' "$BUILD/CMakeCache.txt")
if [[ -z "$MINIMUM" ]]; then
    MINIMUM=$(xcrun vtool -show-build "$BUILD/src/app/qmodem" | awk '/^[[:space:]]*minos / && !found++ { print $2 }')
    if [[ -z "$MINIMUM" ]]; then
        echo "Cannot determine the executable's minimum macOS version" >&2
        exit 1
    fi
fi
APP=$OUT/qmodem.app

mkdir -p "$OUT"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$BUILD/src/app/qmodem" "$BUILD/src/cli/qmodemctl" "$BUILD/tools/sim/qmodem-sim" "$APP/Contents/MacOS/"
sed -e "s/@VERSION@/$VERSION/g" -e "s/@MINIMUM_SYSTEM_VERSION@/$MINIMUM/g" \
  "$ROOT/packaging/macos/Info.plist.in" >"$APP/Contents/Info.plist"
cp "$ROOT/LICENSE" "$ROOT/data/fonts/FontAwesome-OFL.txt" "$ROOT/packaging/macos/qmodem.icns" "$APP/Contents/Resources/"

# Frameworks, plugins and the QML modules the pages import; the Qmodem module
# itself is compiled into the executable.
macdeployqt "$APP" -qmldir="$ROOT/src/app/qml" -always-overwrite \
  -executable="$APP/Contents/MacOS/qmodemctl" -executable="$APP/Contents/MacOS/qmodem-sim"

# The offscreen platform renders --screenshot without a display (smoke tests,
# tools/screenshots.sh). It finds the bundle's frameworks through its rpath.
PLUGINS=$(qmake -query QT_INSTALL_PLUGINS)
mkdir -p "$APP/Contents/PlugIns/platforms"
cp "$PLUGINS/platforms/libqoffscreen.dylib" "$APP/Contents/PlugIns/platforms/"
install_name_tool -add_rpath @loader_path/../../Frameworks "$APP/Contents/PlugIns/platforms/libqoffscreen.dylib"

# macdeployqt brings every Qt Quick Controls style and what they pull in (Dialogs,
# QtWidgets, SQL drivers…): keep what the Basic style and the pages use. This
# takes a third off the bundle and the zip.
python3 "$ROOT/packaging/macos/prune-bundle.py" "$APP" "$ROOT/src/app/qml"

# Ad hoc: Apple silicon runs only signed code, and editing the binaries above
# invalidated the linker's signatures. Not notarized.
codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"

ZIP=$OUT/qmodem-$VERSION-macos.zip
rm -f "$ZIP"
ditto -c -k --keepParent "$APP" "$ZIP"
echo "$ZIP"
