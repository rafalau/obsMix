#!/usr/bin/env bash
# Puts obsMix in the system menu (GNOME dash and others) for this user: icon, a launcher in
# ~/.local/bin and the .desktop entries (obsMix with Title Designer, and the obsMix Controller). Runs scripts/obsmix-run.sh, so the
# program installed by scripts/linux-build.sh. Run again after moving the source folder.
#
# Safe to run with the desktop open (2026-12-03: rewriting the icons in place while the dock had them
# loaded crashed GNOME Shell and ended the session). Everything is made in a temporary folder first; a
# file is replaced only when it changed, and then in one step (rename), never half written; the menu
# and icon caches are refreshed only when something changed.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
BIN="$HOME/.local/bin"
ICONS="$DATA/icons/hicolor"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
CHANGED=0
put() { # put <made file> <destination> <mode>
	if cmp -s "$1" "$2"; then
		return
	fi
	mkdir -p "$(dirname "$2")"
	install -m "$3" "$1" "$2.new.$$"
	mv -f "$2.new.$$" "$2"
	CHANGED=1
}

put "$ROOT/app/resources/obsmix-logo.svg" "$ICONS/scalable/apps/obsmix.svg" 644
# The PNG sizes are drawn by GNOME's own SVG reader (gdk-pixbuf + librsvg): ImageMagick's built-in SVG
# renderer drops the gradients, and the dock showed a black disc with two dots instead of the logo.
SIZES=(16 24 32 48 64 128 256 512)
python3 - "$ROOT/app/resources/obsmix-logo.svg" "$TMP" "${SIZES[@]}" << 'PY'
import os, sys
import gi
gi.require_version("GdkPixbuf", "2.0")
from gi.repository import GdkPixbuf
svg, out = sys.argv[1], sys.argv[2]
for s in map(int, sys.argv[3:]):
    GdkPixbuf.Pixbuf.new_from_file_at_size(svg, s, s).savev(os.path.join(out, f"{s}.png"), "png", [], [])
PY
for s in "${SIZES[@]}"; do
	put "$TMP/$s.png" "$ICONS/${s}x${s}/apps/obsmix.png" 644
done
# The obsMix Controller's own icon (the same family, three faders).
mkdir -p "$TMP/controller"
put "$ROOT/app/controller/resources/controller-logo.svg" "$ICONS/scalable/apps/obsmix-controller.svg" 644
python3 - "$ROOT/app/controller/resources/controller-logo.svg" "$TMP/controller" "${SIZES[@]}" << 'PY'
import os, sys
import gi
gi.require_version("GdkPixbuf", "2.0")
from gi.repository import GdkPixbuf
svg, out = sys.argv[1], sys.argv[2]
for s in map(int, sys.argv[3:]):
    GdkPixbuf.Pixbuf.new_from_file_at_size(svg, s, s).savev(os.path.join(out, f"{s}.png"), "png", [], [])
PY
for s in "${SIZES[@]}"; do
	put "$TMP/controller/$s.png" "$ICONS/${s}x${s}/apps/obsmix-controller.png" 644
done

cat > "$TMP/obsmix" << LAUNCHER
#!/usr/bin/env bash
exec "$ROOT/scripts/obsmix-run.sh" "\$@"
LAUNCHER
put "$TMP/obsmix" "$BIN/obsmix" 755

cat > "$TMP/obsmix.desktop" << DESKTOP
[Desktop Entry]
Type=Application
Name=obsMix
GenericName=Live Video Mixer
Comment=Live video production switcher
Exec=$BIN/obsmix
Icon=obsmix
Terminal=false
Categories=AudioVideo;Video;
Keywords=video;mixer;switcher;live;stream;
StartupNotify=true
StartupWMClass=obsMix
SingleMainWindow=true
Actions=designer;

[Desktop Action designer]
Name=Title Designer
Exec=$BIN/obsmix --designer
DESKTOP
put "$TMP/obsmix.desktop" "$DATA/applications/obsmix.desktop" 644

cat > "$TMP/obsmix-controller" << LAUNCHER
#!/usr/bin/env bash
OBSMIX_EXE=obsmix-controller exec "$ROOT/scripts/obsmix-run.sh" "\$@"
LAUNCHER
put "$TMP/obsmix-controller" "$BIN/obsmix-controller" 755

# Named like the program: on Wayland the window's app id is the program's name, and the dock matches it here.
cat > "$TMP/obsmix-controller.desktop" << DESKTOP
[Desktop Entry]
Type=Application
Name=obsMix Controller
GenericName=obsMix Remote Control
Comment=A page of buttons, faders and returns that controls obsMix
Exec=$BIN/obsmix-controller
Icon=obsmix-controller
Terminal=false
Categories=AudioVideo;Video;
Keywords=obsmix;controller;remote;panel;
StartupNotify=true
StartupWMClass=obsMix Controller
DESKTOP
put "$TMP/obsmix-controller.desktop" "$DATA/applications/obsmix-controller.desktop" 644

if [[ $CHANGED == 1 ]]; then
	command -v update-desktop-database > /dev/null && update-desktop-database -q "$DATA/applications" || true
	command -v gtk-update-icon-cache > /dev/null && gtk-update-icon-cache -q -t "$ICONS" || true
	echo "obsMix and the obsMix Controller installed in the menu ($DATA/applications)"
else
	echo "obsMix already in the menu, nothing changed ($DATA/applications/obsmix.desktop)"
fi
