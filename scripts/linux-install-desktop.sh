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
if command -v magick > /dev/null; then
	for s in 16 24 32 48 64 128 256 512; do
		mkdir -p "$DATA/icons/hicolor/${s}x${s}/apps"
		magick -background none -density 384 "$ROOT/app/resources/obsmix-logo.svg" -resize "${s}x${s}" \
			"$DATA/icons/hicolor/${s}x${s}/apps/obsmix.png"
	done
fi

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
