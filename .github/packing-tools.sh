#!/bin/sh
# Fetches what packs the AppImage and the Windows setup, into the folder given: packing-tools.sh FOLDER
set -eu
from=https://github.com/electron-userland/electron-builder-binaries/releases/download
mkdir -p "$1/appimage" "$1/nsis"; cd "$1"
curl -fsSL --retry 3 -o appimage.tar.gz "$from/appimage%401.0.3/appimage-tools-runtime-20251108.tar.gz"
curl -fsSL --retry 3 -o nsis.7z "$from/nsis-3.0.4.1/nsis-3.0.4.1.7z"
sha256sum -c <<DOC
84021a78ee214ae6fd33a2d62a92ba25542dd10bc86bf117a9b2d0bba44e7665  appimage.tar.gz
9877df902530f96357d13a7a31ae2b9df67f48b11ffc9a1700a7c961574ec5fa  nsis.7z
DOC
tar xzf appimage.tar.gz -C appimage; 7z x -y -onsis nsis.7z >/dev/null
chmod +x nsis/linux/makensis
if [ -n "${GITHUB_ENV:-}" ]; then echo "APPIMAGE_TOOLS=$PWD/appimage" >> "$GITHUB_ENV"; echo "NSIS_DIR=$PWD/nsis" >> "$GITHUB_ENV"; fi
