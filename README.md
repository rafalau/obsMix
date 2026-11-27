# obsMix

<img src="app/resources/obsmix-logo.svg" width="96" alt="obsMix">

**obsMix** is a live video production switcher built on **libobs** (the engine of OBS Studio). It is made for
operators who run live shows: inputs on a bar, Preview and Program side by side, transitions, overlays, an audio
mixer independent of the video, titles, streaming and recording — and it must never freeze or click on air.

Free software under the GPL-2.0 licence (the same as OBS Studio).

> **Status: 1.0 beta.** Built and tested on **Windows** (x64). **Linux** is the goal of the project and the next
> step: see [INSTALL-LINUX.md](INSTALL-LINUX.md). macOS is not a target for now.

## Features

- **Inputs**: video and image files, List (playlist), Photos (slideshow), colour, Title, camera / capture card,
  audio devices and the computer's sound, desktop and window capture, NDI, OMT (Open Media Transport), SRT,
  IP cameras over RTSP (own low-delay source, GPU decoding), Video Call (remote guests over WebRTC), PTZ cameras
  (VISCA over IP, saved positions with pictures).
- **Switching**: Preview / Program, Cut, Fade and other transitions, T-Bar, 4 overlays, fade to black,
  per-input position, crop, flip, 10 layers, colour adjust and chroma / luma key.
- **Audio mixer**: every input is a channel (fader, mute, solo, Auto follow), Master, Headphones and buses A–G
  with their own output devices, equaliser, compressor, noise gate, mix-minus for calls.
- **Titles**: own JSON format (`.obstitle`), a Title Designer with layers, rulers, guides and animations, data
  sources (JSON, Excel / CSV, XML) bound to title fields, tickers, clocks and countdowns; GT titles (`.gtzip`)
  can be imported into the editor.
- **Outputs**: streaming to 3 destinations at once (each with its own resolution and bitrate; NVENC when
  available), recording, 4 outputs (Program, Preview, MultiView, an input) sent over NDI, OMT or SRT,
  fullscreen on other monitors, portrait (9:16) streaming.
- **Monitoring**: safe areas (including vertical 9:16), waveform and vectorscope, dropped-frame counters,
  CPU / GPU / memory in the status bar.
- **Control**: HTTP / TCP control API (compatible with existing controllers), keyboard and MIDI shortcuts, a
  Stream Deck plugin (`streamdeck/`).
- **Projects**: everything is saved as you go and reopens as it was, even after a crash.

## Build (Windows)

Requirements: Git, CMake 3.28+, Visual Studio 2022 with "Desktop development with C++", Windows SDK 10.0.22621+.

```powershell
# Clones OBS at the version in patches/obs/BASE, applies obsMix's patches and builds everything
.\scripts\obs-setup.ps1
```

The program is `obs-studio/build_x64/rundir/RelWithDebInfo/bin/64bit/obsmix.exe` (run it from that folder).
To rebuild only the app:

```powershell
cmake --build obs-studio/build_x64 --config RelWithDebInfo --target obsmix --parallel
```

Changed something in `obs-studio/libobs`? Build the whole tree (no `--target`). Close `obsmix.exe` before building.

## Build (Linux)

```bash
scripts/linux-setup.sh           # Debian 13: every dependency, OBS + patches, build, install to ~/obsmix
scripts/obsmix-run.sh --demo
```

Builds, runs and passes the selftest on Debian 13 (GNOME on Wayland through XWayland, or X11) —
[INSTALL-LINUX.md](INSTALL-LINUX.md) and [docs/31](docs/31-linux.md) have the details and what is still untested.

## Run

```
obsmix                        # reopens the last project
obsmix --demo                 # test inputs (colours and a sound)
obsmix video.mp4 photo.png    # opens with these files as inputs
obsmix --selftest v1.mp4 v2.mp4 [photo.jpg]   # automatic checks (PASS / FAIL)
```

Files can also be dragged onto the window. Optional at run time: the **NDI runtime** (NDI Tools) for NDI inputs
and outputs.

## How the project is laid out

| Folder | Contents |
|---|---|
| `app/` | the obsMix app (C++ / Qt 6) |
| `patches/obs/` | obsMix's changes to OBS, one patch per subject, and the base OBS version (`BASE`) |
| `scripts/` | set up a new machine (Windows / Linux), update the OBS version, export the patches, RTSP test server |
| `server/` | Video Call server (signalling + guest page, Node.js) |
| `streamdeck/` | Stream Deck plugin |
| `docs/` | one document per development stage (in Portuguese) |
| `obs-studio/` | *(not in this repository)* OBS Studio at `BASE` with the patches applied (branch `obsmix`) |
| `CLAUDE.md`, `INSTALL-LINUX.md` | project rules and context for AI coding agents |

The OBS changes are kept small on purpose, so a new OBS version is easy to take: `scripts/obs-update.ps1`
(see `docs/08-base-obs.md`).

## Documentation (Portuguese)

- [docs/02](docs/02-layout-janela-principal.md) main window layout · [docs/03](docs/03-prototipo-obsmix.md) architecture
- [docs/04](docs/04-mixer-de-audio.md) audio mixer · [docs/05](docs/05-icones-seek-arrastar.md) icons, seek bar, drag and drop
- [docs/07](docs/07-entrada-list.md) List input, click-free audio · [docs/08](docs/08-base-obs.md) the OBS base and patches
- [docs/09](docs/09-seguranca-ao-vivo.md) live safety, measurements, `--selftest` · [docs/10](docs/10-ndi.md) NDI
- [docs/11](docs/11-projeto-preset.md) projects · [docs/12](docs/12-add-input.md) Add Input · [docs/13](docs/13-settings-input-settings.md) settings windows
- [docs/14](docs/14-titulos.md) titles and data sources · [docs/15](docs/15-api.md) control API · [docs/16](docs/16-posicao-layers.md) position and layers
- [docs/17](docs/17-assets.md) assets · [docs/18](docs/18-cor-chroma.md) colour and keying · [docs/19](docs/19-photos.md) Photos
- [docs/20](docs/20-srt-ndi-saida.md) SRT / NDI outputs · [docs/21](docs/21-outputs-multiview.md) outputs and MultiView · [docs/22](docs/22-omt.md) OMT
- [docs/23](docs/23-audio-input.md) audio inputs · [docs/24](docs/24-velocidade.md) playback speed · [docs/25](docs/25-video-call.md) Video Call
- [docs/26](docs/26-ptz.md) PTZ cameras · [docs/27](docs/27-atalhos.md) shortcuts, MIDI, Stream Deck · [docs/28](docs/28-rtsp.md) RTSP / ONVIF
- [docs/29](docs/29-external-captura.md) external output, desktop capture · [docs/30](docs/30-monitores.md) monitor tools · [docs/31](docs/31-linux.md) Linux

## Third-party code

- [OBS Studio](https://github.com/obsproject/obs-studio) (libobs and plugins) — GPL-2.0, cloned at build time.
- [Qt 6](https://www.qt.io) — LGPL-3.0. [FFmpeg](https://ffmpeg.org) — LGPL / GPL.
- [libdatachannel](https://github.com/paullouisageneau/libdatachannel) — MPL-2.0 (Video Call).
- [RtMidi](https://github.com/thestk/rtmidi) — MIT (`app/third_party/rtmidi`).
- [QR Code generator](https://github.com/nayuki/QR-Code-generator) — MIT (`app/third_party/qrcodegen`).
- [Open Media Transport](https://www.openmediatransport.org) (libomt, libvmx) — MIT (`app/third_party/omt`).
- NDI SDK headers (`app/third_party/ndi`); the NDI runtime is not included and is loaded only when installed.
  NDI® is a registered trademark of Vizrt NDI AB.

## Licence

GPL-2.0 — see the OBS Studio licence. obsMix is an independent project, not affiliated with OBS Project or any
other company.
