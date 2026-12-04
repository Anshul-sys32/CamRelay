#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root"
test -x build/camrelay
: "${QMAKE:=qmake}"
export QMAKE APPIMAGE_EXTRACT_AND_RUN=1
tool="$(mktemp -d)"
trap 'rm -rf "$tool"' EXIT
fetch() { curl --fail --location --silent --show-error --retry 3 "$1" -o "$2"; chmod +x "$2"; }
fetch https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage "$tool/linuxdeploy-x86_64.AppImage"
fetch https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/1-alpha-20250213-1/linuxdeploy-plugin-qt-x86_64.AppImage "$tool/linuxdeploy-plugin-qt-x86_64.AppImage"
fetch https://github.com/linuxdeploy/linuxdeploy-plugin-appimage/releases/download/1-alpha-20250213-1/linuxdeploy-plugin-appimage-x86_64.AppImage "$tool/linuxdeploy-plugin-appimage-x86_64.AppImage"
mkdir -p AppDir/usr/bin packages
install -m755 build/camrelay AppDir/usr/bin/camrelay
export PATH="$tool:$PATH"
export OUTPUT="$root/packages/CamRelay-Linux-x86_64.AppImage"
"$tool/linuxdeploy-x86_64.AppImage" --appdir AppDir --desktop-file packaging/linux/camrelay.desktop --icon-file packaging/linux/camrelay.svg --plugin qt --output appimage
test -s "$OUTPUT"
