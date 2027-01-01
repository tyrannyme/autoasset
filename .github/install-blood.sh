#!/bin/sh
# Installs the Blood compiler that Autoasset is built with, through Blood's own installer. The installer checks the
# toolchain against the release's checksums; this checks the installer.
set -eu
version=0.0.30
installer_sha256=aa370ee4ec5204e7c76273840e27af55ca55a72f8171f29de323aae0ad6a2a6e

dir="$(mktemp -d)"
curl -fsSL --retry 3 -o "$dir/install.sh" "https://github.com/anomalyco/blood/raw/v$version/tools/install/install.sh"
if command -v sha256sum >/dev/null; then sum=$(sha256sum "$dir/install.sh"); else sum=$(shasum -a 256 "$dir/install.sh"); fi
[ "${sum%% *}" = "$installer_sha256" ] || { echo "Blood's installer isn't the one we know." >&2; exit 1; }
sh "$dir/install.sh" --version "$version"
if [ -n "${GITHUB_PATH:-}" ]; then echo "$HOME/.blood/bin" >> "$GITHUB_PATH"; fi
