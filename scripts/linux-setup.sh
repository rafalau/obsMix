#!/usr/bin/env bash
# Prepares a fresh Debian 13 machine to build and run obsMix (docs/31), then builds it: every
# dependency in one go, nothing to install by hand afterwards. Run from the obsMix folder as the
# normal user (it asks for the sudo password for apt, and once for the NDI licence):
#
#   scripts/linux-setup.sh            everything (packages, OBS tree, LibDataChannel, NDI, call server, build)
#   scripts/linux-setup.sh packages   only one step: packages | obs | datachannel | ndi | server | build
#
# Steps are safe to run again: what is already there is kept.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEPS="$HOME/deps"
STEP="${1:-all}"
say() { printf '\n\033[1;32m== %s\033[0m\n' "$*"; }

# --- 1. Debian packages ---------------------------------------------------------------------------
PACKAGES=(
	# build tools
	build-essential cmake ninja-build pkg-config git ccache curl extra-cmake-modules
	# FFmpeg / codecs
	libavcodec-dev libavdevice-dev libavfilter-dev libavformat-dev libavutil-dev libswresample-dev
	libswscale-dev libx264-dev libvpl-dev libva-dev libdrm-dev
	# OBS (libobs + the plugins obsMix uses)
	libcurl4-openssl-dev libmbedtls-dev libjansson-dev libgl1-mesa-dev libglvnd-dev libgles2-mesa-dev
	libegl-dev libgbm-dev libx11-dev libx11-xcb-dev libxcb1-dev libxcb-randr0-dev libxcb-shm0-dev
	libxcb-xinerama0-dev libxcb-composite0-dev libxcb-xfixes0-dev libxcb-xkb-dev libxcb-cursor-dev
	libxcb-xinput-dev libxcomposite-dev libxinerama-dev libxss-dev libxdamage-dev libxrandr-dev
	libxkbcommon-dev libwayland-dev libpipewire-0.3-dev libpulse-dev libasound2-dev libjack-jackd2-dev
	libsndio-dev libv4l-dev libudev-dev libpci-dev libfontconfig-dev libfreetype-dev libspeexdsp-dev
	librist-dev libsrt-openssl-dev libsimde-dev uthash-dev nlohmann-json3-dev libqrcodegencpp-dev
	libwebsocketpp-dev libasio-dev libcmocka-dev libglib2.0-dev
	# Qt 6 (obsMix uses Qt6::CorePrivate and Qt6::Network over OpenSSL)
	qt6-base-dev qt6-base-private-dev qt6-svg-dev qt6-multimedia-dev qt6-image-formats-plugins libssl-dev
	# LibDataChannel's own dependencies (Video Call)
	libusrsctp-dev libplog-dev libsrtp2-dev
	# NVENC headers (used when the NVIDIA card + driver are there: OBSMIX_NVENC=ON)
	libffmpeg-nvenc-dev
	# NDI discovery, debugging and the screen tests (docs/31)
	avahi-daemon gdb mesa-utils xdotool imagemagick x11-utils python3-numpy
	# the menu/dock icons drawn from the logo SVG (scripts/linux-install-desktop.sh): GNOME's own SVG reader
	python3-gi gir1.2-gdkpixbuf-2.0 librsvg2-common
	# the RTSP test server of the selftest (scripts/rtsp-test-server.py) and test clips
	ffmpeg
	# Video Call: the signalling server / guest page (server/, Node.js) and a browser for the selftest's guest
	nodejs npm chromium
	# PowerPoint input (docs/37): LibreOffice turns a .pptx into a PDF, poppler draws each page as a picture
	libreoffice-impress poppler-utils
)
if [[ "$STEP" == all || "$STEP" == packages ]]; then
	say "Debian packages (sudo)"
	sudo apt-get update
	sudo apt-get install -y "${PACKAGES[@]}"
fi

# --- 2. OBS tree: the version in patches/obs/BASE + obsMix's patches, branch "obsmix" --------------
if [[ "$STEP" == all || "$STEP" == obs ]]; then
	OBS="$ROOT/obs-studio"
	if [[ -d "$OBS/.git" ]]; then
		say "obs-studio already there ($(git -C "$OBS" rev-parse --abbrev-ref HEAD)): kept"
	else
		TAG="$(tr -d '[:space:]' < "$ROOT/patches/obs/BASE")"
		say "Cloning OBS $TAG and applying patches/obs"
		git clone --branch "$TAG" --recurse-submodules --shallow-submodules \
			https://github.com/obsproject/obs-studio.git "$OBS"
		git -C "$OBS" checkout -b obsmix
		git -C "$OBS" -c user.name=rafalau -c user.email=rafa.lau@me.com am --3way "$ROOT"/patches/obs/*.patch
	fi
fi

# --- 3. LibDataChannel 0.24.2 (not packaged in Debian 13; same version as obs-deps on Windows) -----
if [[ "$STEP" == all || "$STEP" == datachannel ]]; then
	if [[ -f "$DEPS/install/lib/libdatachannel.so.0.24.2" ]]; then
		say "LibDataChannel 0.24.2 already in $DEPS/install"
	else
		say "Building LibDataChannel 0.24.2 into $DEPS/install"
		mkdir -p "$DEPS"
		rm -rf "$DEPS/libdatachannel"
		git clone --branch v0.24.2 --depth 1 --recurse-submodules --shallow-submodules \
			https://github.com/paullouisageneau/libdatachannel.git "$DEPS/libdatachannel"
		cmake -S "$DEPS/libdatachannel" -B "$DEPS/libdatachannel/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
			-DNO_EXAMPLES=ON -DNO_TESTS=ON -DCMAKE_INSTALL_PREFIX="$DEPS/install"
		cmake --build "$DEPS/libdatachannel/build"
		cmake --install "$DEPS/libdatachannel/build"
	fi
fi

# --- 4. NDI runtime (NDI SDK for Linux; its licence must be accepted by you) ------------------------
if [[ "$STEP" == all || "$STEP" == ndi ]]; then
	NDI="$DEPS/ndi"
	if [[ -f "$NDI/NDI SDK for Linux/lib/x86_64-linux-gnu/libndi.so.6" ]]; then
		say "NDI SDK already in $NDI"
	else
		say "NDI SDK for Linux: read the licence, then type y"
		mkdir -p "$NDI"
		curl -fSLo "$NDI/ndi-sdk.tar.gz" https://downloads.ndi.tv/SDK/NDI_SDK_Linux/Install_NDI_SDK_v6_Linux.tar.gz
		tar -xzf "$NDI/ndi-sdk.tar.gz" -C "$NDI"
		(cd "$NDI" && PAGER=more ./Install_NDI_SDK_v6_Linux.sh) || echo "NDI not installed (licence not accepted): obsMix runs without NDI"
	fi
fi

# --- 5. Video Call server's dependencies (server/node_modules) -------------------------------------
if [[ "$STEP" == all || "$STEP" == server ]]; then
	say "Video Call server: npm dependencies"
	(cd "$ROOT/server" && npm ci --no-audit --no-fund)
fi

# --- 5b. obsMix may run at high priority (nice -10, scripts/obsmix-run.sh) ----------------------------
if [[ "$STEP" == all || "$STEP" == priority ]]; then
	say "High priority for obsMix (limits.d; also applied to this session)"
	echo "$USER - nice -10" | sudo tee /etc/security/limits.d/90-obsmix.conf > /dev/null
	for p in $(pgrep -u "$USER" -x gnome-shell) $(pgrep -u "$USER" -x systemd); do
		sudo prlimit --nice=30 --pid "$p" || true
	done
fi

# --- 6. Build and install obsMix into ~/obsmix ------------------------------------------------------
if [[ "$STEP" == all || "$STEP" == build ]]; then
	say "Building obsMix"
	NVENC=OFF
	command -v nvidia-smi > /dev/null && NVENC=ON # NVIDIA driver present (GTX 1060): build NVENC
	OBSMIX_NVENC="$NVENC" "$ROOT/scripts/linux-build.sh" --reconfigure
	"$ROOT/scripts/linux-install-desktop.sh" # icon and entry in the system menu
	say "Done. Open obsMix from the menu, or run: scripts/obsmix-run.sh   (test: scripts/obsmix-run.sh --demo)"
fi
