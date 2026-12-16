#!/usr/bin/env bash
# Run in the MSYS2 UCRT64 shell with the native qmodem build already complete.
set -euo pipefail

build=$(cd "${1:?usage: make-zip.sh BUILD OUT}" && pwd)
out=${2:?usage: make-zip.sh BUILD OUT}
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$out"
out=$(cd "$out" && pwd)
stage=$(mktemp -d)
trap 'rm -rf -- "$stage"' EXIT
prefix="$stage/qmodem"
cmake --install "$build" --prefix "$(cygpath -m "$prefix")"

bin="$prefix/bin"
version=$("$bin/qmodemctl.exe" --version | awk '{ print $NF }' | tr -d '\r')
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
deploy=$(command -v windeployqt || find /ucrt64 -type f -name windeployqt.exe -print -quit)
if [[ -z "$deploy" ]]; then
    echo "windeployqt is missing from the UCRT64 Qt installation" >&2
    exit 1
fi
"$deploy" --release --no-translations --qmldir "$(cygpath -m "$root/src/app/qml")" \
    "$(cygpath -m "$bin/qmodem.exe")" "$(cygpath -m "$bin/qmodemctl.exe")"

# MSYS2 locates imports under share/qt6 in the SDK. The installed binaries
# must look for the deployed plugins and imports beside the executable.
cat > "$bin/qt.conf" <<'CONF'
[Paths]
Prefix = .
Plugins = .
QmlImports = qml
CONF
rm -rf -- "$bin/qmltooling"

# The attached ToolTip loads QtQuick.Controls at runtime. The scanner sees
# the Basic style imports and can omit the parent module.
qt_imports=$(qtpaths6 --query QT_INSTALL_QML | tr -d '\r')
controls="$(cygpath -u "$qt_imports")/QtQuick/Controls"
mkdir -p "$bin/qml/QtQuick/Controls"
cp "$controls/qmldir" "$controls/qtquickcontrols2plugin.dll" "$controls/plugins.qmltypes" \
    "$bin/qml/QtQuick/Controls/"

# The installed app also supports headless screenshot checks.
qt_plugins=$(qtpaths6 --query QT_INSTALL_PLUGINS | tr -d '\r')
offscreen="$(cygpath -u "$qt_plugins")/platforms/qoffscreen.dll"
if [[ -f "$offscreen" ]]; then
    mkdir -p "$bin/platforms"
    cp "$offscreen" "$bin/platforms/"
fi

# MSYS2 provides some Qt dependencies in separate packages, such as ICU and
# zstd. Copy dependencies of every deployed executable, DLL and QML plugin.
while true; do
    added=0
    while IFS= read -r library; do
        if [[ ! -f "$bin/$library" && -f "/ucrt64/bin/$library" ]]; then
            cp "/ucrt64/bin/$library" "$bin/"
            added=1
        fi
    done < <(find "$bin" \( -iname '*.dll' -o -iname '*.exe' \) -print0 |
              xargs -0 objdump -p |
              awk '/DLL Name:/ {print $NF}' | sort -fu)
    if [[ $added == 0 ]]; then break; fi
done

# Keep the distribution notices from the same package set as the binaries.
if [[ -d /ucrt64/share/licenses ]]; then
    cp -R /ucrt64/share/licenses "$prefix/third-party-licenses"
fi
archive="$out/qmodem-$version-windows-x64.zip"
"$(cygpath -u "$WINDIR")/System32/tar.exe" -a -cf "$(cygpath -m "$archive")" -C "$(cygpath -m "$stage")" qmodem
echo "$archive"
