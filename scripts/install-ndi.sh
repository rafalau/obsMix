#!/usr/bin/env bash
# Installs the NDI runtime for obsMix on Linux (NDI inputs and outputs, NDI PTZ). It cannot come inside the obsMix
# installer: NDI's licence must be read and accepted by whoever installs it. This downloads the official NDI SDK for
# Linux from NDI, shows its licence (type y to accept), and keeps only the runtime library in
# ~/.local/share/obsMix/ndi, where obsmix-run.sh finds it (updates of obsMix do not touch it). No sudo.
#   ~/obsmix/scripts/install-ndi.sh
set -euo pipefail
URL="https://downloads.ndi.tv/SDK/NDI_SDK_Linux/Install_NDI_SDK_v6_Linux.tar.gz"
DEST="${XDG_DATA_HOME:-$HOME/.local/share}/obsMix/ndi"
if [[ -f "$DEST/libndi.so.6" ]]; then
	echo "NDI is already installed for obsMix ($DEST)."
	exit 0
fi
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
echo "Downloading the NDI SDK for Linux from NDI ($URL)..."
curl -fSL --progress-bar -o "$TMP/ndi.tar.gz" "$URL"
tar -xzf "$TMP/ndi.tar.gz" -C "$TMP"
echo
echo "NDI's licence follows: read it (space for the next page), then type y and Enter to accept."
echo
(cd "$TMP" && PAGER=more ./Install_NDI_SDK_v6_Linux.sh)
LIB="$TMP/NDI SDK for Linux/lib/x86_64-linux-gnu"
if [[ ! -f "$LIB/libndi.so.6" ]]; then
	echo "NDI was not installed (the licence was not accepted). obsMix works without NDI."
	exit 1
fi
mkdir -p "$DEST"
cp -a "$LIB"/libndi.so* "$DEST/"
echo
echo "NDI installed for obsMix ($DEST). Close obsMix if it is open and open it again."
