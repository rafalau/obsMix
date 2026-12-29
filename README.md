<p align="center"><img src="app/resources/obsmix-logo.svg" width="96" alt="obsMix"></p>

<h1 align="center">obsMix</h1>

<p align="center"><b>A free, open-source live video production switcher for Windows and Linux.</b><br>
Inputs, Preview and Program, transitions, overlays, an audio mixer, animated titles, streaming, recording,
NDI / SRT / RTSP and a control API, built on <b>libobs</b>, the engine of OBS Studio.</p>

<p align="center">
<a href="https://obsmix.com.br/download.html"><b>Download</b></a> ·
<a href="https://obsmix.com.br/manual.html">Manual</a> ·
<a href="https://obsmix.com.br/api.html">API</a> ·
<a href="https://obsmix.com.br/linux.html">Linux</a> ·
<a href="https://obsmix.com.br/novidades.html">Changelog</a> ·
<a href="https://obsmix.com.br/apoie.html">Support the project</a>
</p>

<p align="center"><i>Português: o site <a href="https://obsmix.com.br">obsmix.com.br</a> tem o download, o manual
completo com prints, a API e tudo sobre o obsMix.</i></p>

![obsMix main window](.github/images/main.webp)

obsMix is made by people who run live shows (auctions, events, services, sport, talk shows) for operators who need
a switcher that feels like home in the first minute, and that **never freezes or clicks on air**. Heavy work
(decoding, disk, network) runs off the video, audio and UI threads; every release is measured with an automatic
self-test (dropped frames, audio clicks, timing).

> **Status: 1.0 beta**, used on air. Windows 10/11 and Linux (Debian 13, Ubuntu 24.04, Fedora 39 or newer), same
> version on both, with automatic updates. Interface in English or Brazilian Portuguese.

## Features

- **18 input types**: video and audio files, List (playlist with Auto Next, Mark In/Out, folder sync), Photos
  (slideshow), PowerPoint / PDF, image, colour, titles, camera / capture card, audio devices, desktop and window
  capture, NDI, OMT, SRT, IP cameras over RTSP with ONVIF discovery, web browser, **Video Call** (remote guests in
  the browser over WebRTC, with mix-minus return), Raffle, and another obsMix on the network (**obsMix Connect**).
- **Switching**: Preview / Program, Cut, Quick Play, 4 transition buttons, T-Bar, Fade to Black; Fade, Wipe (29
  shapes), Slide, Swipe, Zoom, Cross Zoom, Fly, Merge, Cube and **Stinger** transitions with a cut point.
- **Composition**: **8 overlays** (clean feed per output), **10 layers** per input with ready-made layouts, position,
  crop, border, perspective, colour adjust, chroma key (colour-difference keyer that copes with uneven green) and
  luma key; **Wipe Deck** builds a split screen of 2–8 videos in one click.
- **Audio mixer** independent of the video: a channel per input with fader, mute, solo and Auto follow; Master,
  headphones and buses A–G with their own devices; 10-band EQ, compressor, noise gate, delay, -20 dB pad.
- **Titles**: own animated format (`.obstitle`), a **Title Designer** (layers, rulers, guides, alignment, timeline
  with in / out / loop / change animations), Photoshop files opened with editable text, tickers, clocks and
  countdowns, **data sources** (Excel / CSV, JSON, XML, local or web) bound to title fields.
- **Outputs**: recording (MP4 / MKV), streaming to **3 destinations at once** (each with its own resolution and
  bitrate, vertical 9:16 for social media), 4 outputs (Program, Preview, MultiView or an input) over **NDI, OMT,
  SRT and RTSP**, two fullscreen outputs, virtual camera and Blackmagic DeckLink.
- **PTZ cameras**: VISCA over IP / UDP / TCP and NDI PTZ, saved positions with pictures, joystick by mouse;
  **ptzBridge** reaches the cameras of another place over ZeroTier, with no port opened on the router.
- **Monitoring**: safe areas (including 9:16), waveform and vectorscope, dropped-frame counters, CPU / GPU /
  memory in the status bar and a performance window.
- **Control**: HTTP / TCP **API** with 196+ functions (state XML, tally, subscriptions), shortcuts on the
  keyboard, **MIDI** and **Stream Deck** (plugin with tally and the live input picture on the key), JavaScript
  **scripts**, per-input **triggers**, and the **obsMix Controller**: a custom control page (buttons, lists,
  scoreboards, timers, video returns) on another computer.
- **Plugins**: optional features installed separately, kept across updates (`app/src/PluginApi.hpp`).
- **Projects** saved as you go: obsMix reopens exactly as it was, even after a power cut.

| Title Designer | obsMix Controller |
|---|---|
| ![Title Designer](.github/images/designer.webp) | ![obsMix Controller](.github/images/controller.webp) |
| **Wipe Deck** | **Raffle** |
| ![Wipe Deck](.github/images/main-wipe.webp) | ![Raffle](.github/images/raffle-wheel.webp) |

## Download

Get the latest Windows installer and Linux `.run` at **[obsmix.com.br/download](https://obsmix.com.br/download.html)**,
with the system requirements. Once installed, obsMix updates itself (an **UPDATE** button appears at the top).

| | Minimum (tested on air) | Recommended |
|---|---|---|
| CPU | Intel Core 8th / 9th gen, 4 cores | Intel Core Ultra 7 / Core i7 12th gen or newer |
| RAM | 8 GB | 16 GB |
| GPU | NVIDIA GeForce GTX 1060 | NVIDIA GeForce RTX 3060 or newer |

**NVIDIA is recommended** for every feature: obsMix uses the card to draw, to decode the videos (NVDEC), to scale
them on the card and to encode recording and streaming (NVENC). Intel and AMD graphics work (Quick Sync, AMF,
VA-API, then x264 on the CPU), with more dropped frames in heavy projects.

Optional, installed separately: the **NDI Runtime** (NDI in and out; on Linux `~/obsmix/scripts/install-ndi.sh`),
**LibreOffice** (PowerPoint input; an option in the Windows installer), the **Stream Deck** app.

## Build from source

### Windows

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
`.\scripts\windows-installer.ps1` makes the installer (Inno Setup 6).

### Linux (Debian 13)

```bash
scripts/linux-setup.sh           # every dependency, OBS + patches, LibDataChannel, NDI, build, install to ~/obsmix
scripts/obsmix-run.sh --demo
```

Details in [INSTALL-LINUX.md](INSTALL-LINUX.md) and [docs/31](docs/31-linux.md).

### Run

```
obsmix                        # reopens the last project
obsmix --demo                 # test inputs (colours and a sound)
obsmix video.mp4 photo.png    # opens with these files as inputs
obsmix --selftest v1.mp4 v2.mp4 [photo.jpg]   # automatic checks (PASS / FAIL)
```

## How the project is laid out

| Folder | Contents |
|---|---|
| `app/` | the obsMix app (C++17 / Qt 6), the obsMix Controller (`app/controller`) and plugins (`app/plugins`) |
| `patches/obs/` | obsMix's changes to OBS, one patch per subject, and the base OBS version (`BASE`) |
| `scripts/` | set up a new machine (Windows / Linux), update the OBS version, export the patches, installers, releases |
| `server/` | Video Call server (signalling + guest page, Node.js) and how to host your own: [server/README.md](server/README.md) |
| `streamdeck/` | Stream Deck plugin (Windows / macOS) and StreamController plugin (Linux) |
| `docs/` | one document per development stage (in Portuguese) |
| `obs-studio/` | *(not in this repository)* OBS Studio at `BASE` with the patches applied (branch `obsmix`) |
| `CLAUDE.md`, `INSTALL-LINUX.md` | project rules and context for AI coding agents |

The OBS changes are kept small on purpose, so a new OBS version is easy to take: `scripts/obs-update.ps1`
(see [docs/08](docs/08-base-obs.md)).

## Documentation

- For operators: the **[manual](https://obsmix.com.br/manual.html)** (Portuguese, with screenshots) and the
  **[API reference](https://obsmix.com.br/api.html)**.
- For developers: `docs/` has one document per stage (Portuguese): how each feature works inside, what was measured
  and what is still untested. Start with [docs/09](docs/09-seguranca-ao-vivo.md) (live safety and `--selftest`),
  [docs/15](docs/15-api.md) (API), [docs/14](docs/14-titulos.md) (titles) and [docs/47](docs/47-plugins.md) (plugins).

## Contributing

Bug reports and pull requests are welcome. When reporting a problem, attach the latest log
(`%APPDATA%\obsMix\obsMix\logs` on Windows, `~/.local/share/obsMix/obsMix/logs` on Linux). Code rules in short:
nothing heavy on the video, audio or UI threads; media transport always through the engine's fades; English in the
code and interface (with `tr()`), Brazilian Portuguese in `app/resources/i18n/pt-BR.json`; no warnings; the
self-test must pass. See [CLAUDE.md](CLAUDE.md) (Portuguese) for the full rules.

## Support

obsMix is free and has no paid version. If it helps your shows, you can support its development with PIX or PayPal at
**[obsmix.com.br/apoie](https://obsmix.com.br/apoie.html)** (also in the app: **? › Support obsMix**).

## Third-party code

- [OBS Studio](https://github.com/obsproject/obs-studio) (libobs and plugins) — GPL-2.0, cloned at build time.
- [Qt 6](https://www.qt.io) — LGPL-3.0. [FFmpeg](https://ffmpeg.org) — LGPL / GPL.
- [libdatachannel](https://github.com/paullouisageneau/libdatachannel) — MPL-2.0 (Video Call).
- [RtMidi](https://github.com/thestk/rtmidi) — MIT (`app/third_party/rtmidi`).
- [QR Code generator](https://github.com/nayuki/QR-Code-generator) — MIT (`app/third_party/qrcodegen`).
- [QuickJS](https://bellard.org/quickjs/) — MIT (`app/third_party/quickjs`, scripts).
- [Open Media Transport](https://www.openmediatransport.org) (libomt, libvmx) — MIT (`app/third_party/omt`).
- NDI SDK headers (`app/third_party/ndi`); the NDI runtime is not included and is loaded only when installed.
  NDI® is a registered trademark of Vizrt NDI AB.

## Licence

GPL-2.0 — see [LICENSE](LICENSE). obsMix is an independent project, not affiliated with the OBS Project or any
other company.
