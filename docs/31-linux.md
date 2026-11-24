# 31 — obsMix no Linux (Debian 13): dependências, build e o que verificar

Escrito em 2026-11-22 no PC Windows, **antes** de qualquer build no Linux: é um levantamento do código, **nada
aqui foi testado no Linux**. O alvo é uma máquina dedicada do usuário com Debian 13 (Trixie), XFCE (X11), PipeWire.
Ao confirmar cada item, marcar ✅ aqui.

**Para instalar: `INSTALL-LINUX.md`** (instruções para o agente de IA) e `scripts/obs-setup.sh` (2026-11-24).

## Como o projeto é montado (igual ao Windows)

- `obs-studio/` é um clone do OBS na versão de `patches/obs/BASE` (hoje **32.2.2**), branch `obsmix`, com a série de
  patches `patches/obs/0001..0009` aplicada. O patch 0001 faz o CMake do OBS incluir `../app` (o obsMix compila junto,
  alvo `obsmix`). Ver docs/08-base-obs.md.
- No Linux, `scripts/obs-setup.sh` faz o mesmo que o `obs-setup.ps1` (clona, aplica os patches com `--keep-cr` e,
  se falhar, sem; compila; instala). Ver `INSTALL-LINUX.md`.
- Configurar com o preset **`ubuntu`** do OBS (serve para Debian), desligando o que o obsMix não usa e que puxa
  dependências pesadas:
  ```bash
  cmake --preset ubuntu -DENABLE_BROWSER=OFF -DENABLE_AJA=OFF -DENABLE_VLC=OFF -DENABLE_SCRIPTING=OFF \
        -DENABLE_WEBSOCKET=OFF -DENABLE_NEW_MPEGTS_OUTPUT=OFF
  # opcional: -DENABLE_FRONTEND=OFF (não compila o OBS Studio em si); só se o alvo obsmix não depender dele
  cmake --build build_ubuntu --parallel
  cmake --install build_ubuntu --prefix "$HOME/obsmix"   # libobs acha os .effect / plugins pelo prefixo
  ```
  Verificar: se o alvo `obsmix` é instalado junto (no Windows ele roda de `rundir`); se não, acrescentar
  `install(TARGETS obsmix)` e a cópia de `app/titles` no `app/CMakeLists.txt` (hoje a cópia é um `add_custom_command`
  para a pasta do executável). Rodar com `LD_LIBRARY_PATH=$HOME/obsmix/lib` se precisar.

## Pacotes (Debian 13) — conferir nomes com `apt search` antes

- Build: `build-essential cmake ninja-build pkg-config git ccache`
- OBS (libobs + plugins usados): `libavcodec-dev libavdevice-dev libavfilter-dev libavformat-dev libavutil-dev
  libswresample-dev libswscale-dev libx264-dev libcurl4-openssl-dev libmbedtls-dev libjansson-dev libgl1-mesa-dev
  libglvnd-dev libgles2-mesa-dev libegl-dev libx11-dev libx11-xcb-dev libxcb1-dev libxcb-randr0-dev
  libxcb-shm0-dev libxcb-xinerama0-dev libxcb-composite0-dev libxcb-xfixes0-dev libxcomposite-dev libxinerama-dev
  libxss-dev libwayland-dev libpipewire-0.3-dev libpulse-dev libasound2-dev libjack-jackd2-dev libv4l-dev
  libudev-dev libva-dev libdrm-dev libpci-dev libfontconfig-dev libfreetype-dev libspeexdsp-dev librist-dev
  libsrt-openssl-dev libsimde-dev uthash-dev nlohmann-json3-dev libqrcodegencpp-dev swig python3-dev
  libluajit-5.1-dev` (os de scripting/browser podem sobrar com as opções acima).
- Qt 6: `qt6-base-dev qt6-base-private-dev qt6-svg-dev libqt6svg6-dev qt6-image-formats-plugins` — o obsMix usa
  `Qt6::CorePrivate` (precisa do `-private-dev`) e `Qt6::Network` (TLS pelo OpenSSL: `libssl3`).
- Do obsMix (`app/CMakeLists.txt`): **FFmpeg** (avformat/avcodec/avutil — acima), **LibDataChannel ≥ 0.20**
  (Video Call; verificar se o Debian tem `libdatachannel-dev`; senão compilar o libdatachannel da fonte e apontar
  `CMAKE_PREFIX_PATH`), **ALSA** (`libasound2-dev`, para o RtMidi).
- Placa de vídeo: hoje GT 440 (nouveau, só OpenGL; sem NVENC). Com a GTX 1060: driver NVIDIA do `non-free`
  (série 580) — o encoder `obs_nvenc_h264_tex` precisa dele.
- Fontes dos títulos: os títulos do usuário usam fontes do Windows (ver os `.obstitle`);
  instalar as mesmas no Debian (`fonts-roboto`, `ttf-mscorefonts-installer` para Arial etc., ou copiar as que ele
  tem licença), senão o texto sai com outra fonte.

## Tempo de execução

- **Só X11**: o `ObsDisplay` (todas as janelas de vídeo) só funciona com `OBS_NIX_PLATFORM_X11_EGL`
  (`ObsDisplay.cpp`, `main.cpp`). Rodar numa sessão X11 (XFCE é X11) e com `QT_QPA_PLATFORM=xcb`. Wayland: não.
- Dados do usuário: `QSettings` vira `~/.config/obsMix/obsMix.conf`; projeto (`last.obsmix`) e `logs/` em
  `~/.local/share/obsMix/obsMix/` (`QStandardPaths::AppDataLocation`, `main.cpp` / `ProjectStore.cpp`).
- Single instance (`SingleInstance.cpp`): `QLockFile` + `QLocalServer` funcionam no Linux; o "trazer para a frente"
  é só Windows (sem efeito lá).
- NDI: `Ndi.cpp` carrega `libndi.so.6` por `dlopen` (pasta do runtime NDI ou o caminho do sistema) — instalar o
  "NDI SDK for Linux" e conferir o nome (`NDILIB_LIBRARY_NAME`).
- OMT: `Omt.cpp` carrega `libomt.so` (+ `libvmx.so`) por `dlopen` da pasta do app — compilar para Linux (memória
  `obsmix-omt`: scripts do app Electron do usuário) e copiar ao lado do executável (no Windows o CMake copia de
  `third_party/omt/win-x64`; criar `linux-x64` e a regra de cópia).

## Código só-Windows (o que muda / falta no Linux)

| Parte | Windows | Linux hoje | A fazer |
|---|---|---|---|
| Câmera / placa de captura | `dshow_input` | `v4l2_input` (já no código) | conferir o nome da propriedade do dispositivo (`device_id`), resolução/frame rate (o `cameraResolutions` / `cameraFrameRates` são `#if _WIN32`: no Linux voltam vazios), **Audio da captura** (o `use_custom_audio_device` é do dshow: no Linux o áudio vem por um Audio Input separado), o "Change" que solta o dispositivo (`releaseDevice` usa `activate(bool)` do dshow: no Linux não faz nada) |
| Audio Input | `wasapi_input/output/process_output_capture` | `pulse_input/output_capture` (PipeWire responde como Pulse) | "Application Audio" não existe no Pulse; conferir lista de dispositivos e o "dispositivo padrão" |
| Saídas de áudio / dispositivo padrão | WASAPI, `DefaultAudioDevice` (segue o padrão do Windows) | stub | conferir monitoramento/saídas por dispositivo no Pulse/PipeWire |
| Desktop Capture | `monitor_capture` / `window_capture` | `xshm_input` / `xcomposite_input` (X11) | testar |
| External | DeckLink + câmera virtual do OBS (DLL do Windows) | DeckLink (driver Blackmagic Desktop Video para Linux) | câmera virtual: `v4l2loopback` (outro caminho) |
| Encoder | `obs_nvenc_h264_tex`, senão `obs_x264` | o mesmo id existe no Linux com o driver NVIDIA; senão x264 | Intel integrado: VAAPI/QSV (não implementado) |
| RTSP | fonte própria `obsmix_rtsp` (FFmpeg) | igual (VA-API no lugar de D3D11VA) | testar VA-API; `scripts/rtsp-test-server.py` + selftest |
| Estatísticas CPU/GPU/memória | `SystemStats.cpp` (PDH, D3DKMT) e `Gpu.cpp` (DXGI escolhe a melhor GPU) | sem implementação (zeros) | `/proc/stat`, `/proc/self/stat`, NVML para GPU NVIDIA |
| Fechar travado | `ShutdownWatchdog` com `TerminateProcess` | tem `#else` | conferir que encerra |
| Video Call | libdatachannel + FFmpeg | igual | conferir encoder H.264 do FFmpeg e o servidor (Node) |
| MIDI | RtMidi WinMM | RtMidi ALSA (já no CMake) | testar |
| Demo / selftest | `--demo` usa `C:/Windows/Media/Ring05.wav` | sem esse som | ok sem; selftest precisa de 2 vídeos |
| Ícone, PrintWindow etc. | | | as ferramentas de teste de tela (PowerShell) não existem lá: usar `xdotool` / `import` (ImageMagick) só na janela do obsMix |

## Placas de captura sem driver Linux

Uma placa só com driver Windows não entra. Quando houver um driver V4L2 + ALSA, ela entra pelo mesmo caminho da
câmera (`v4l2_input`) e do Audio Input (`pulse_input_capture`/ALSA).
