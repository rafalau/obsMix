#!/usr/bin/env bash
# Installs the obsMix plugin into StreamController (Flatpak, Linux; docs/27). Restart StreamController after.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
DEST="$HOME/.var/app/com.core447.StreamController/data/plugins/com_obsmix_Control"
mkdir -p "$DEST"
cp -r "$HERE/com_obsmix_Control/." "$DEST/"
echo "obsMix plugin installed in $DEST (restart StreamController)"
