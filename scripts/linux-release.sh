#!/usr/bin/env bash
# Publishes the Linux obsMix for the updater (docs/43), as scripts/release.ps1 does on Windows:
#   1. git pull (the version is shared with Windows: never behind it), raise OBSMIX_VERSION and OBSMIX_BUILD in
#      app/src/Version.hpp and write what changed at the top of CHANGELOG.md; scripts/linux-build.sh;
#   2. scripts/linux-release.sh
# It makes the installer (scripts/linux-package.sh) with the manifest's address inside, then writes into the synced
# folder (scripts/release.local.json, not in git: the folder and the shared links):
#   <folder>/obsMix_latest_linux.run, <folder>/obsMix-CHANGELOG.md, and the "linux" entry of
#   <folder>/build_updates/obsmix-version.json (the Windows entry and the top fields stay as Windows wrote them).
# Every file is rewritten in place (same file, new content): its shared link stays the same.
#   { "folder": "<synced folder>", "manifestUrl": "<link of build_updates/obsmix-version.json>",
#     "linuxUrl": "<link of obsMix_latest_linux.run>" }
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LOCAL="$ROOT/scripts/release.local.json"
[[ -f "$LOCAL" ]] || { echo "Missing $LOCAL (see the top of this script)" >&2; exit 1; }
read_local() { python3 -c 'import json,sys; print(json.load(open(sys.argv[1])).get(sys.argv[2], ""))' "$LOCAL" "$1"; }
# Shared links open a web page; dl=1 gives the file itself.
direct() { python3 -c '
import re, sys
u = sys.argv[1]
if not u: print(""); sys.exit()
if re.search(r"[?&]dl=0", u): u = re.sub(r"([?&])dl=0", r"\1dl=1", u)
elif not re.search(r"[?&]dl=1", u): u += ("&" if "?" in u else "?") + "dl=1"
print(u)' "$1"; }
FOLDER="$(read_local folder)"
MANIFEST_URL="$(direct "$(read_local manifestUrl)")"
LINUX_URL="$(direct "$(read_local linuxUrl)")"
[[ -d "$FOLDER" ]] || { echo "No folder $FOLDER" >&2; exit 1; }

PACKAGE_LINE="$("$ROOT/scripts/linux-package.sh" --update-url "$MANIFEST_URL" | tail -1)"
PACKAGE="${PACKAGE_LINE%%  *}"
[[ -f "$PACKAGE" ]] || { echo "No installer: $PACKAGE_LINE" >&2; exit 1; }

mkdir -p "$FOLDER/build_updates"
# cp writes over the same file (truncate and write): Dropbox keeps it and its link.
cp "$PACKAGE" "$FOLDER/obsMix_latest_linux.run"
cp "$ROOT/CHANGELOG.md" "$FOLDER/obsMix-CHANGELOG.md"

python3 - "$ROOT" "$FOLDER/build_updates/obsmix-version.json" "$PACKAGE" "$LINUX_URL" << 'PY'
import hashlib, json, os, re, sys
root, manifest_path, package, url = sys.argv[1:5]
text = open(os.path.join(root, "app/src/Version.hpp"), encoding="utf-8").read()
version = re.search(r'OBSMIX_VERSION "([^"]+)"', text).group(1)
build = int(re.search(r"OBSMIX_BUILD (\d+)", text).group(1))
# CHANGELOG.md: "## 1.0 beta 2 (build 2) - 2026-12-09" then the notes, newest first.
history, current = [], None
for line in open(os.path.join(root, "CHANGELOG.md"), encoding="utf-8"):
    m = re.match(r"^## (.+?) \(build (\d+)\)\D+(\d{4}-\d{2}-\d{2})", line)
    if m:
        if current: history.append(current)
        current = {"version": m.group(1), "build": int(m.group(2)), "date": m.group(3), "notes": ""}
    elif current:
        current["notes"] += line
if current: history.append(current)
for h in history: h["notes"] = h["notes"].strip()
if not history or history[0]["build"] != build or history[0]["version"] != version:
    sys.exit(f'CHANGELOG.md does not start with "## {version} (build {build}) - <date>"')
sha = hashlib.sha256(open(package, "rb").read()).hexdigest()
manifest = {}
if os.path.exists(manifest_path):
    manifest = json.load(open(manifest_path, encoding="utf-8-sig"))
manifest["linux"] = {"url": url, "sha256": sha, "version": version, "build": build}
# The history covers both systems: the newer of the two lists (each machine pulls before publishing).
old = manifest.get("history") or []
if not old or old[0].get("build", 0) <= build:
    manifest["history"] = history[:15]
if not manifest.get("build"):  # a manifest Windows has not written yet
    manifest.update(version=version, build=build, date=history[0]["date"], changelog=history[0]["notes"])
data = json.dumps(manifest, ensure_ascii=False, indent=2).encode("utf-8")
with open(manifest_path, "r+b" if os.path.exists(manifest_path) else "wb") as f:  # same file, new content
    f.seek(0); f.truncate(); f.write(data)
print(f"obsMix {version} (build {build}) for Linux published")
print(f"  {os.path.dirname(os.path.dirname(manifest_path))}/obsMix_latest_linux.run  {os.path.getsize(package) / 2**20:.0f} MB  sha256 {sha}")
print(f"  {manifest_path}")
PY
[[ -n "$LINUX_URL" && -n "$MANIFEST_URL" ]] ||
	echo "WARNING: release.local.json has no shared links yet: the app cannot find this update" >&2
