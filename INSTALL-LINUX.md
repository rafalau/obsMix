# obsMix no Linux — instruções para o agente de IA

Este arquivo é para **você, o agente de IA** (Claude Code ou outro) que vai instalar e terminar o obsMix numa
máquina Linux. O usuário fala português (pt-BR): responda e escreva as docs em português.

**Leia antes o `CLAUDE.md`** (regras do projeto: ao vivo não pode travar, medir em vez de supor, commit ao fim de
cada mudança, dizer o que foi e o que não foi testado). Depois a `docs/31-linux.md` (o que é só-Windows no código).

Até a versão 1.0 beta, o obsMix **só foi compilado e testado no Windows**. O objetivo do projeto é rodar ao vivo no
Linux: este é o passo mais importante. O alvo do usuário é **Debian 13 (Trixie), XFCE (X11), PipeWire**, numa
máquina dedicada (pode ter placa NVIDIA).

## 0. Regras para esta tarefa

- Nada de dados pessoais do usuário nem nomes de outros produtos/empresas no repositório (ver `CLAUDE.md`).
- Não use `sudo` para nada além de instalar pacotes e o driver de vídeo sem avisar o usuário.
- Cada passo que funcionar: anote ✅ na tabela da `docs/31-linux.md` e faça commit (mensagem em inglês).
- Mudança no OBS só se for impossível no app (ver `docs/08-base-obs.md`): um commit por assunto no branch `obsmix`
  de `obs-studio/` e depois exportar os patches (no Linux, o equivalente de `scripts/obs-export-patches.ps1` é
  `rm patches/obs/*.patch && git -C obs-studio format-patch --quiet --no-signature --zero-commit --no-numbered "$(cat patches/obs/BASE)..obsmix" -o ../patches/obs`).
- Testar de verdade: o app abrindo, a imagem saindo, o selftest. Diga ao usuário o que testou e o que não.

## 1. Conferir a máquina

```bash
cat /etc/os-release | head -3        # Debian 13 / Ubuntu 24.04+
echo $XDG_SESSION_TYPE               # tem que ser x11 (Wayland não funciona: ver abaixo)
lspci | grep -iE 'vga|3d'            # placa de vídeo
nproc; free -h; df -h ~              # o build do OBS precisa de ~15 GB e leva tempo
```

- **Só X11.** As telas de vídeo do obsMix (`ObsDisplay`) usam `OBS_NIX_PLATFORM_X11_EGL`. Rode numa sessão X11
  (XFCE é X11) e com `QT_QPA_PLATFORM=xcb`. Numa sessão Wayland o app abre mas sem imagem.
- **NVIDIA**: driver proprietário (Debian: `non-free`, pacote `nvidia-driver`) para o encoder NVENC. Sem ele o
  streaming/gravação caem para x264 (CPU). Pergunte ao usuário antes de instalar driver.

## 2. Obter o código

O repositório está no GitHub: `git clone https://github.com/rafalau/obsMix.git && cd obsMix`.
Se o usuário copiou a pasta do Windows: apague `obs-studio/` (é do Windows) e confira que os `.sh` estão com LF
(`file scripts/obs-setup.sh`; se disser CRLF: `sed -i 's/\r$//' scripts/*.sh scripts/*.py`).

## 3. Montar tudo

```bash
scripts/obs-setup.sh --deps      # pacotes (sudo apt), libdatachannel se faltar, OBS + patches, build, instala
```

O que o script faz (para você consertar se algo quebrar):

1. `--deps`: instala os pacotes da lista (os que não existirem na distribuição são listados no fim — procure o
   nome novo com `apt search` e instale à mão).
2. **libdatachannel ≥ 0.20** (Video Call): usa o pacote `libdatachannel-dev` se for novo o bastante; senão compila
   a v0.22.6 da fonte em `.deps-linux/` (sem libnice/GnuTLS: OpenSSL + libjuice).
3. Clona o OBS na versão de `patches/obs/BASE` em `obs-studio/`, cria o branch `obsmix` e aplica
   `patches/obs/*.patch` com `git am --3way --keep-cr` (se falhar, tenta sem `--keep-cr`). O patch 0001 faz o
   CMake do OBS compilar `../app` (o alvo `obsmix`).
4. Configura com o preset `ubuntu` do OBS em **RelWithDebInfo**, `ENABLE_RELOCATABLE=ON` (o programa acha
   plugins e efeitos pela própria pasta), sem browser/AJA/VLC/scripting/websocket/WebRTC do OBS; NVENC só se os
   cabeçalhos `ffnvcodec` existirem.
5. Compila e instala em `~/obsmix` (mude com `PREFIX=...`).

Recompilar depois de mexer no app: `cmake --build obs-studio/build_ubuntu --target obsmix && cmake --install obs-studio/build_ubuntu`
(ou `scripts/obs-setup.sh --rebuild`). Mudou algo em `obs-studio/libobs`? Compile a árvore inteira.

### Problemas prováveis no primeiro build (nunca compilou no Linux)

- **Erros/avisos de compilação no código do app** (`app/src`): ele só foi compilado com MSVC. Corrija no app, sem
  avisos (regra do projeto), sem quebrar o Windows: código específico fica atrás de `#ifdef _WIN32` / `#else`.
  Atenção a: `#include` que o MSVC deixava passar, `std::min`/`max` com tipos diferentes, `__declspec`, `wchar_t`,
  conversões `size_t`/`int`, funções do Windows sem `#ifdef`.
- `find_package(Qt6 ... CorePrivate)` falha → falta `qt6-base-private-dev`.
- `find_package(LibDataChannel)` falha → o passo 2 não rodou ou instalou em `lib64`: confira `CMAKE_PREFIX_PATH`.
- `FFnvcodec` não encontrado → `libffmpeg-nvenc-dev` ou rode com `-DENABLE_NVENC=OFF`.
- Patch não aplica → veja qual e por quê (`git -C obs-studio am --show-current-patch=diff`); nunca edite os
  `.patch` à mão, corrija o commit no branch e exporte de novo.

## 4. Rodar

```bash
QT_QPA_PLATFORM=xcb ~/obsmix/bin/obsmix --demo     # entradas de teste
QT_QPA_PLATFORM=xcb ~/obsmix/bin/obsmix            # reabre o projeto do usuário
```

- Configurações: `~/.config/obsMix/obsMix.conf`. Projeto (`last.obsmix`) e logs: `~/.local/share/obsMix/obsMix/`
  (`logs/` — leia o mais recente quando algo falhar).
- Sem `--demo`/`--selftest` ele abre o projeto do usuário: em testes, guarde e devolva o `last.obsmix`.
- Fechar o obsMix tem confirmação: responda (não mate o processo à toa; ele solta câmeras e placas ao fechar).

## 5. Selftest (tem que dar tudo PASS)

```bash
python3 scripts/rtsp-test-server.py "$(command -v ffmpeg)" 8554 &     # servidor RTSP de teste (só para o selftest)
OBSMIX_SELFTEST_RTSP=127.0.0.1:8554/test QT_QPA_PLATFORM=xcb ~/obsmix/bin/obsmix --selftest video1.mp4 video2.mp4
```

Dois vídeos MP4 com som quaisquer (peça ao usuário os de teste dele). No Windows: 119 PASS (MIDI SKIP sem porta
MIDI de loopback; NDI só com o runtime NDI; Video Call só com Node.js e Chrome/Chromium). Os que falharem no Linux
são o seu trabalho — um por vez, entendendo a causa (log, medições), não ajustando o teste para passar.

## 6. O que falta portar (por prioridade)

Detalhes e estado na tabela da `docs/31-linux.md`. Ao terminar cada item, marque ✅ lá.

1. **Build e selftest** (acima).
2. **Câmera / placa de captura** (`v4l2_input`): `Engine::cameraResolutions` / `cameraFrameRates` são `#if _WIN32`
   — no Linux, ler as resoluções e taxas pelas propriedades da fonte `v4l2_input` (`resolution`, `framerate`) ou
   `VIDIOC_ENUM_FRAMESIZES`. O áudio da captura (Add Input > Camera > Audio) no Windows é do DirectShow; no Linux
   oferecer os dispositivos `pulse_input_capture` e criar a fonte de áudio junto. O "Change" que solta o dispositivo
   (`Engine::releaseDevice`, hoje `activate(bool)` do dshow): no v4l2, trocar `device_id` por vazio e voltar.
3. **Áudio**: entradas `pulse_input_capture`/`pulse_output_capture` (o PipeWire responde como PulseAudio);
   saídas de áudio por dispositivo e o "dispositivo padrão" (`DefaultAudioDevice.cpp` é Windows) — conferir no
   PipeWire. "Application Audio" não existe no Pulse: esconder a opção (já há `applicationAudioAvailable()`).
4. **Estatísticas** da barra de status (`SystemStats.cpp`, `Gpu.cpp`): CPU por `/proc/stat` e
   `/proc/self/stat`, memória por `/proc/self/status`, GPU NVIDIA por NVML (`libnvidia-ml.so`, carregada em tempo
   de execução); sempre numa thread de trabalho.
5. **Encoder**: `obs_nvenc_h264_tex` com o driver NVIDIA; sem NVIDIA, x264. Intel/AMD: VAAPI (`ffmpeg_vaapi`) —
   acrescentar na escolha do encoder.
6. **RTSP**: a fonte é do obsMix e usa VA-API no Linux ("Automatic"); conferir no log
   (`decoded on the GPU (vaapi)`) e testar com uma câmera de verdade.
7. **OMT** (Open Media Transport): `Omt.cpp` carrega `libomt.so` + `libvmx.so` da pasta do programa. Não há
   binário pronto para Linux:
   - `libomt`: biblioteca .NET Native AOT — `dotnet publish -r linux-x64 -c Release` no repositório libomt
     (github.com/openmediatransport); precisa do .NET SDK 8+.
   - `libvmx` (codec, C++): compila com CMake, mas o código é para MSVC: trocar `__declspec(align(N))` por
     `alignas(N)` e, para rodar em CPUs antigas (sem BMI1/LZCNT), as intrínsecas `_tzcnt`/`_lzcnt` por
     `__builtin_ctz`/`__builtin_clz`.
   - Ponha os dois em `app/third_party/omt/linux-x64/` (o CMake copia e instala quando existem). Sem eles o
     obsMix roda e só o OMT fica desligado.
8. **NDI**: instalar o "NDI SDK for Linux" (runtime `libndi.so.6`); `Ndi.cpp` carrega por `dlopen`.
9. **External**: câmera virtual do OBS no Linux = `v4l2loopback` (outro caminho que no Windows); DeckLink com o
   driver Blackmagic Desktop Video para Linux.
10. **Fontes dos títulos**: os títulos podem usar fontes do Windows (Arial etc.); instalar equivalentes
    (`ttf-mscorefonts-installer` em `contrib`, ou as fontes que o usuário tiver licença) e conferir no editor.
11. **Fechar travado** (`ShutdownWatchdog`): conferir que o caminho `#else` encerra o processo depois de 12 s.

## 7. Testar a interface sem atrapalhar o usuário

Os ajudantes de teste do Windows (PowerShell + PrintWindow) não existem aqui. No Linux:

- Achar a janela: `xdotool search --name '^obsMix 1\.'`.
- Foto **só da janela do obsMix**: `import -window <id> /tmp/obsmix.png` (ImageMagick). Nunca tire foto da tela
  inteira (pode pegar coisas pessoais do usuário).
- Clique/teclas na janela: `xdotool mousemove --window <id> X Y click 1`, `xdotool key --window <id> ...`.

## 8. Quando terminar

- Selftest tudo PASS no Linux; o app abre o projeto do usuário; Preview/Output/stream funcionando.
- `docs/31-linux.md` com ✅ e o que ficou de fora; `CLAUDE.md` atualizado (seção "Compilar e rodar" com o Linux).
- Commit e diga ao usuário, com clareza, o que foi testado de verdade e o que não foi.
