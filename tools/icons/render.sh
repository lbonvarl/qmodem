#!/bin/bash
# Renders the app icon from its SVG sources in data/icons:
#   qmodem.svg        freedesktop tile, 48 px and up, and the scalable icon
#   qmodem-small.svg  16 to 32 px: a bolder q, three bars, little margin
#   qmodem-macos.svg  macOS grid (824 px tile on 1024) for qmodem.app
# into data/icons/hicolor/<n>x<n>/apps/qmodem.png and, on macOS,
# packaging/macos/qmodem.icns. Needs rsvg-convert (librsvg); iconutil for the .icns.
#   tools/icons/render.sh
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
SRC=$ROOT/data/icons
render() { rsvg-convert -w "$2" -h "$2" "$SRC/$1" -o "$3"; }

for n in 16 22 24 32 48 64 128 256 512; do
    dir=$SRC/hicolor/${n}x${n}/apps
    mkdir -p "$dir"
    if [ "$n" -le 32 ]; then render qmodem-small.svg "$n" "$dir/qmodem.png"
    else render qmodem.svg "$n" "$dir/qmodem.png"; fi
done

if command -v iconutil >/dev/null; then
    set=$(mktemp -d)/qmodem.iconset
    mkdir -p "$set"
    render qmodem-small.svg 16 "$set/icon_16x16.png"
    render qmodem-small.svg 32 "$set/icon_16x16@2x.png"
    render qmodem-small.svg 32 "$set/icon_32x32.png"
    for n in 128 256 512; do
        render qmodem-macos.svg "$n" "$set/icon_${n}x${n}.png"
        render qmodem-macos.svg $((n * 2)) "$set/icon_${n}x${n}@2x.png"
    done
    render qmodem-macos.svg 64 "$set/icon_32x32@2x.png"
    iconutil -c icns "$set" -o "$ROOT/packaging/macos/qmodem.icns"
    rm -rf "$(dirname "$set")"
else
    echo "iconutil not found (macOS only): packaging/macos/qmodem.icns not updated" >&2
fi
