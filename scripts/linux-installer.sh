#!/usr/bin/env bash
# obsMix @VERSION@ for Linux - installer (made by scripts/linux-package.sh, docs/43).
#   sh obsMix-...-linux.run              installs in ~/obsmix and puts obsMix in the system menu
#   sh obsMix-...-linux.run --prefix DIR installs somewhere else
# For the updater: --relaunch waits for obsMix to close, then opens it again when done; --silent asks nothing.
# --no-menu leaves the system menu and ~/.local/bin as they are.
# The install is swapped in one step (the new copy is unpacked next to the old one, then renamed), so a failed
# or interrupted install leaves the old obsMix working. Settings and projects live elsewhere (~/.config,
# ~/.local/share/obsMix) and are not touched.
# Written for bash: "sh file.run" (dash on Debian) runs it again with bash.
if [ -z "${BASH_VERSION:-}" ]; then
	exec bash "$0" "$@"
fi
set -euo pipefail
PREFIX="$HOME/obsmix"
RELAUNCH=0
SILENT=0
MENU=1
while [[ $# -gt 0 ]]; do
	case "$1" in
	--prefix) PREFIX="$2"; shift 2 ;;
	--relaunch) RELAUNCH=1; shift ;;
	--silent) SILENT=1; shift ;;
	--no-menu) MENU=0; shift ;;
	*) echo "unknown option: $1" >&2; exit 2 ;;
	esac
done
LOGS="${XDG_DATA_HOME:-$HOME/.local/share}/obsMix/obsMix/logs"
mkdir -p "$LOGS"
LOG="$LOGS/installer.log"
if [[ $SILENT == 1 ]]; then
	exec >> "$LOG" 2>&1
fi
echo "obsMix @VERSION@ installer, $(date '+%F %T'), into $PREFIX"
SELF="$(readlink -f "$0")"
# obsMix starts it from its own bin folder, which the swap below removes.
cd "$HOME"

# The updater: obsMix closes right after starting this; wait for it (2 minutes at most).
if [[ $RELAUNCH == 1 ]]; then
	for _ in $(seq 1 240); do
		pgrep -u "$(id -u)" -x obsmix > /dev/null || break
		sleep 0.5
	done
	if pgrep -u "$(id -u)" -x obsmix > /dev/null; then
		echo "obsMix is still open: not installed"
		exit 1
	fi
fi

PARENT="$(dirname "$PREFIX")"
mkdir -p "$PARENT"
NEW="$(mktemp -d "$PARENT/.obsmix-new.XXXXXX")"
trap 'rm -rf "$NEW"' EXIT
LINE=$(awk '/^__PAYLOAD_BELOW__$/ { print NR + 1; exit }' "$SELF")
tail -n +"$LINE" "$SELF" | tar -xzf - -C "$NEW"
# Keeps the address the updates come from when this package has none.
if [[ ! -f "$NEW/obsmix/bin/update-url.txt" && -f "$PREFIX/bin/update-url.txt" ]]; then
	cp "$PREFIX/bin/update-url.txt" "$NEW/obsmix/bin/"
fi
OLD=""
if [[ -e "$PREFIX" ]]; then
	OLD="$PARENT/.obsmix-old.$$"
	mv "$PREFIX" "$OLD"
fi
mv "$NEW/obsmix" "$PREFIX"
[[ -n "$OLD" ]] && rm -rf "$OLD"
echo "installed: $(head -1 "$PREFIX/VERSION")"

# In the system menu (and the launchers in ~/.local/bin).
[[ $MENU == 1 ]] && { "$PREFIX/scripts/linux-install-desktop.sh" || echo "could not put obsMix in the menu (run $PREFIX/scripts/linux-install-desktop.sh)"; }

# System libraries this machine is missing (the package carries only what is built from source).
MISSING=$(for f in "$PREFIX"/bin/obsmix "$PREFIX"/bin/obsmix-controller "$PREFIX"/lib/x86_64-linux-gnu/obs-plugins/*.so \
	"$PREFIX"/lib/qt6/plugins/platforms/libqxcb.so; do
	if [[ -f "$f" ]]; then
		LD_LIBRARY_PATH="$PREFIX/lib/x86_64-linux-gnu:$PREFIX/lib/bundle" ldd "$f" 2> /dev/null | awk '/not found/ { print $1 }' || true
	fi
done | sort -u)
if [[ -n "$MISSING" ]]; then
	echo
	echo "obsMix needs these system libraries, which this computer does not have:"
	echo "$MISSING" | sed 's/^/  /'
	# The package that has each one (Debian / Ubuntu, Fedora); a desktop normally has them all.
	package() {
		case "$1" in
		libasound*) echo "libasound2t64 alsa-lib" ;; libdrm*) echo "libdrm2 libdrm" ;;
		libEGL*) echo "libegl1 libglvnd-egl" ;; libgbm*) echo "libgbm1 mesa-libgbm" ;;
		libGLX*) echo "libglx0 libglvnd-glx" ;; libGL.*) echo "libgl1 libglvnd-glx" ;;
		libOpenGL*) echo "libopengl0 libglvnd-opengl" ;; libvulkan*) echo "libvulkan1 vulkan-loader" ;;
		libharfbuzz*) echo "libharfbuzz0b harfbuzz" ;; libpipewire*) echo "libpipewire-0.3-0t64 pipewire-libs" ;;
		libpulse*) echo "libpulse0 pulseaudio-libs" ;; libwayland-client*) echo "libwayland-client0 libwayland-client" ;;
		libwayland-cursor*) echo "libwayland-cursor0 libwayland-cursor" ;; libwayland-egl*) echo "libwayland-egl1 libwayland-egl" ;;
		libX11-xcb*) echo "libx11-xcb1 libX11-xcb" ;; libX11*) echo "libx11-6 libX11" ;; libxcb.*) echo "libxcb1 libxcb" ;;
		libfontconfig*) echo "libfontconfig1 fontconfig" ;; libfreetype*) echo "libfreetype6 freetype" ;;
		libdbus*) echo "libdbus-1-3 dbus-libs" ;; *) echo "" ;;
		esac
	}
	DEB=""; RPM=""
	for lib in $MISSING; do
		read -r d r <<< "$(package "$lib")"
		[[ -n "${d:-}" ]] && DEB="$DEB $d"
		[[ -n "${r:-}" ]] && RPM="$RPM $r"
	done
	if command -v apt-get > /dev/null && [[ -n "$DEB" ]]; then
		echo "Install them with:  sudo apt install$(echo "$DEB" | tr ' ' '\n' | sort -u | tr '\n' ' ' | sed 's/ $//; s/^/ /')"
	elif command -v dnf > /dev/null && [[ -n "$RPM" ]]; then
		echo "Install them with:  sudo dnf install$(echo "$RPM" | tr ' ' '\n' | sort -u | tr '\n' ' ' | sed 's/ $//; s/^/ /')"
	else
		echo "Install them with the system's package manager."
	fi
fi

# NDI (inputs, outputs, NDI PTZ) cannot come inside: its licence is accepted by whoever installs it.
NDI_FOUND=0
for d in "${XDG_DATA_HOME:-$HOME/.local/share}/obsMix/ndi" "$HOME/deps/ndi/NDI SDK for Linux/lib/x86_64-linux-gnu" \
	"${NDI_RUNTIME_DIR_V6:-/nonexistent}"; do
	if [[ -f "$d/libndi.so.6" ]]; then NDI_FOUND=1; fi
done
if ldconfig -p 2> /dev/null | grep -q 'libndi\.so\.6'; then NDI_FOUND=1; fi
if [[ $NDI_FOUND == 0 ]]; then
	cat << NDI

NDI is not installed: obsMix works without it, but NDI inputs, NDI outputs and NDI PTZ cameras need it.
To install it (once; obsMix updates keep it):
  1. Open a terminal and run:   $PREFIX/scripts/install-ndi.sh
  2. It downloads the NDI SDK for Linux from NDI and shows NDI's licence:
     read it (space for the next page), type y and press Enter to accept.
  3. Close obsMix if it is open and open it again.
NDI
fi

if [[ $RELAUNCH == 1 ]]; then
	setsid "$PREFIX/scripts/obsmix-run.sh" > /dev/null 2>&1 < /dev/null &
	echo "obsMix opened again"
elif [[ $SILENT == 0 ]]; then
	echo "Open obsMix from the system menu, or run: $PREFIX/scripts/obsmix-run.sh"
fi
exit 0
__PAYLOAD_BELOW__
