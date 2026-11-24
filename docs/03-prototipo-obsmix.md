# Etapa 3 — Protótipo obsMix

App, em C++/Qt sobre a libobs do OBS Studio 32.2.2. Licença GPL-2.0.

## Onde está

- Código: `app/` (CMake + `src/`)
- Ligação com o OBS: uma linha no fim de `obs-studio/CMakeLists.txt` faz `add_subdirectory(../app)`
- Executável: `obs-studio/build_x64/rundir/RelWithDebInfo/bin/64bit/obsmix.exe`
- Log: `%APPDATA%\obsMix\obsMix\logs\`

## Compilar e rodar

```powershell
$cm = "$env:LOCALAPPDATA\Microsoft\WinGet\Links\cmake.exe"
& $cm --build obs-studio\build_x64 --config RelWithDebInfo --target obsmix --parallel
cd obs-studio\build_x64\rundir\RelWithDebInfo\bin\64bit
.\obsmix.exe          # vazio
.\obsmix.exe --demo   # abre com 4 entradas de cor para testar
```

Feche o `obsmix.exe` (e o `obs64.exe`) antes de recompilar: eles travam as DLLs da pasta de execução.

## Arquitetura

| Arquivo | Papel |
|---|---|
| `Engine` | Lógica do programa de referência sobre a libobs: entradas, Preview/Output, transições, overlays, FTB, T-Bar, gravação, streaming |
| `ObsDisplay` | Janela nativa onde a libobs desenha (monitores, miniaturas, tela cheia) |
| `MainWindow` | Layout da janela principal, conforme `02-layout-janela-principal.md` |
| `InputTile` | Bloco de cada entrada na barra de entradas |
| `AudioMixer` | Canais do mixer com medidor e fader |
| `FlowLayout` | Grade de entradas que quebra linha conforme a largura |
| `Theme.hpp` | Paleta capturada do programa de referência |

Mapeamento programa de referência → libobs:
- Cada entrada é a fonte real dentro de uma cena privada que a ajusta ao quadro (1920×1080).
- Canal 0 de saída = Output (uma transição); canais 1–8 = Overlays 1–8 (uma transição fade cada); canal 9 = FTB.
- Preview é só uma referência renderizada no monitor da esquerda; ao transicionar, Preview e Output trocam.

## Testado (2026-10-12, Windows 11, `--demo`)

| Função | Resultado |
|---|---|
| Clique na miniatura → Preview | OK |
| Cut | OK |
| Fade, com troca Preview ↔ Output | OK |
| FTB liga/desliga | OK (Output vai a RGB 0,0,0 e volta) |
| Overlay 1 liga/desliga pelo bloco | OK |
| T-Bar (metade = mistura, fim = troca) | OK |
| Record → MP4 em `Vídeos` | OK (136 quadros em ~5 s) |

## Ainda não testado

Câmera, vídeo, imagem e navegador (dependem de diálogos de arquivo/dispositivo), streaming RTMP, tela cheia, medidores de áudio com uma fonte real.

## Limitações conhecidas

- Renderiza no adaptador 0 (Intel neste notebook); a NVENC da RTX cai para o caminho sem textura compartilhada. Falta escolher a GPU.
- Áudio segue o Output (modo "Auto" do programa de referência); o modo "sempre ligado" e os barramentos A–G ainda não existem.
- Sem presets (New/Open/Save), Settings, Input Settings, MultiCorder, PlayList, Instant Replay, títulos GT, NDI, Call.
