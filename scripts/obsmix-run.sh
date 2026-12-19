#!/usr/bin/env bash
# Run the installed obsMix (scripts/linux-build.sh) on Linux. Arguments go to obsmix
# (e.g. --demo, --selftest <video1> <video2> [photo]). OBSMIX_EXE=obsmix-controller runs the obsMix Controller
# instead (same libraries and NDI runtime).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# Installed by the Linux installer (scripts/linux-package.sh), this script sits in <prefix>/scripts next to
# the program; in the source tree the program is in ~/obsmix (scripts/linux-build.sh).
if [[ -x "$ROOT/bin/obsmix" ]]; then
	DEFAULT_PREFIX="$ROOT"
else
	DEFAULT_PREFIX="$HOME/obsmix"
fi
PREFIX="${OBSMIX_PREFIX:-$DEFAULT_PREFIX}"
DEPS="${OBSMIX_DEPS:-$HOME/deps/install}"
# lib/bundle: the system libraries the Linux installer carries (scripts/linux-package.sh).
export LD_LIBRARY_PATH="$PREFIX/lib/x86_64-linux-gnu:$PREFIX/lib/bundle:$DEPS/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# NDI runtime: Ndi.cpp opens libndi.so.6 from NDI_RUNTIME_DIR_V6. Installed by scripts/install-ndi.sh in
# ~/.local/share/obsMix/ndi, or the NDI SDK unpacked by linux-setup.sh in ~/deps/ndi (docs/31).
for NDI_LIB in "${OBSMIX_NDI_LIB:-}" "${XDG_DATA_HOME:-$HOME/.local/share}/obsMix/ndi" \
	"$HOME/deps/ndi/NDI SDK for Linux/lib/x86_64-linux-gnu"; do
	if [[ -z "${NDI_RUNTIME_DIR_V6:-}" && -n "$NDI_LIB" && -f "$NDI_LIB/libndi.so.6" ]]; then
		export NDI_RUNTIME_DIR_V6="$NDI_LIB"
	fi
done
# Laptops with two GPUs (integrated + NVIDIA, PRIME): render on the NVIDIA card, where NVENC encodes
# straight from the texture. OBSMIX_GPU=integrated keeps the integrated one.
# Only with two GPUs: on a desktop with the NVIDIA card alone this switched on the laptop's thumbnail pacing
# (ObsDisplay, every other frame at 59.94), and a 1080i input arriving at 29.97 then stayed frozen in its tile
# whenever its new frames fell on the frames not drawn (2026-12-05).
GPUS=$(ls -d /sys/class/drm/card[0-9]* 2> /dev/null | grep -c -E 'card[0-9]+$' || true)
if [[ "${OBSMIX_GPU:-nvidia}" == nvidia && "$GPUS" -gt 1 && -f /usr/share/glvnd/egl_vendor.d/10_nvidia.json ]] \
	&& command -v nvidia-smi > /dev/null && nvidia-smi -L > /dev/null 2>&1; then
	export __NV_PRIME_RENDER_OFFLOAD=1 __GLX_VENDOR_LIBRARY_NAME=nvidia
	export __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/10_nvidia.json
fi
# The Video Call server (server/, docs/25) lives in the source tree, not next to the installed program.
export OBSMIX_CALL_SERVER_DIR="${OBSMIX_CALL_SERVER_DIR:-$ROOT/server}"
cd "$PREFIX/bin" # like rundir on Windows
# High priority (nice -10): another heavy program on the machine (a build, a compression) must not take
# the processor from the show - it cost obsMix up to 26 frames a second. Allowed by
# /etc/security/limits.d/90-obsmix.conf (scripts/linux-setup.sh); without it obsMix opens at normal priority.
renice -n -10 -p $$ > /dev/null 2>&1 || true
exec "./${OBSMIX_EXE:-obsmix}" "$@"
