#!/usr/bin/env bash
# Build obsMix on Linux (Debian 13): configures OBS (preset "ubuntu") with the options obsMix uses,
# builds the whole tree and installs it into a prefix (default ~/obsmix). See docs/31.
#
#   scripts/linux-build.sh            configure (first time) + build + install
#   scripts/linux-build.sh --reconfigure
#
# LibDataChannel (Video Call) is not packaged in Debian 13: built from source into ~/deps/install
# (docs/31). Run the app with scripts/obsmix-run.sh.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OBS="$ROOT/obs-studio"
BUILD="${OBSMIX_BUILD:-$ROOT/build-obs}"
PREFIX="${OBSMIX_PREFIX:-$HOME/obsmix}"
DEPS="${OBSMIX_DEPS:-$HOME/deps/install}"

if [[ ! -f "$BUILD/build.ninja" || "${1:-}" == "--reconfigure" ]]; then
	# The preset sets ENABLE_VLC etc. on every run: always pass all the options together.
	cmake -S "$OBS" -B "$BUILD" --preset ubuntu \
		-DCMAKE_BUILD_TYPE=RelWithDebInfo \
		-DENABLE_BROWSER=OFF -DENABLE_AJA=OFF -DENABLE_VLC=OFF -DENABLE_SCRIPTING=OFF \
		-DENABLE_WEBSOCKET=OFF -DENABLE_NEW_MPEGTS_OUTPUT=OFF -DENABLE_FRONTEND=OFF \
		-DENABLE_NVENC="${OBSMIX_NVENC:-OFF}" -DENABLE_CCACHE=ON \
		-DCMAKE_PREFIX_PATH="$DEPS"
fi
cmake --build "$BUILD"
cmake --install "$BUILD" --prefix "$PREFIX" > /dev/null
echo "Installed in $PREFIX (run: scripts/obsmix-run.sh)"
