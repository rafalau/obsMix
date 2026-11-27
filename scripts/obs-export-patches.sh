#!/usr/bin/env bash
# Linux version of obs-export-patches.ps1: saves obsMix's changes to OBS (branch "obsmix" in
# obs-studio/) as a patch series in patches/obs/, one numbered .patch per commit since the base OBS
# version (patches/obs/BASE), replacing the old ones. Commit the result in the obsMix repository.
#
#   scripts/obs-export-patches.sh [--base <tag>]   (--base records a new base OBS version)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OBS="$ROOT/obs-studio"
DIR="$ROOT/patches/obs"

if [[ "${1:-}" == "--base" && -n "${2:-}" ]]; then
	printf '%s' "$2" > "$DIR/BASE"
fi
TAG="$(tr -d '[:space:]' < "$DIR/BASE")"
BRANCH="$(git -C "$OBS" rev-parse --abbrev-ref HEAD)"
[[ "$BRANCH" == "obsmix" ]] || { echo "obs-studio is on branch '$BRANCH'; the obsMix changes live on 'obsmix'." >&2; exit 1; }
# Submodules are left out: a tree copied from Windows shows them modified by line endings only.
DIRTY="$(git -C "$OBS" status --porcelain --untracked-files=no --ignore-submodules=all)"
[[ -z "$DIRTY" ]] || { printf 'obs-studio has uncommitted changes: commit them on "obsmix" first.\n%s\n' "$DIRTY" >&2; exit 1; }

rm -f "$DIR"/*.patch
git -C "$OBS" format-patch --quiet --no-signature --zero-commit --no-numbered "$TAG..obsmix" -o "$DIR"
echo "patches/obs: $(ls "$DIR"/*.patch | wc -l) patch(es) on top of OBS $TAG"
ls "$DIR"/*.patch | xargs -n1 basename | sed 's/^/  /'
