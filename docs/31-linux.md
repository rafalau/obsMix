# 31 — obsMix no Linux (Debian 13): dependências, build e o que verificar

Escrito em 2026-11-22 no PC Windows, **antes** de qualquer build no Linux: é um levantamento do código, **nada
aqui foi testado no Linux**. O alvo é uma máquina dedicada do usuário com Debian 13 (Trixie), XFCE (X11), PipeWire.
Ao confirmar cada item, marcar ✅ aqui.

**Para instalar: `INSTALL-LINUX.md`** (instruções para o agente de IA) e `scripts/linux-setup.sh`.

## Estado em 2026-11-27 — ✅ compila, abre e o selftest passa

Primeiro build no Linux: notebook com Debian 13, **GNOME em Wayland** (o app roda pelo XWayland), placa híbrida
Intel (Arrow Lake) + NVIDIA RTX 5070 Laptop (driver 620). As correções de Linux vieram de um build anterior do
obsMix numa outra máquina Linux (mesmo código).

**Como compilar e rodar** (substitui os comandos manuais mais abaixo):
```bash
scripts/linux-setup.sh                 # TUDO de uma vez: pacotes (sudo apt), OBS + patches, LibDataChannel,
                                       # NDI (aceitar a licença), servidor da Video Call (npm), build
scripts/linux-build.sh [--reconfigure] # depois de mexer no código: compila a árvore toda e instala em ~/obsmix
scripts/obsmix-run.sh --demo           # roda de ~/obsmix/bin com LD_LIBRARY_PATH, runtime NDI e a NVIDIA
scripts/obsmix-run.sh --selftest <v1> <v2> [foto]
scripts/obs-export-patches.sh          # versão bash do .ps1
```
(um passo só: `scripts/linux-setup.sh packages|obs|datachannel|ndi|server|build`.)

**O que mudou no código para o Linux:**
- `app/CMakeLists.txt`: Qt 6.8 (Debian) não tem o componente `CorePrivate` separado (só a partir do 6.9); títulos de
  exemplo instalados ao lado do programa (o Linux roda da pasta instalada, não do `rundir`).
- `main.cpp`: força `QT_QPA_PLATFORM=xcb` (o `ObsDisplay` só funciona em X11; numa sessão Wayland vai pelo XWayland).
- `Engine::sourceTypeProperties`: `v4l2_input`, `xshm_input` e `xcomposite_input` derrubavam o app em
  `obs_get_source_properties(id)`; para eles cria-se uma fonte temporária.
- `Engine::desktopTargets` / `addDesktopInput`: nomes do X11; captura de janela sem som no Linux (a opção some).
- Câmera: Resolution e Frame Rate lidos do próprio dispositivo V4L2 (`CameraModes.*`), com selftest
  (`SelfTestCamera.cpp`, pulado sem câmera).
- Barra de status: CPU, GPU, memória de vídeo e RAM no Linux (`SystemStats.cpp`: `/proc` e NVML).
- GCC trata como erro avisos que o MSVC não dava: corrigidos. Build sem nenhum aviso no app.
- OBS, patch **0010**: durante o seek exato o player informava o tempo dos quadros descartados; agora informa o alvo.
- Estalo ao clicar/arrastar a barra de progresso: `Engine::scrubSeek` espera o fade estar na mixagem antes do seek.
- Selftest: no Linux usa um `.wav` e um papel de parede do sistema (GNOME) quando não se passa foto.
- `scripts/obsmix-run.sh`: em notebook híbrido renderiza na NVIDIA (PRIME offload; `OBSMIX_GPU=integrated` para a
  integrada). Sem isso a libobs abria na Intel.

**Testado:** `--demo` abre, imagem no Preview, Cut pela API manda para o Output, na Intel e na RTX (OpenGL NVIDIA
3.3, NVENC 13.1 carregado). Selftest com dois vídeos próprios: **SELFTEST PASSED (107 checks)**; pulados: RTSP
(precisa do `ffmpeg` instalado para o servidor de teste), NDI (runtime não instalado), MIDI (sem porta de loopback),
Video Call (sem Node/Chromium).

**Tecla fantasma (2026-11-27, não reproduzida depois):** em duas rodadas do selftest, com uma janela do obsMix em
foco, o XWayland dizia que a tecla de código 97 (`slash`) estava apertada (medido com `XQueryKeymap`): a repetição
escrevia `////` no Title Editor. O teclado do usuário nem tem essa tecla ali. Em todas as rodadas seguintes não voltou
(vigiado). Provavelmente o usuário mexendo na máquina enquanto o selftest rodava (o selftest abre janelas e pega o
foco). O teste de atalhos agora diz quando a janela do obsMix não estava ativa, em vez de acusar falha.

## Wayland (sessão GNOME em Wayland) — 2026-11-27

- **O app roda pelo XWayland** (`main.cpp` força `xcb`). Testado pelo usuário: Preview/Output certos, segundo monitor
  no Fullscreen (inclusive monitor girado, em pé).
- **Wayland nativo foi tentado e desfeito:** com `QT_QPA_PLATFORM=wayland` e o `ObsDisplay` usando o `wl_surface`
  (como o OBS Studio), a libobs desenha, mas as miniaturas das entradas (telas de vídeo nativas dentro do
  `QScrollArea`) aparecem deslocadas ~11 px em relação ao lugar delas (subsuperfícies do Wayland; visto num GNOME
  headless de teste com escala 1,5). O usuário preferiu o XWayland, que funciona sem defeito visual.
- **Captura de tela no Wayland:** a do X11 (`xshm`) só vê janelas do XWayland. Na sessão Wayland
  (`XDG_SESSION_TYPE=wayland`) o Desktop Capture usa `pipewire-screen-capture-source` (`Engine::desktopPortal`):
  ao clicar Add, o GNOME pergunta qual tela ou janela (aba "Janela"); a escolha fica no projeto (`RestoreToken`).
  Testado pelo usuário: tela inteira e só a janela de um app. O selftest pula (precisa da escolha do operador).
- **Cor da captura:** saía dessaturada. A fonte do PipeWire não é sRGB-aware e o `VideoProxy` desenhava tudo com
  escrita sRGB ligada (cor codificada duas vezes). Agora fontes simples não sRGB-aware são desenhadas como a libobs
  faz (sRGB desligado); fontes sRGB, assíncronas e de desenho próprio seguem como antes. Conferido pelo usuário.
- **Placa híbrida:** o GNOME desenha na Intel e o obsMix na NVIDIA: a imagem da captura não passa por dmabuf
  (`glEGLImageTargetTexture2DOES failed`) e vai pela memória (cópia na CPU). Funciona; custo de CPU não medido.
- **"Forçar parada / Aguardar" do GNOME:** apareceu uma vez ao abrir o navegador com a captura ligada. Medido com um
  vigia da thread da interface (ping a cada 50 ms): só uma parada, de 397 ms, na abertura (plugins carregando);
  nenhuma durante a captura nem ao abrir o navegador. Alarme falso do GNOME (o mesmo visto antes em outra máquina).
- Ao fechar, o plugin do PipeWire do OBS avisa `'loop->recurse > 0' failed ... pw_thread_loop_wait()`; não derruba.
- **Log:** linhas de nível debug ficam fora do arquivo (o PipeWire escrevia uma por quadro).
- **Câmeras desconectadas:** a checagem a cada 3 s lista os `/dev/video*` direto (`VIDIOC_QUERYCAP`), sem criar
  uma fonte v4l2 de teste (que falhava e escrevia no log a cada 3 s).

## Gravação, stream e áudio — 2026-11-27

Testado com projeto isolado (`XDG_CONFIG_HOME`/`XDG_DATA_HOME` próprios), vídeo no ar, gravação + stream RTMP para
um `ffmpeg -listen` local, 30 s:
- ✅ **NVENC** (`obs_nvenc_h264_tex`, renderizando na RTX): 0 quadros perdidos; obsMix 1 % da CPU total; GPU 7 %,
  encoder 15 %. Arquivos: H.264 1080p 29,97, AAC 48 kHz estéreo, imagem em movimento e som (conferido com ffprobe).
- ✅ Renderizando na Intel: o NVENC cai sozinho para o modo sem textura (cópia pela CPU) e grava certo.
- ✅ **x264** (NVIDIA escondida do CUDA): gravação + stream "veryfast" usam 11 % da CPU total (2,2 núcleos).
- ✅ Audio Input com o microfone do notebook (PipeWire): entra (ruído da sala, média −46 dB na gravação).
- ✅ Saídas por dispositivo: Master num aparelho, fones em outro. **Corrigido (patch OBS 0011):** "padrão" não
  seguia o dispositivo padrão do sistema, e um dispositivo escolhido era arrastado pelo PipeWire quando o padrão
  mudava (o Master ia parar nos fones). Agora "padrão" conecta sem nome de dispositivo e um escolhido usa
  `PA_STREAM_DONT_MOVE`. Medido com `wpctl status` trocando o padrão do sistema.
- No controle de som do GNOME o obsMix aparece como "OBS" (nome que a libobs dá ao cliente PulseAudio;
  `PULSE_PROP_OVERRIDE` não sobrepõe). As saídas já têm nome próprio ("obsMix Output Headphones"). Cosmético.
- MIDI: no Linux o selftest usa a porta "Midi Through" do ALSA como loopback.

## NDI e Video Call — 2026-11-27

- ✅ **NDI** (NDI SDK for Linux 6, `~/deps/ndi`, pelo `scripts/linux-setup.sh`): selftest inteiro — saída NDI do
  Output e do MultiView, fonte achada na rede, recebe vídeo e áudio no ar (29,6 fps, 0 perdidos), fluido com rede
  irregular, timecode de áudio irregular não aumenta o buffer.
- ✅ **Video Call** (Node.js + Chromium do Debian, `npm ci` em `server/`): selftest inteiro — convidado chega
  (71 ms, 0 perdidos), retorno 720p sem a própria voz, tally, sala verde, operador desliga mic/imagem, convidado
  sai, chave errada recusada. O `scripts/obsmix-run.sh` aponta `OBSMIX_CALL_SERVER_DIR` para `server/` (o
  programa instalado em `~/obsmix` fica fora da pasta do código).
- Selftest completo no Linux: **122 checks PASS** (MIDI incluso; captura de tela pulada no Wayland).

## Janelas no GNOME, "não está respondendo", controles da câmera — 2026-11-27

- **Janelas de configuração soltas:** o GNOME prende um diálogo modal à janela-mãe (`attach-modal-dialogs`):
  mover o Input Settings levava a janela principal junto e não dava para pô-lo no outro monitor. No Linux o
  `PageDialog` (Input Settings, Settings, Audio Settings, Add Input) é uma janela utilitária (`Qt::Tool`): continua
  por cima e modal, mas move sozinha. Conferido pelo usuário. Caixinhas (avisos, confirmações) seguem presas.
- **"Forçar parada / Aguardar" falso:** aparecia várias vezes mexendo na câmera. Medido: os pings do GNOME
  (`_NET_WM_PING`) chegavam ao obsMix na hora e eram todos respondidos (948 pings, 945 respostas, atraso máximo
  68 ms); o vigia da interface não registrou parada nenhuma. Defeito do GNOME 48 + XWayland (sessão com
  `scale-monitor-framebuffer` e `xwayland-native-scaling`). Agora as janelas do obsMix não oferecem o ping
  (`LinuxWindows.cpp` tira `_NET_WM_PING` do `WM_PROTOCOLS` ao mostrar cada janela; conferido com `xprop`): o aviso
  sumiu (conferido pelo usuário). Num ao vivo é mais seguro: um clique em "Forçar parada" derrubaria o programa.
- **Vigia da interface** (`UiWatchdog.*`, todas as plataformas): se a thread da interface fica parada mais de
  250 ms, o log diz "the interface was busy for N ms". Na abertura aparece uma vez (plugins, ~300–400 ms).
- **Controles da câmera** (exposição, branco, foco... da C920): docs/12.
- Na moldura das janelas o GNOME 48 usa um processo próprio (`mutter-x11-frames`): `xdotool search --name` acha a
  moldura (outra janela, com outro `WM_PROTOCOLS`); a do obsMix tem o `_NET_WM_PID` dele.

**Ainda não feito/testado no Linux:** Audio Input com outros dispositivos (placa de áudio, mesa); NDI com câmera de
verdade; câmera virtual (`v4l2loopback`); DeckLink. O estalo do "audio sem estalos" foi achado e resolvido (docs/07: bloco de áudio que não chega → queda de 1 ms); o
bloco que falta ainda vira 21 ms de silêncio logo depois de play/restart/seek (causa na libobs, a investigar). RTSP: ✅ com o servidor de teste.

## Como o projeto é montado (igual ao Windows)

- `obs-studio/` é um clone do OBS na versão de `patches/obs/BASE` (hoje **32.2.2**), branch `obsmix`, com a série de
  patches `patches/obs/0001..0012` aplicada. O patch 0001 faz o CMake do OBS incluir `../app` (o obsMix compila junto,
  alvo `obsmix`). Ver docs/08-base-obs.md.
- No Linux, `scripts/linux-setup.sh` faz o mesmo que o `obs-setup.ps1` (clona, aplica os patches, compila,
  instala) e ainda instala todas as dependências. Ver `INSTALL-LINUX.md`.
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
- OMT: **fora da versão Linux** (decisão do usuário, 2026-11-27). `Omt::Supported` é falso fora do Windows: a
  biblioteca não é procurada, Add Input mostra só "NDI" e Settings > Outputs não tem a coluna OMT.

## Código só-Windows (o que muda / falta no Linux)

| Parte | Windows | Linux hoje | A fazer |
|---|---|---|---|
| Câmera / placa de captura | `dshow_input` | `v4l2_input` (já no código) | conferir o nome da propriedade do dispositivo (`device_id`), resolução/frame rate (o `cameraResolutions` / `cameraFrameRates` são `#if _WIN32`: no Linux voltam vazios), **Audio da captura** (o `use_custom_audio_device` é do dshow: no Linux o áudio vem por um Audio Input separado), o "Change" que solta o dispositivo (`releaseDevice` usa `activate(bool)` do dshow: no Linux não faz nada) |
| Audio Input | `wasapi_input/output/process_output_capture` | `pulse_input/output_capture` (PipeWire responde como Pulse) | "Application Audio" não existe no Pulse; conferir lista de dispositivos e o "dispositivo padrão" |
| Saídas de áudio / dispositivo padrão | WASAPI, `DefaultAudioDevice` (segue o padrão do Windows) | stub | conferir monitoramento/saídas por dispositivo no Pulse/PipeWire |
| Desktop Capture | `monitor_capture` / `window_capture` | ✅ X11: `xshm_input` / `xcomposite_input`; ✅ Wayland: PipeWire (portal) | — |
| External | DeckLink + câmera virtual do OBS (DLL do Windows) | DeckLink (driver Blackmagic Desktop Video para Linux) | câmera virtual: `v4l2loopback` (outro caminho) |
| Encoder | `obs_nvenc_h264_tex`, senão `obs_x264` | o mesmo id existe no Linux com o driver NVIDIA; senão x264 | Intel integrado: VAAPI/QSV (não implementado) |
| RTSP | fonte própria `obsmix_rtsp` (FFmpeg) | igual (VA-API no lugar de D3D11VA) | testar VA-API; `scripts/rtsp-test-server.py` + selftest |
| Estatísticas CPU/GPU/memória | `SystemStats.cpp` (PDH, D3DKMT) e `Gpu.cpp` (DXGI escolhe a melhor GPU) | ✅ `/proc` e NVML (2026-11-27: GPU e memória de vídeo na barra com a RTX) | — |
| Fechar travado | `ShutdownWatchdog` com `TerminateProcess` | tem `#else` | conferir que encerra |
| Video Call | libdatachannel + FFmpeg | igual | conferir encoder H.264 do FFmpeg e o servidor (Node) |
| MIDI | RtMidi WinMM | RtMidi ALSA (já no CMake) | testar |
| Demo / selftest | `--demo` usa `C:/Windows/Media/Ring05.wav` | ✅ demo sem esse som; selftest com `.wav` e papel de parede do sistema | — |
| Ícone, PrintWindow etc. | | | as ferramentas de teste de tela (PowerShell) não existem lá: usar `xdotool` / `import` (ImageMagick) só na janela do obsMix |

## Placas de captura sem driver Linux

Uma placa só com driver Windows não entra. Quando houver um driver V4L2 + ALSA, ela entra pelo mesmo caminho da
câmera (`v4l2_input`) e do Audio Input (`pulse_input_capture`/ALSA).

## Sessão X11 (GNOME on Xorg) num notebook híbrido (2026-12-03)

Notebook com as telas na Intel e o obsMix desenhando na NVIDIA (PRIME): cada janela de vídeo é copiada da NVIDIA
para a Intel. Medido com o projeto do usuário (1080p60), quadros perdidos em 10 s:

| | thread de apresentação ligada (patch 0018) | desligada |
|---|---|---|
| janela principal, sem Fullscreen | ~200 | 0–1 |
| com Fullscreen (1080×1920, monitor também na Intel) | ~200 | ~60 |

- Por isso a thread só liga no Wayland (XWayland): `main.cpp` define `OBS_X11_PRESENT_THREAD=1` com
  `WAYLAND_DISPLAY`, `0` numa sessão X11 (a variável posta à mão continua valendo).
- O Fullscreen no X11 híbrido perdia ~6 por segundo (a janela GL inteira copiada entre as placas a cada quadro).
  Testado e descartado: `_NET_WM_BYPASS_COMPOSITOR=2` (manter no compositor) não mudou nada; rodar tudo na Intel
  (`OBSMIX_GPU=integrated`) foi pior (430 em 20 s: a Intel não dá conta do projeto).
- **Fullscreen sem GL (`FrameWindow`)**: no X11 com PRIME (`__NV_PRIME_RENDER_OFFLOAD=1`, sem `WAYLAND_DISPLAY`;
  `OBSMIX_FULLSCREEN_X=1/0` força) o Fullscreen é uma saída crua da libobs (como o NDI: BGRA já no tamanho mostrado)
  e uma thread própria põe cada quadro na janela por memória compartilhada do X (`xcb_shm_put_image`). Medido:
  ~60 → ~7 perdidos em 10 s (40 em 60 s). Sem pôr a imagem no X: 2 em 30 s (a leitura do quadro não custa); com a
  janela principal minimizada: 0 em 30 s. O que sobra são as janelas GL da janela principal (Preview, Program,
  entradas), copiadas entre as placas e esperando o X, mais lento enquanto o Fullscreen é redesenhado; a 30 fps no
  Fullscreen perdeu o mesmo (não é a quantidade de dados).
- Para usar esse notebook ao vivo: sessão Wayland (0,0 % no show de 2026-12-01) ou X11 no modo placa dedicada
  (MUX na BIOS, se houver; não testado). Computador com uma placa só: não há cópia entre placas (não testado).
- **Janelinhas dos inputs a ~30 fps** (`ObsDisplay::setThumbnail`, com PRIME, no X11 e desde 2026-12-05 também na
  sessão Wayland — o obsMix roda no XWayland, a cópia entre placas é a mesma: parado, 19 e 2 perdidos em 120 s a
  60 fps, 0 e 0 a 30 fps; `OBSMIX_THUMBNAIL_FPS`
  muda a taxa, 0 = todo quadro): com elas desligadas o resto (Preview, Program, Fullscreen) perdia 0; eram ~16
  janelas de 208×118 trocando 60 vezes por segundo, cada troca copiada entre as placas. Agora cada uma desenha 1
  quadro em 2 num projeto 60p (todos num 30p; nunca menos de 29,97 fps, pedido do usuário), metade em cada quadro
  (um callback de tick da libobs liga/desliga cada display). Medido com o Fullscreen ligado: a 15 fps e a 30 fps,
  **0 perdidos em 60 s**; a 60 fps ~7 em 10 s. O vídeo continua decodificado no tamanho do arquivo; só a
  miniatura se atualiza menos.

## Encoder de vídeo em máquina sem NVIDIA (2026-12-05)

Pedido: "já estou pensando na distribuição... sempre vai ter alguém querendo ver o app num computador mais
capado". Antes, toda saída (gravação, stream, RTSP, SRT, retorno da Video Call) usava NVENC ou caía direto no x264
(processor). Agora a escolha é uma só, em `VideoEncoders.*`: **NVENC → placa Intel/AMD → x264**. No Linux a
Intel/AMD é o VA-API (`ffmpeg_vaapi`); no Windows, Quick Sync (`obs_qsv11_v2`) e depois AMF (`h264_texture_amf`)
— **o ramo do Windows não foi testado**. `OBSMIX_ENCODER=nvenc|vaapi|qsv|amf|x264` começa a lista ali (para
simular uma máquina sem NVIDIA); `OBSMIX_GPU=integrated` desenha na placa integrada. O log diz qual encoder cada
gravação/stream usou ("encodes with ...").

Medido no notebook do usuário (RTX 5070 + Intel ARL), projeto do show (21 inputs, NDI x2 e RTSP ligados), gravando
15 s pela API:

| Placa que desenha / encoder | Render perdido gravando | Encoder pulou | Processador | Arquivo |
|---|---|---|---|---|
| NVIDIA / NVENC (normal) | 1 (0,1 %) | 1 | 90 % | ok, 902 quadros |
| Intel / VA-API "textura" (`ffmpeg_vaapi_tex`) | 0 | **503** e a gravação não parava | 80 % | incompleto |
| Intel / VA-API comum (`ffmpeg_vaapi`) — **o escolhido** | 122 (13,5 %) | 0 | 100 % | ok, 901 |
| Intel / x264 | 198 (20,9 %) | 0 | 190 % | ok, 901 |

A versão "textura" passa todos os encoders de hardware por uma única thread da libobs, um depois do outro; com
dois 1080p60 na Intel ela atrasa e o encoder pula quadros. As perdas de render que sobram na Intel são da placa
integrada desenhando esse projeto inteiro (21 janelinhas a 60 fps, duas saídas NDI). Ou seja: roda numa máquina
sem NVIDIA, mas um projeto grande com várias saídas pede placa dedicada. Não testado: computador só com placa
integrada (sem NVIDIA nenhuma), AMD, Windows.

## Janelas de abrir/salvar (2026-12-05)

No Linux o obsMix usa as janelas de arquivo e de cor do próprio Qt (`Qt::AA_DontUseNativeDialogs` no `main.cpp`). As do
GTK, pelo XWayland numa tela com escala 2×, abriam enormes (passavam para o outro monitor) e não diminuíam: tamanho
mínimo de 1644×844 (medido). As do Qt diminuem até ~250×320.

## Entrada entrelaçada parada no quadrinho fora do Preview (2026-12-06, achado no TriCaster)

- **Sintoma:** uma captura 1080i (29,97) num projeto de 59,94 ficava parada no quadrinho até ir para o Preview.
- **Causa:**
  - o `obsmix-run.sh` ligava o modo de notebook híbrido (PRIME) em qualquer máquina com NVIDIA, inclusive desktop
    de uma placa só;
  - com esse modo, os quadrinhos são desenhados em 1 quadro a cada 2 (`ObsDisplay::paceThumbnails`);
  - a libobs descarta a imagem desentrelaçada que não foi desenhada no tick dela, e a imagem nova caía sempre no
    quadro não desenhado.
- **Corrigido:**
  - `obsmix-run.sh`: PRIME só com mais de uma placa de vídeo (`/sys/class/drm/cardN`);
  - `ObsDisplay::setPacedSource`: o quadrinho de uma entrada que desentrelaça é desenhado em todo quadro, mesmo
    com o ritmo ligado. Isso vale para o notebook híbrido com placa de captura entrelaçada.
- **Testado:**
  - no TriCaster, a correção do script: 20 de 20 capturas com o quadrinho andando;
  - no Windows, o ritmo ligado à força (`OBSMIX_THUMBNAIL_FPS=30` num projeto 60p): os quadrinhos continuam
    aparecendo e 0 quadros perdidos.
- **Não testado:** a parte do desentrelaçamento com uma fonte 1080i de verdade. Nenhuma entrada do obsMix oficial
  liga o desentrelaçamento hoje.

## Nome da placa de vídeo (2026-12-06)

No Linux a libobs escolhe a placa pelo sistema, e o `pickBestGpu()` (só Windows) não dava nome: o About e o relatório
de consumo mostravam vazio. Agora, depois de iniciar o vídeo, o obsMix pergunta ao driver OpenGL (`glGetString(GL_RENDERER)`
no contexto da libobs, `renderingGpuName()` em `Gpu.cpp`): "NVIDIA GeForce RTX 5070 Laptop GPU".

## obsMix Controller no menu (2026-12-11)

- `scripts/linux-install-desktop.sh` põe também o **obsMix Controller** no menu: ícone próprio (`obsmix-controller`,
  desenhado do `controller-logo.svg`), lançador `~/.local/bin/obsmix-controller` e `obsmix-controller.desktop`.
- O lançador usa o `obsmix-run.sh` com `OBSMIX_EXE=obsmix-controller`: as mesmas bibliotecas e o runtime NDI do obsMix.
- O Controller abre pelo XWayland, como o obsMix (`QT_QPA_PLATFORM=xcb` no `main.cpp` dele, e o `LinuxWindows`
  contra o falso "não está respondendo"). Em Wayland nativo o Qt desenhava a própria moldura da janela no GNOME
  (borda branca à esquerda, barra de título diferente das outras janelas). A classe da janela é "obsMix Controller",
  a mesma do `StartupWMClass` do `.desktop`.
- **Testado**: abre pelo menu (`gtk-launch obsmix-controller`), janela sem a moldura do Qt, conectado ao obsMix
  aberto (Preview/Program, tally). Não visto: o ícone no dock com a janela aberta.
