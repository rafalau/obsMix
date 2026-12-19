#!/usr/bin/env bash
# Makes the Linux installer (docs/43): obs-studio/build_ubuntu/installer/obsMix-<version>-linux.run, one file that
# installs obsMix in ~/obsmix for the user who runs it (no sudo) and puts it in the system menu.
#   scripts/linux-build.sh && scripts/linux-package.sh [--update-url <manifest address>]
# Inside: the program as scripts/linux-build.sh installed it (~/obsmix, without the debug information), the
# libraries built by scripts/linux-setup.sh that the system does not have (libdatachannel), obsmix-run.sh and the
# menu entries. The system's own libraries (Qt 6, FFmpeg...) are not inside: the installer lists any that is
# missing. With --update-url, bin/update-url.txt makes the installed obsMix look for updates there.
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
rm -f "$APP/bin/update-url.txt"
# Libraries built from source by linux-setup.sh.
for lib in "$DEPS"/lib/libdatachannel.so*; do
	[[ -e "$lib" ]] && cp -a "$lib" "$APP/lib/x86_64-linux-gnu/"
done
# Without the debug information (RelWithDebInfo): about a third of the size.
find "$APP" -type f \( -name '*.so' -o -name '*.so.*' \) -exec strip --strip-debug {} + 2> /dev/null || true
for exe in "$APP"/bin/*; do
	[[ -f "$exe" && -x "$exe" ]] && file -b "$exe" | grep -q ELF && strip --strip-debug "$exe"
done
# What runs it and puts it in the menu, laid out as in the source tree (the scripts find their files there).
mkdir -p "$APP/scripts" "$APP/app/resources" "$APP/app/controller/resources"
cp "$ROOT/scripts/obsmix-run.sh" "$ROOT/scripts/linux-install-desktop.sh" "$APP/scripts/"
cp "$ROOT/app/resources/obsmix-logo.svg" "$APP/app/resources/"
cp "$ROOT/app/controller/resources/controller-logo.svg" "$APP/app/controller/resources/"
cp "$ROOT/CHANGELOG.md" "$APP/"
[[ -n "$UPDATE_URL" ]] && printf '%s' "$UPDATE_URL" > "$APP/bin/update-url.txt"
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
