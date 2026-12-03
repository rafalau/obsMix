#!/usr/bin/env bash
# Puts obsMix in the system menu (GNOME dash and others) for this user: icon, a launcher in
# ~/.local/bin and the .desktop entry (obsMix and Title Designer). Runs scripts/obsmix-run.sh, so the
# program installed by scripts/linux-build.sh. Run again after moving the source folder.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
BIN="$HOME/.local/bin"

mkdir -p "$BIN" "$DATA/applications" "$DATA/icons/hicolor/scalable/apps"
install -m 644 "$ROOT/app/resources/obsmix-logo.svg" "$DATA/icons/hicolor/scalable/apps/obsmix.svg"
# The PNG sizes are drawn by GNOME's own SVG reader (gdk-pixbuf + librsvg): ImageMagick's built-in SVG
# renderer drops the gradients, and the dock showed a black disc with two dots instead of the logo.
python3 - "$ROOT/app/resources/obsmix-logo.svg" "$DATA/icons/hicolor" << 'PY'
import os, sys
import gi
gi.require_version("GdkPixbuf", "2.0")
from gi.repository import GdkPixbuf
svg, base = sys.argv[1], sys.argv[2]
for s in (16, 24, 32, 48, 64, 128, 256, 512):
    folder = os.path.join(base, f"{s}x{s}", "apps")
    os.makedirs(folder, exist_ok=True)
    GdkPixbuf.Pixbuf.new_from_file_at_size(svg, s, s).savev(os.path.join(folder, "obsmix.png"), "png", [], [])
PY

cat > "$BIN/obsmix" << EOF
#!/usr/bin/env bash
exec "$ROOT/scripts/obsmix-run.sh" "\$@"
EOF
chmod 755 "$BIN/obsmix"

cat > "$DATA/applications/obsmix.desktop" << EOF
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
EOF

command -v update-desktop-database > /dev/null && update-desktop-database -q "$DATA/applications" || true
command -v gtk-update-icon-cache > /dev/null && gtk-update-icon-cache -q -t "$DATA/icons/hicolor" || true
echo "obsMix installed in the menu ($DATA/applications/obsmix.desktop)"
