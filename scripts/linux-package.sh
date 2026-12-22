#!/usr/bin/env bash
# Makes the Linux installer (docs/43): obs-studio/build_ubuntu/installer/obsMix-<version>-linux.run, one file that
# installs obsMix in ~/obsmix for the user who runs it (no sudo) and puts it in the system menu.
#   scripts/linux-build.sh && scripts/linux-package.sh [--update-url <manifest address>]
# Inside: the program as scripts/linux-build.sh installed it (~/obsmix, without the debug information), the
# libraries built by scripts/linux-setup.sh (libdatachannel), and every library it uses from the system (Qt 6 with
# its plugins, FFmpeg, x264...) in lib/bundle, so it runs on other distributions too: glibc 2.38 or newer (Debian
# 13, Ubuntu 24.04, Fedora 39 and later). What belongs to the machine stays the system's, as portable Linux
# packages do: glibc and libstdc++, the graphics driver (OpenGL, Vulkan, NVIDIA), sound (PipeWire, PulseAudio,
# ALSA), the X11 core, fonts (fontconfig, freetype) and systemd. The loaders that find the system's drivers
# themselves (VA-API, VDPAU, OpenCL, JACK) come along: FFmpeg needs them and a desktop may not have them. NDI is not inside (its licence):
# scripts/install-ndi.sh installs it. With --update-url, bin/update-url.txt makes the installed obsMix look for
# updates there.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PREFIX="${OBSMIX_PREFIX:-$HOME/obsmix}"
DEPS="${OBSMIX_DEPS:-$HOME/deps/install}"
OUT_DIR="$ROOT/obs-studio/build_ubuntu/installer"
UPDATE_URL=""
while [[ $# -gt 0 ]]; do
	case "$1" in
	--update-url) UPDATE_URL="$2"; shift 2 ;;
	*) echo "unknown option: $1" >&2; exit 2 ;;
	esac
done

VERSION="$(sed -n 's/^#define OBSMIX_VERSION "\(.*\)"/\1/p' "$ROOT/app/src/Version.hpp")"
BUILD="$(sed -n 's/^#define OBSMIX_BUILD \([0-9]*\)/\1/p' "$ROOT/app/src/Version.hpp")"
[[ -x "$PREFIX/bin/obsmix" ]] || { echo "No obsMix in $PREFIX: run scripts/linux-build.sh first" >&2; exit 1; }

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
APP="$STAGE/obsmix"
mkdir -p "$APP"
# The program (headers are for building plugins, not for running).
for d in bin lib share obsmix-plugins; do
	[[ -e "$PREFIX/$d" ]] && cp -a "$PREFIX/$d" "$APP/"
done
rm -f "$APP/bin/update-url.txt" "$APP/bin/support.json"
# Libraries built from source by linux-setup.sh.
for lib in "$DEPS"/lib/libdatachannel.so*; do
	[[ -e "$lib" ]] && cp -a "$lib" "$APP/lib/x86_64-linux-gnu/"
done
# Qt's plugins (the window system, pictures, icons, TLS, sound and video), read through bin/qt.conf.
QT_PLUGINS=/usr/lib/x86_64-linux-gnu/qt6/plugins
mkdir -p "$APP/lib/qt6/plugins/platforms" "$APP/lib/qt6/plugins/platformthemes"
cp -a "$QT_PLUGINS"/platforms/{libqxcb.so,libqoffscreen.so,libqminimal.so} "$APP/lib/qt6/plugins/platforms/"
for d in xcbglintegrations imageformats iconengines tls multimedia platforminputcontexts networkinformation; do
	if [[ -d "$QT_PLUGINS/$d" ]]; then cp -a "$QT_PLUGINS/$d" "$APP/lib/qt6/plugins/"; fi
done
if [[ -f "$QT_PLUGINS/platformthemes/libqxdgdesktopportal.so" ]]; then
	cp -a "$QT_PLUGINS/platformthemes/libqxdgdesktopportal.so" "$APP/lib/qt6/plugins/platformthemes/"
fi
printf '[Paths]\nPrefix=..\nPlugins=lib/qt6/plugins\n' > "$APP/bin/qt.conf"
# Every library the program, its plugins and Qt's plugins use, except what belongs to the machine.
python3 - "$APP" << 'PY'
import os, re, shutil, subprocess, sys
app = sys.argv[1]
own = os.path.join(app, "lib/x86_64-linux-gnu")
bundle = os.path.join(app, "lib/bundle")
os.makedirs(bundle, exist_ok=True)
system = re.compile(r"^(ld-linux|libc|libm|libdl|libpthread|librt|libresolv|libutil|libanl|libnsl|libmvec|libBrokenLocale"
    r"|libstdc\+\+|libgcc_s|libcrypt"
    r"|libGL|libGLX|libEGL|libGLdispatch|libOpenGL|libGLES\w*|libgbm|libdrm(_\w+)?|libvulkan|libnvidia[-\w]*|libcuda"
    r"|libX11|libX11-xcb|libxcb|libXau|libXdmcp|libwayland(-\w+)?"
    r"|libasound|libpulse(-[\w-]+)?|libpipewire-[\d.]+"
    r"|libfontconfig|libfreetype|libharfbuzz|libexpat|libz"
    r"|libsystemd|libudev|libdbus-1|libselinux|libuuid|libp11-kit|libcap)\.so")
def elf(path):
    with open(path, "rb") as f:
        return f.read(4) == b"\x7fELF"
def needed(path):
    env = dict(os.environ, LD_LIBRARY_PATH=own + ":" + bundle)
    out = subprocess.run(["ldd", path], capture_output=True, text=True, env=env).stdout
    return [(m.group(1), m.group(2)) for m in re.finditer(r"^\s*(\S+) => (/\S+)", out, re.M)]
todo = [os.path.join(r, f) for r, _, fs in os.walk(app) for f in fs
        if not os.path.islink(os.path.join(r, f)) and elf(os.path.join(r, f))]
seen = set()
while todo:
    for name, path in needed(todo.pop()):
        if name in seen or path.startswith(app):
            continue
        seen.add(name)
        base = name.split("/")[-1]
        # The X11 core (libxcb, libX11) stays the system's; the xcb extensions Qt needs (xcb-cursor...) come along.
        if system.match(base):
            continue
        dest = os.path.join(bundle, base)
        shutil.copy2(os.path.realpath(path), dest)
        todo.append(dest)
print(f"{len(os.listdir(bundle))} system libraries inside", file=sys.stderr)
PY
# Without the debug information (RelWithDebInfo): about a third of the size.
find "$APP" -type f \( -name '*.so' -o -name '*.so.*' \) -exec strip --strip-debug {} + 2> /dev/null || true
for exe in "$APP"/bin/*; do
	[[ -f "$exe" && -x "$exe" ]] && file -b "$exe" | grep -q ELF && strip --strip-debug "$exe"
done
# What runs it and puts it in the menu, laid out as in the source tree (the scripts find their files there).
mkdir -p "$APP/scripts" "$APP/app/resources" "$APP/app/controller/resources"
cp "$ROOT/scripts/obsmix-run.sh" "$ROOT/scripts/linux-install-desktop.sh" "$ROOT/scripts/install-ndi.sh" "$APP/scripts/"
cp "$ROOT/app/resources/obsmix-logo.svg" "$APP/app/resources/"
cp "$ROOT/app/controller/resources/controller-logo.svg" "$APP/app/controller/resources/"
cp "$ROOT/CHANGELOG.md" "$APP/"
[[ -n "$UPDATE_URL" ]] && printf '%s' "$UPDATE_URL" > "$APP/bin/update-url.txt"
# Support obsMix (SupportWindow): PIX and PayPal from release.local.json (not in git), shown from the first start.
if [[ -f "$ROOT/scripts/release.local.json" ]]; then
	python3 - "$ROOT/scripts/release.local.json" "$APP/bin/support.json" << 'PY'
import json, sys
s = json.load(open(sys.argv[1], encoding="utf-8-sig")).get("support")
if s:
    json.dump({"pix": s.get("pix", ""), "paypal": s.get("paypal", "")}, open(sys.argv[2], "w", encoding="utf-8"))
PY
fi
printf '%s\n%s\n' "$VERSION" "$BUILD" > "$APP/VERSION"

mkdir -p "$OUT_DIR"
OUT="$OUT_DIR/obsMix-${VERSION// /-}-linux.run"
{
	sed "s/@VERSION@/$VERSION/" "$ROOT/scripts/linux-installer.sh"
	tar -C "$STAGE" -czf - obsmix
} > "$OUT.part"
chmod 755 "$OUT.part"
mv -f "$OUT.part" "$OUT"
echo "$OUT  $(du -h "$OUT" | cut -f1)  sha256 $(sha256sum "$OUT" | cut -d' ' -f1)"
