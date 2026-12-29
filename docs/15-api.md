# Etapa 15 — API de controle (compatível com a do programa de referência)

Pedido original (2026-11-12): "o programa de referência é 100% controlado por API... vou precisar disso aqui também".
Naquele dia a decisão foi uma API **própria**. Em 2026-11-17 o usuário pediu **"completo igual é no
programa de referência"**: o APP GC dele (`~/Projetos/APPS/app-gc-electron`) controla o programa de referência pela API e precisa
controlar o obsMix sem mudanças. Por isso a API segue a do programa de referência (nomes de função, parâmetros, XML,
TCP).

- Referência:  TCPAPI.html, ShortcutFunctionReference.html.
- Quando forem tiradas as referências ao programa de referência (CLAUDE.md, "Cuidados"), esta camada de
  compatibilidade é a exceção a decidir com o usuário.

## Como funciona

- `ApiServer.cpp`: HTTP na porta **8088** e TCP na **8099**, numa thread própria.
  - Cada comando vai para a thread da interface pela fila (como um clique), e a resposta volta pela
    fila. Nenhum lado espera parado; vídeo e áudio nunca esperam a rede.
  - **Settings > Web Controller / API** (`SettingsApi.cpp`):
    - ligar e desligar;
    - porta HTTP e porta TCP;
    - "Now:", o que está escutando ou "busy" se a porta estiver ocupada;
    - os endereços desta máquina (`http://IP:porta/api`).
  - Ao dar OK, o servidor reinicia nas portas novas na hora (`ApiServer::reconfigure`). Registro:
    `api/enabled`, `api/httpPort`, `api/tcpPort`.
  - Se a porta estiver ocupada (programa de referência aberto na mesma máquina), o log diz
    `[obsMix API] HTTP 8088 busy` e o resto do app segue normal.
- `ApiFunctions.cpp`: as funções, o XML de estado, o tally e os ativadores.
  - Roda na thread da interface; usa só o Engine.
  - Cada função chamada vai para o log (`[obsMix API] Função Input: resultado`).

**HTTP:** `GET /api/?Function=Nome&Input=..&Value=..`. Resposta 200 "Function completed
successfully." ou 500 com o motivo. Sem `Function`, devolve o XML de estado. Nomes de parâmetro em
maiúscula ou minúscula.

**TCP 8099** (linhas com `\r\n`):

| Comando | Resposta |
|---|---|
| `FUNCTION Nome Input=..&Value=..` | `FUNCTION OK Completed` / `FUNCTION ER motivo` |
| `XML` | `XML <bytes>` + XML |
| `TALLY` | `TALLY OK 0120` (0 nada, 1 no ar: Program ou Overlay, 2 Preview) |
| `ACTS <ativador> <input>` | `ACTS OK <ativador> <input> <valor>` |
| `SUBSCRIBE TALLY` / `SUBSCRIBE ACTS` | recebe as mudanças sozinho (`UNSUBSCRIBE` para parar) |
| `VERSION` | `VERSION OK 27.0.0.0` |
| `QUIT` | fecha a conexão |

**Input=:**
- número (1..); 0 = Preview; -1 = Program;
- título / nome;
- `key`: o UUID da fonte, que muda a cada abertura do app (no programa de referência é fixa no preset).

## Funções (2026-11-17)

| Grupo | Funções |
|---|---|
| Troca | PreviewInput, ActiveInput, CutDirect, Cut (com Input: direto), Transition1–4, Fade/Merge/Wipe/Slide/Swipe/Zoom/CubeZoom/Fly (slot com esse nome, senão o 1), QuickPlay, FadeToBlack, SetFader (0–255) |
| Overlays | OverlayInput1–8 (alterna), OverlayInputNIn, OverlayInputNOut (sai com a transição do Overlay) / OverlayInputNOff (sai na hora, sem transição) — os dois com Input opcional: só tiram se for aquele input que está no Overlay —, OverlayInputNLast, OverlayInputAllOff |
| Títulos | SetText (Value `+=10` / `-=10` muda o número do campo, docs/40), SetImage (SelectedName `Campo.Text` ou `Campo`, ou SelectedIndex), TitleBeginAnimation (TransitionIn/Out), StartCountdown / PauseCountdown / StopCountdown |
| Scripts (docs/40) | ScriptStart, ScriptStop (Value = nome), ScriptStopAll, ScriptStartDynamic (Value = código), ScriptStopDynamic |
| Mídia | Play, Pause, PlayPause, Restart, Loop / LoopOn / LoopOff |
| List / Photos | SelectIndex (Value a partir de 1), NextItem, PreviousItem, NextPicture, PreviousPicture, AutoPlayNextOn / Off / AutoPlayNext |
| PowerPoint | NextSlide, PreviousSlide, FirstSlide, LastSlide, SelectSlide (Value a partir de 1), ReloadSlides; sem Input: a do ar, senão a do Preview, senão a primeira (docs/37) |
| Áudio | AudioOn / AudioOff / Audio, SetVolume (0–100), SetMasterVolume, MasterAudioOn / Off / MasterAudio |
| Saídas | StartRecording, StopRecording, StartStopRecording, StartStreaming / StopStreaming / StartStopStreaming (Value 0–2 = canal; sem Value = os ativados) |
| Inputs | AddInput (`Video\|caminho`, `Title\|caminho`, `PowerPoint\|caminho`...), RemoveInput, SetInputName |
| Data Sources | DataSourceNextRow, DataSourcePreviousRow, DataSourceSelectRow (Value `Nome,Tabela[,linha]`) |

**Ativadores (ACTS):** Input, InputPreview, InputPlaying, InputAudio, InputVolume, Overlay1–8,
Recording, Streaming, FadeToBlack, AutoPlayNext (também AutoNext / ListAutoNext, só List).

**XML:**
- Raiz `<obsmix>` (com `<version>` do obsMix). Com **Compatible with other controllers** ligado em Settings > Web
  Controller / API, a raiz e a versão passam a ser as do programa de referência, para controladores feitos para ele. Com `<version>`, `<inputs>`, `<overlays>`, `<preview>`, `<active>`,
  `<fadeToBlack>`, `<transitions>`, `<recording>`, `<streaming>`, `<audio><master>`.
- Cada input traz `key`, `number`, `type`, `title`, `state`, `position`, `duration`, `loop`,
  `muted`, `volume` e `selectedIndex`.
- Títulos trazem `<text index name>` e `<image>`. Lists trazem `<list><item selected="true">caminho</item>`.
- A mais que o programa de referência: `autoPlayNext="True|False"` nas Lists. O APP GC lê isso primeiro quando não
  alcança a TCP 8099.
- Tipos: Capture, Video, AudioFile, Image, Colour, Browser, VideoList, NDI, GT, Photos, SRT, OMT,
  Audio, VideoCall, PowerPoint (com `count`, o total de slides).

## O que o APP GC usa (conferido no código dele, `apps/electron/src/main/ipc/config.ts`)

- XML em `/api`: inputs (key/number/title/type), itens da List (`selected`), `selectedIndex`.
- `OverlayInput1` com Input = título → põe e tira o GC.
- `SelectIndex` (Input = key / número / título, Value = item) → troca o vídeo da playlist.
- `AutoPlayNextOn` / `AutoPlayNextOff` → liga e desliga o AutoNext.
- TCP 8099 `ACTS AutoPlayNext <número>` → lê o AutoNext.

## Testado (`--demo`, portas 8188 / 8199 só para o teste, porque o programa de referência estava aberto)

- XML: inputs, tipos, List com itens, selecionado e `autoPlayNext`.
- HTTP:
  - PreviewInput;
  - SelectIndex;
  - AutoPlayNextOff;
  - OverlayInput1 com Input = "Azul" (título);
  - função desconhecida → 500;
  - input inexistente → 500.
- TCP: `ACTS AutoPlayNext 6` (0 → `FUNCTION AutoPlayNextOn` → 1), TALLY, `SUBSCRIBE TALLY` (veio
  sozinho depois de um Cut), XML com tamanho, VERSION, QUIT.

## Falta / não testado

- O APP GC de verdade apontado para o obsMix.
- Com o programa de referência aberto na mesma máquina, as portas 8088 e 8099 ficam com ele. O APP GC tem a TCP 8099
  fixa no código.
- Funções do programa de referência ainda não feitas: são centenas. Por exemplo SetPosition, SetPan/Zoom, Layers,
  Replay, Browser, Colour, SetRate... Entram conforme forem precisas.
- PTZ (PTZMove*, PTZZoom*, PTZFocus*, PTZHome, PTZCreateVirtualInput, PTZUpdateVirtualInput, PTZMoveToVirtualInputPosition) e `AddInput` com `NDI|fonte`: docs/26-ptz.md.
- A Web Interface do programa de referência (página de controle no navegador).

## Key fixa e Settings (2026-11-17)

- **Key:** antes era o UUID da fonte, que mudava a cada abertura. O APP GC manda primeiro a `key`
  guardada, e depois de reiniciar o obsMix ela não existiria mais. Agora cada input tem uma key
  (UUID) gravada no projeto (`Input::key`, `"key"` no JSON). Um clone ganha uma nova.
  - Testado: no projeto do usuário, as 8 keys foram iguais depois de reiniciar.
- **Settings:** mudar a porta HTTP para 8188 → respondeu em 8188 na hora, e a 8099 subiu de novo.
  - Correção: o servidor antigo é apagado e espera antes de a thread parar; senão a porta TCP
    ficava presa ("busy").
- **Incidente no teste:** fechei o obsMix à força nos 10 s seguintes à reabertura do projeto. A
  proteção (docs/11) achou que tinha travado, guardou o projeto como `last (falhou ao abrir ...)` e
  abriu vazio. Devolvi o arquivo e nada se perdeu. Nos testes, esperar mais de 10 s depois de abrir
  o projeto do usuário antes de fechar.

## Fullscreen e contadores de quadros (2026-11-28)
- **Fullscreen** (liga/desliga), **FullscreenOn**, **FullscreenOff**: as janelas de tela cheia (Settings → Display);
- **Buses** (Value = M, A..G): BusXAudio/On/Off, BusXSendToMaster/On/Off, BusXSolo/On/Off, BusAAudio..BusGAudio,
  SetBusAVolume..SetBusGVolume (0-100), AudioBus/On/Off (Input + bus letters); ver docs/35.
- **ResetDrops** (ou ResetStatistics): os quadros perdidos mostrados (Drops da barra de status e janela Performance)
  voltam a contar do zero; o `<frames>` do XML continua contando desde a abertura.
  no XML `<fullscreen>` agora diz o estado real. Também na lista de funções dos atalhos (grupo "Fullscreen").
- XML: `<frames rendered="" renderLagged="" encoded="" encodeSkipped="" outputDropped=""/>` (próprio do obsMix):
  os contadores da barra de status, para acompanhar um show de fora e para o teste de estresse (docs/09).

- `HideInput` / `ShowInput` (Input): tira o input dos principais (vira H1, H2...) e volta (docs/38). `Input=H1` acha um
  escondido; os números comuns contam só os inputs principais e o XML não lista os escondidos.

## SetOutputFullscreen / SetOutputFullscreen2 (2026-12-29)

- O que cada tela cheia mostra: `Value=Input` (ou vazio) com `Input=`, `Output`, `Preview` ou `MultiView`. Não mexe em
  Preview/Program nem na outra tela; uma tela cheia fechada continua fechada. Também nos atalhos (grupo Fullscreen).
