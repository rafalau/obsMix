#!/usr/bin/env bash
# Sets up obsMix on Linux (Debian 13 / Ubuntu 24.04 or newer), like scripts/obs-setup.ps1 on Windows:
# installs the packages (--deps), clones OBS at patches/obs/BASE into obs-studio/, applies obsMix's
# patches (branch "obsmix"), builds OBS + obsMix and installs them into a prefix (default ~/obsmix).
# See INSTALL-LINUX.md.
#
#   scripts/obs-setup.sh --deps          # first time: apt packages, then everything
#   scripts/obs-setup.sh                 # packages already there
#   scripts/obs-setup.sh --no-build      # only clone + patch
#   scripts/obs-setup.sh --rebuild       # obs-studio/ exists: build and install again
#   PREFIX=/opt/obsmix scripts/obs-setup.sh
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OBS="$ROOT/obs-studio"
PATCHES="$ROOT/patches/obs"
TAG="$(tr -d '\r\n' < "$PATCHES/BASE")"
PREFIX="${PREFIX:-$HOME/obsmix}"
DEPS_DIR="$ROOT/.deps-linux" # libraries built from source when the distribution has none
BUILD="$OBS/build_ubuntu"

want_deps=0 no_build=0 rebuild=0
for a in "$@"; do
	case "$a" in
	--deps) want_deps=1 ;;
	--no-build) no_build=1 ;;
	--rebuild) rebuild=1 ;;
	*) echo "unknown option: $a" >&2; exit 2 ;;
	esac
done

say() { printf '\n\033[1;32m== %s\033[0m\n' "$*"; }

install_packages() {
	say "Installing packages (sudo apt)"
	local pkgs=(
		# build tools
		build-essential cmake ninja-build pkg-config git ccache curl ca-certificates
		# FFmpeg (OBS and obsMix: media, RTSP, SRT output, Video Call)
		libavcodec-dev libavdevice-dev libavfilter-dev libavformat-dev libavutil-dev libswresample-dev
		libswscale-dev libx264-dev ffmpeg
		# libobs and the plugins obsMix uses
		libcurl4-openssl-dev libmbedtls-dev libjansson-dev libgl1-mesa-dev libglvnd-dev libgles2-mesa-dev
		libegl-dev libx11-dev libx11-xcb-dev libxcb1-dev libxcb-randr0-dev libxcb-shm0-dev libxcb-xinerama0-dev
		libxcb-composite0-dev libxcb-xfixes0-dev libxcomposite-dev libxinerama-dev libxss-dev libxkbcommon-dev
		libwayland-dev libpipewire-0.3-dev libpulse-dev libasound2-dev libjack-jackd2-dev libv4l-dev libudev-dev
		libva-dev libdrm-dev libpci-dev libfontconfig-dev libfreetype-dev libspeexdsp-dev librist-dev
		libsrt-openssl-dev libsimde-dev uthash-dev nlohmann-json3-dev libqrcodegencpp-dev libffmpeg-nvenc-dev
		# Qt 6 (obsMix needs the private Core headers: QZipReader for .gtzip titles)
		qt6-base-dev qt6-base-private-dev qt6-svg-dev qt6-image-formats-plugins libqt6svg6-dev
		# libdatachannel built from source needs these
		libssl-dev
		# tests and fonts
		python3 fonts-dejavu fonts-roboto
	)
	sudo apt-get update
	# Names change between releases: install what exists, list what does not.
	local ok=() missing=()
	for p in "${pkgs[@]}"; do
		if apt-cache show "$p" >/dev/null 2>&1; then ok+=("$p"); else missing+=("$p"); fi
	done
	sudo apt-get install -y "${ok[@]}"
	if ((${#missing[@]})); then
		echo "Not found in this distribution (check the names with apt search): ${missing[*]}" >&2
	fi
	if apt-cache show libdatachannel-dev >/dev/null 2>&1; then
		sudo apt-get install -y libdatachannel-dev
	fi
}

# Video Call needs libdatachannel >= 0.20 with media support. Built from source when the
# distribution has no package (or an older one).
build_libdatachannel() {
	if dpkg -s libdatachannel-dev >/dev/null 2>&1; then
		local v
		v="$(dpkg-query -W -f='${Version}' libdatachannel-dev | sed 's/[^0-9.].*//')"
		if [ "$(printf '%s\n0.20\n' "$v" | sort -V | head -1)" = "0.20" ]; then
			return
		fi
	fi
	if [ -f "$DEPS_DIR/lib/cmake/LibDataChannel/LibDataChannelConfig.cmake" ] ||
		ls "$DEPS_DIR"/lib*/cmake/LibDataChannel/LibDataChannelConfig.cmake >/dev/null 2>&1; then
		return
	fi
	say "Building libdatachannel from source into $DEPS_DIR"
	local src="$DEPS_DIR/src/libdatachannel"
	mkdir -p "$DEPS_DIR/src"
	[ -d "$src" ] || git clone --quiet --branch v0.22.6 --recurse-submodules https://github.com/paullouisageneau/libdatachannel.git "$src"
	cmake -S "$src" -B "$src/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$DEPS_DIR" \
		-DNO_EXAMPLES=ON -DNO_TESTS=ON -DNO_WEBSOCKET=ON -DNO_MEDIA=OFF -DUSE_GNUTLS=OFF -DUSE_NICE=OFF \
		-DCMAKE_POSITION_INDEPENDENT_CODE=ON
	cmake --build "$src/build" --parallel
	cmake --install "$src/build"
}

clone_and_patch() {
	say "Cloning OBS $TAG"
	git clone --quiet --branch "$TAG" --recurse-submodules https://github.com/obsproject/obs-studio.git "$OBS"
	git -C "$OBS" checkout --quiet -b obsmix
	say "Applying obsMix's patches"
	# The patches were made on Windows (CRLF in some files): keep the CRs; without it, try again plain.
	if ! git -C "$OBS" -c user.name=obsmix -c user.email=obsmix@localhost am --3way --keep-cr "$PATCHES"/*.patch; then
		git -C "$OBS" am --abort || true
		git -C "$OBS" -c user.name=obsmix -c user.email=obsmix@localhost am --3way "$PATCHES"/*.patch
	fi
}

build() {
	say "Configuring (preset ubuntu, RelWithDebInfo, relocatable)"
	local nvenc=OFF
	if [ -f /usr/include/ffnvcodec/nvEncodeAPI.h ] || [ -f /usr/local/include/ffnvcodec/nvEncodeAPI.h ]; then nvenc=ON; fi
	(
		cd "$OBS"
		cmake --preset ubuntu \
			-DCMAKE_BUILD_TYPE=RelWithDebInfo \
			-DENABLE_RELOCATABLE=ON \
			-DCMAKE_INSTALL_PREFIX="$PREFIX" \
			-DCMAKE_PREFIX_PATH="$DEPS_DIR" \
			-DENABLE_BROWSER=OFF -DENABLE_AJA=OFF -DENABLE_VLC=OFF -DENABLE_SCRIPTING=OFF \
			-DENABLE_WEBRTC=OFF -DENABLE_WEBSOCKET=OFF -DENABLE_NEW_MPEGTS_OUTPUT=OFF \
			-DENABLE_NVENC="$nvenc"
		say "Building (this takes a while the first time)"
		cmake --build build_ubuntu --parallel
		say "Installing into $PREFIX"
		cmake --install build_ubuntu
	)
	# libdatachannel built here: next to the program, so it is found at run time.
	if ls "$DEPS_DIR"/lib*/libdatachannel.so* >/dev/null 2>&1; then
		cp -a "$DEPS_DIR"/lib*/libdatachannel.so* "$PREFIX/lib/" 2>/dev/null ||
			cp -a "$DEPS_DIR"/lib*/libdatachannel.so* "$(dirname "$(find "$PREFIX" -name 'libobs.so*' | head -1)")/"
	fi
	say "Done: QT_QPA_PLATFORM=xcb $PREFIX/bin/obsmix --demo"
}

((want_deps)) && install_packages
build_libdatachannel

if [ -d "$OBS" ]; then
	if ((!rebuild)); then
		echo "obs-studio/ already exists: use --rebuild to build it again (scripts/obs-update.ps1 changes the OBS version)." >&2
		exit 1
	fi
else
	clone_and_patch
fi
((no_build)) && exit 0
build
