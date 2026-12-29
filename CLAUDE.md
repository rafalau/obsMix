# obsMix — instruções para agentes de IA (Claude)

Leia isto antes de qualquer tarefa neste repositório. Detalhes de cada etapa ficam em `docs/0N-*.md`.

## O que é

obsMix é uma **mesa de corte de vídeo ao vivo** própria — open source (GPL-2.0, não é para vender), multiplataforma, construída sobre a **libobs** (motor do OBS Studio). O usuário opera produções **ao vivo** (leilões, eventos).

- Comportamento: há um **programa de referência** (detalhes só na memória local do agente, nunca no repositório). Antes de implementar uma função, ver como a referência faz; "funcionar" não basta, o operador tem que se sentir em casa.
- **Nada de nomes de outros produtos/empresas** no código, nos textos, nas docs ou nos commits (o obsMix é software próprio): escrever "programa de referência" quando precisar. Fazer igual sem usar o que é deles: formatos próprios (títulos em JSON `.obstitle`), títulos de exemplo próprios, visual próprio. A importação de `.gtzip` (títulos GT) fica, para levar títulos já feitos ao editor. O XML da API tem raiz `<obsmix>`; a raiz do programa de referência só sai com a opção "Compatible with other controllers" (docs/15), para controladores feitos para ele.
- **Dados pessoais e da produção do usuário não vão para o repositório** (é público): caminhos das pastas dele, nomes de clientes/pessoas, IP do servidor, chaves. Usar exemplos genéricos.
- Idioma: o usuário fala **português (pt-BR)** — respostas e docs em português. **A língua principal do app é o inglês** (decisão de 2026-11-11): todo texto novo da interface em inglês, com `tr()`; o português (Brasil) sai do `app/resources/i18n/pt-BR.json` (docs/46): texto novo leva a tradução lá. Os textos antigos em português já passaram para o inglês (2026-12-17). Comentários de código em inglês.

## Regras (não negociáveis)

### 1. Ao vivo não pode travar nem fazer barulho
- **Nenhuma operação pesada nas threads de vídeo/áudio da libobs nem na thread da interface**: leitura de disco, abrir/fechar arquivo, decodificar imagem grande, rede, `sleep`, espera de outra thread → sempre em thread de trabalho, e o resultado volta com `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.
- **Thread de áudio** (`AudioEngine::render`): sem alocação nova, sem I/O, sem log por bloco; o `mutex` só protege dados — nunca chamar funções da libobs segurando-o.
- Transporte de mídia (play/pause/seek/restart/troca de item) **sempre** via `Engine::withAudioFaded` / `pauseMedia` / `playMedia` / `beginScrub`… — nunca `obs_source_media_*` direto da interface (dá estalo).
- Falha de uma parte (arquivo sumiu, dispositivo de áudio desconectado, rede caiu) **não pode derrubar** o resto: tratar o erro, avisar na barra de status, seguir no ar.
- Medir, não supor: ver "Como testar".

### 2. Estruturado, otimizado e rápido
- Cada coisa no seu módulo; `Engine` (motor) não conhece widgets; widgets não chamam libobs para ações de mídia.
- Nada de polling rápido sem necessidade; timers da interface ≥ 33 ms, exceto o `markTimer` (15 ms, barato).
- Código novo pequeno e legível, no arquivo do assunto (ver Estrutura); arquivo passando de ~900 linhas → dividir.
- Depois de mexer no motor: rodar `obsmix.exe --selftest <vídeo1> <vídeo2> [foto]` (tem que dar tudo PASS — hoje 225 no Windows (2026-12-17) com o servidor RTSP de teste rodando (`scripts/rtsp-test-server.py`, `OBSMIX_SELFTEST_RTSP`; sem ele, SKIP RTSP) (o de MIDI só onde há porta MIDI de loopback) (rodam sempre em 1080p29,97, qualquer que seja o formato escolhido; use vídeos de mais de 20 s com áudio calmo ou tom puro fora de 440 Hz: música alta com batida faz o detector de estalos acusar falso, e 440 Hz é a "voz" do teste de Video Call), NDI incluso quando o runtime NDI está instalado); ao criar função de mídia nova, acrescentar a verificação dela no `SelfTest.cpp`.
- Compilar sem warnings (o OBS trata vários como erro).

### 3. A base OBS precisa continuar fácil de atualizar
- Mudanças no OBS **só quando impossível resolver no app**; cada uma como **um commit por assunto** no branch `obsmix` de `obs-studio/`, explicado, e depois `.\scripts\obs-export-patches.ps1`. Ver `docs/08-base-obs.md`.
- Atualizar o OBS: `.\scripts\obs-update.ps1 -Tag <versão>`. Máquina nova: `.\scripts\obs-setup.ps1`.
- Mudou algo em `obs-studio/libobs`? Compile a árvore inteira (sem `--target`).

### 4. Fluxo de trabalho
- Trabalhar em etapas; ao fim de cada mudança: compilar, **testar de verdade no app**, atualizar o `docs/` da etapa e **commitar** (o usuário espera commit ao fim de cada mudança). Identidade: `rafalau <rafa.lau@me.com>`.
- O app já é distribuído: ao fim de um conjunto de mudanças, subir `OBSMIX_VERSION`/`OBSMIX_BUILD`, escrever no `CHANGELOG.md` e publicar com `.\scripts\release.ps1` (docs/43).
- Commits do OBS e do obsMix são separados (dois repositórios).
- Dizer com clareza o que foi testado e o que não foi.

## Cuidados
- **Sem dicas (tooltips) em lugar nenhum** (pedido do usuário, 2026-11-15): não usar `setToolTip`/`QToolTip`; o
  `main.cpp` bloqueia o evento `QEvent::ToolTip` no app inteiro. Informação importante vai na tela (texto, cor, barra
  de status), não em dica.
- **Objetivo do usuário: sair do Windows.** Assim que o app estiver completo no Windows, a próxima etapa é o **Linux**
  (motivo do projeto). Não usar API só-Windows sem caminho para Linux; ver memória/docs.
- E-mail pessoal do usuário é privado; não usar em nada externo.
- A chave de transmissão fica em texto puro no registro (`HKCU\Software\obsMix\obsMix`); usuário já sabe.

## Estrutura

| Caminho | O quê |
|---|---|
| `app/src/Engine.cpp/.hpp` | motor: início/fim da libobs, entradas, Preview/Program, transições, overlays, FTB |
| `app/src/EngineMedia.cpp` | transporte de mídia com fades (play/pause/seek/scrub/restart), Mark In/Out |
| `app/src/EngineSpeed.cpp` | velocidade de Video/List (Show/Hide PlayBack Speed): muda ao vivo, sem reabrir nem piscar (docs/24) |
| `app/src/EngineList.cpp`, `SelfTestListMotion.cpp` | entrada List; o próximo vídeo fica aberto antes no player (patch 0008); um item fora da ordem (Previous, pulo) é aberto antes enquanto o atual toca e troca quando o 1º quadro fica pronto (`next_file_ready`, patches 0025/0026): nunca tela preta, som em ~120 ms; `OBSMIX_SELFTEST_ONLY=listmotion` mede no Program (docs/07) |
| `app/src/EngineOutputs.cpp` | gravação, transmissão (3 canais, cada um com saída 1–4, resolução e bitrate próprios; NVENC), estatísticas de quadros perdidos; `PortraitSource.*`: streaming em pé (corta as laterais) |
| `app/src/StillImage.*` | fonte de imagem `obsmix_still` (decodifica fora da thread de vídeo; envia à GPU na thread de vídeo, uma por quadro, docs/37) |
| `app/src/Ndi.*`, `NetClock.hpp`, `app/third_party/ndi/` | entrada NDI (`obsmix_ndi`): runtime NDI carregado em tempo de execução, descoberta, recepção em thread própria pelo frame-sync do NDI (puxado uma vez por quadro do Output: o atraso não cresce com relógio da câmera diferente nem com engasgo de rede; `OBSMIX_SELFTEST_ONLY=ndi`), tally, PTZ; `NetClock`: tempo do remetente → relógio local para áudio e vídeo (OMT e RTSP), sem encher o buffer de áudio da libobs (docs/10) |
| `app/src/EngineProject.cpp`, `ProjectStore.*`, `MainWindowPreset.cpp`, `OpenPresetDialog.*`, `SingleInstance.*`, `Toast.*` | projeto (Preset): JSON das entradas/mixer/transições, reabre ao iniciar, autosave em thread própria, botões New/Open/Save/Save As/Last, aviso "Saved" ao salvar, uma só cópia do app aberta (docs/11) |
| `app/src/AddInputDialog.*`, `EngineAdd.cpp` | Add Input ("Input Select"): página por tipo, Number; criação de cada tipo de entrada no motor (docs/12) |
| `app/src/CameraControls.*`, `InputSettingsCamera.cpp`, `CameraModes.*` | câmera: controles da própria câmera (exposição, branco, foco... V4L2 no Linux, janela do driver no Windows) na página Camera do ⚙, salvos no projeto e reaplicados; resoluções/frame rates no Linux (docs/12) |
| `app/src/AppWindow.*`, `SelfTestWindows.cpp` | janelas extras: uma por vez no mesmo lugar, independente (barra de tarefas, minimiza), nunca prende a principal; toda janela nova passa por aqui (docs/13) |
| `app/src/UiWatchdog.*`, `LinuxWindows.*` | vigia da interface (log de parada > 250 ms, docs/09); Linux/XWayland: janelas sem `_NET_WM_PING` (o GNOME dava "não está respondendo" falso, docs/31) |
| `app/src/PageDialog.*`, `SettingsDialog.*`, `InputSettingsDialog.*`, `InputSettingsPosition.cpp`, `AudioDialogs.*` | janelas de configuração (menu à esquerda, página branca, rodapé): Settings, Input Settings (⚙ da entrada), Audio Settings (⚙ no mixer); clonar entrada em `EngineProject.cpp` (docs/13); páginas Position e Layers (docs/16) |
| `app/src/EngineLayers.cpp`, `LayerLayouts.*` (layouts prontos), `VideoProxy.*` | posição (zoom, pan, rotação, crop, borda) e 10 layers por entrada; cor de fundo do input (Background); proxy só-vídeo que aplica crop/borda com shader próprio (docs/16) |
| `app/src/Title.*`, `TitleFile.cpp`, `TitleConvert.cpp`, `TitlePsd.*` + `TitlePsdEffects.cpp` (abre .psd/.psb: camadas, grupos, texto editável), `TitleTicker.cpp`, `TitlePropertiesTicker.cpp`, `TitleAnim.*`, `TitleSource.*`, `TitleEditor.*`, `AddInputTitle.cpp`, `third_party/qrcodegen` | títulos: modelo e formato próprio `.obstitle` (JSON v2, animações em cada elemento: in/out/loop/change), .gtzip convertido ao abrir; animações (`TitleAnim`); fonte `obsmix_title` (desenha numa thread, compõe as peças animadas na GPU); Title Editor; página Title do Add Input; ticker (texto correndo, contínuo ou passando) (docs/14) |
| `app/src/TitleDesigner.*`, `TitleDesignerSelection.cpp`, `TitleCanvas.*`, `TitleCanvasGuides.cpp` (safe areas, réguas, guias), `TitleDesignerPanels.*`, `TitleOptionsBar.*`, `FontStyleBox.*` (estilos da família da fonte), `IconsDesigner.cpp` | Title Designer (menu vermelho ou `--designer`), layout de Photoshop: ferramentas com ícone, barra de opções, tela com zoom e desenho por arrasto, camadas, propriedades, Timeline de animação com prévia, undo, seleção múltipla e alinhar/distribuir (docs/14) |
| `app/src/DataSource.*`, `EngineData.cpp`, `DataSourcesWindow.*`, `DataBindingDialog.*` | Data Sources (JSON, Excel/CSV, XML; web e arquivo, leitura em thread) e ligação campo do título → coluna (docs/14) |
| `app/src/SelfTest.*` | `--selftest`: verificações automáticas (docs/09) |
| `app/src/EngineDevices.cpp`, `Placeholder.*` | câmera/placa/áudio desconectado: OFFLINE na entrada (imagem de fundo), reconecta sozinho quando volta (docs/09) |
| `app/src/ShutdownWatchdog.*` | fechar sempre solta câmeras/placas/microfones: dispositivos saem primeiro e, se fechar passar de 12 s, o processo termina (docs/09) |
| `app/src/PerformanceWindow.*`, `EngineSnapshot.cpp`, `Version.hpp` | relatório completo de consumo (barras coloridas), foto do Output em JPG (câmera), versão do app (`OBSMIX_VERSION`, hoje "1.0 beta 19") (docs/05) |
| `app/src/SystemStats.*` | CPU/GPU/memória do obsMix e do sistema na barra de status, lidos como o Gerenciador de Tarefas, em thread própria (docs/09) |
| `app/src/MainWindow*.cpp`, `SplitterMemory.*` | janela principal (a altura Preview/PGM × entradas fica salva): montagem/atualização · entradas · saídas/transições/fullscreen/mixer solto · `MainWindowMonitorBar.cpp`: embaixo do Preview/PGM transporte só para mídia, ações PTZ (zoom analógico, Save/Update Position) para PTZ; menu do botão direito da List com filtro digitável |
| `app/src/AudioEngine.*` | mixer de áudio (fonte composta `obsmix_audio_mixer` no canal 10; saídas por dispositivo) |
| `app/src/ListPanel.*`, `AudioMixer.*`, `InputTile.*`, `BigPreview.*` (prévia grande do input), `Widgets.*` (SeekBar…), `MediaProbe.*` (duração via FFmpeg), `LevelMeter.*` (VU fino embaixo da imagem de cada input com som e ao lado das transições para o Master, docs/02) | painéis e widgets |
| `patches/obs/` | série de patches do OBS + `BASE` (versão) |
| `scripts/` | `obs-update.ps1`, `obs-setup.ps1`, `obs-export-patches.ps1`, `windows-installer.ps1/.iss` (instalador do Windows) |
| `app/src/EngineAssets.cpp`, `AssetsWindow.*` | Assets: vídeos/imagens só para layers, sem som, em loop no ar (docs/17) |
| `app/src/EngineColour.cpp`, `ChromaKey.*`, `InputSettingsColour.cpp`, `InputSettingsWidgets.hpp` | Colour Adjust (filtro do OBS) e Colour Key: chroma próprio por diferença de cor (`obsmix_chroma_key`, aguenta verde irregular), luma do OBS (docs/18) |
| `app/src/EnginePhotos.cpp`, `PhotosWindow.*` | entrada Photos: pasta de imagens em slideshow com efeitos (transições do OBS), janela SlideShow (docs/19) |
| `app/src/EngineNetwork.cpp`, `AddInputStream.cpp`, `SettingsOutputs.cpp`, `SrtOutput.*`, `SrtSender.*` | entrada SRT; saída do Output por SRT (saída própria via FFmpeg: a do OBS derruba as entradas SRT; som do Master ou de um bus) e NDI (via `NetSender`) (docs/20) |
| `app/src/Multiview.*`, `NetOutputs.hpp`, `CleanFeed.*` | 4 Outputs (Output/Preview/MultiView/Input por view da libobs, só enquanto enviados), overlays escolhidos por saída (`CleanFeed`, saída limpa), gravação de qualquer Output e a fonte MultiView (docs/21) |
| `app/src/Omt.*`, `NetSender.*`, `app/third_party/omt/` | OMT (Open Media Transport, MIT): entrada `obsmix_omt` e saída por Output; libomt/libvmx carregadas em tempo de execução; NetSender envia NDI ou OMT (docs/22); só Windows (`Omt::Supported`), fora da versão Linux |
| `app/src/EngineAudioInput.cpp`, `AddInputAudio.cpp` | Audio Input: microfone/placa, System Audio, Application Audio; canais 1+2/mono; Mute in Headphones no AudioEngine (docs/23) |
| `app/src/VideoCall*.cpp/.hpp`, `CallReturn.*`, `EngineCall.cpp`, `CallManager.*`, `CallStatsPanel.*`, `MainWindowCall.cpp`, `AudioTap.hpp`, `AddInputCall.cpp`, `SelfTestCall.cpp`, `server/` | Video Call: entrada `obsmix_call` (WebRTC nativo com libdatachannel + FFmpeg); retorno (Output 1–4 codificado uma vez + mix-minus por torneira no mixer); controle do convidado por data channel; som do convidado contínuo (`AudioTimeline`); imagem parada volta sozinha sem reconectar; internet ruim: reenvio, só imagem inteira e bitrate que segue a rede (`VideoCallRtp.*`), medidas da conexão no Call Manager (`VideoCallStats.cpp`); Call Manager e menu de chamada; servidor Node (sinalização + página do convidado), deploy em `~/Projetos/Backend/obsmix-call` no WSL (docs/25) |
| `app/src/ApiServer.*`, `ApiFunctions.*` | API de controle: HTTP 8088 (`/api/?Function=`, XML de estado) e TCP 8099 (FUNCTION/XML/TALLY/ACTS/SUBSCRIBE), rede em thread própria, funções na thread da interface; Settings > Web Controller / API (`SettingsApi.cpp`) (docs/15) |
| `app/src/Ptz.*`, `PtzManager.*`, `PtzView.*`, `PtzPositions.*`, `InputSettingsPtz.cpp`, `MonitorPtz.*`, `PtzPicture.*`, `InputSettingsPtzPicture.cpp`, `SelfTestPtz.cpp` | câmeras PTZ: VISCA over IP/UDP/TCP em thread própria e NDI PTZ; posições salvas numa lista da câmera (foto + posição; painel PTZ Positions ao lado de List/Audio Mixer, solta/prende/fecha, aberto por Manage; no ar só move com "Move even when on air"; entradas de posição antigas viram lista ao abrir); página PTZ; API PTZ*; mover/zoom com o mouse no Preview/PGM; aba PTZ Picture (exposição, cor, nitidez, ruído por VISCA) (docs/26) |
| `app/src/PtzBridge*.cpp/.hpp`, `SettingsPtzBridge.cpp`, `AddInputPtz.cpp` | ptzBridge: as PTZ da rede local no endereço ZeroTier do computador; rede em thread própria, busca em outra; Add Input > SRT PTZ Camera do outro lado acha as câmeras (desta rede e das pontes, pelo aviso do obsMix Link), cria a entrada SRT (800 ms pela ponte) ou RTSP e liga a PTZ sozinha nas portas da ponte (docs/49) |
| `app/src/Shortcuts.*`, `ShortcutsWindow.*`, `ShortcutEditor.*`, `ShortcutActions.*` (as ações do atalho), `ShortcutsLook.*`, `Midi.*`, `DeckPictures.*`, `SelfTestShortcuts.cpp`, `third_party/rtmidi` | atalhos configuráveis (botão de grade → Shortcuts...; lista com tecla desenhada e editor em 3 passos "When I use / obsMix does / On"): um campo só para tecla, MIDI ou tecla do Stream Deck (`/api/streamdeck`), com Press ou Release (segurar para falar) → função da API com Input/Value/Description, várias teclas no mesmo atalho (+ Add another key), várias ações em ordem na mesma tecla (+ Add another action), salvos no preset; não disparam enquanto se digita; a tecla do Stream Deck pode mostrar a imagem ao vivo do input com o tally como borda (`DeckPictures`) (docs/27) |
| `streamdeck/com.obsmix.control.sdPlugin` | plugin do obsMix para o Stream Deck (Node, sem dependências): ação Shortcut (o que faz se escolhe no obsMix, título e tally vindos dele) e ação Function (função da API escolhida no Stream Deck), tally vermelho/verde (docs/27) |
| `app/src/AddInputRtsp.cpp`, `RtspSource.*`, `Onvif.*`, `SelfTestRtsp.cpp`, `scripts/rtsp-test-server.py` | câmera IP por RTSP: fonte própria `obsmix_rtsp` (FFmpeg, thread própria, baixo atraso, GPU D3D11VA/VA-API, som, reconecta sozinha; tempo pelo `NetClock`, que segue o menor atraso recente e não acumula atraso, `OBSMIX_SELFTEST_ONLY=netclock`), `InputType::Rtsp`; busca de câmeras ONVIF própria; servidor RTSP de teste para o selftest (docs/28) |
| `app/src/EngineExternal.cpp`, `MainWindowExternal.cpp`, `AddInputDesktop.cpp` | External (câmera virtual do OBS, Blackmagic DeckLink) e captura de tela/janela (`InputType::Screen`/`Window`) (docs/29) |
| `app/src/SafeAreas.*`, `Scopes.*`, `MainWindowProgramView.cpp` | sobre o Preview/PGM: safe areas (EBU/SMPTE, 80/90 %, grades, Square, Vertical 9:16) e forma de onda/vectorscópio (cópia pequena lida um ciclo depois, gráfico em thread própria), nunca na saída; engrenagem do PGM escolhe o que ele mostra (docs/30) |
| `app/src/Raffle.*`, `RaffleSource.*`, `RafflePictures.*`, `RaffleWheel.*`, `EngineRaffle.cpp`, `RaffleWindow.*`, `AddInputRaffle.cpp`, `SelfTestRaffle.cpp` | Raffle (sorteio): entrada `obsmix_raffle` (números de um intervalo ou nomes; estilo Shuffle, 5 s embaralhando, ou Wheel, roleta girando 5/8/12 s; confetes; desenho em thread própria), janela Raffle à parte, Add Input > Raffle, API RaffleDraw/RaffleReset; `OBSMIX_SELFTEST_ONLY=raffle` roda só essas verificações (também `caption`, `call`, `output`, `rtsp`) (docs/32) |
| `app/src/CaptionSource.*`, `SelfTestCaption.cpp` | Show Caption: o nome da entrada (List: o vídeo atual, sem extensão) numa caixa arredondada embaixo da imagem dela, fonte `obsmix_caption` no topo da cena da entrada (docs/33) |
| `app/src/RtspServer.*`, `RtspOutput.*` | saída RTSP: servidor RTSP próprio (thread própria, UDP e TCP, vários receptores, RTCP SR) e um encoder NVENC de baixa latência por Output; `rtsp://IP:8554/outputN` (docs/34) |
| `app/src/InputTriggers.*`, `InputSettingsTriggers.cpp` | Triggers do input (⚙ > Triggers): OnTransitionIn/Out, OnCompletion, OnOverlayNIn/Out → função da API com Input/Value/Delay; `Engine::inputEvent`; funções de bus na API (BusXSendToMaster...) (docs/35) |
| `app/src/EngineSlides.cpp`, `SlidesConverter.*`, `SlidesWeb.*`, `SelfTestSlides.cpp` | PowerPoint: `InputType::Slides` (.pptx/.odp/PDF → PNG por slide com LibreOffice + pdftoppm numa thread, cache; slideshow das Photos à mão), API NextSlide/PreviousSlide/SelectSlide..., página do celular `http://IP:8088/slides` (docs/37) |
| `app/src/VideoEncoders.*` | encoder H.264 de todas as saídas: NVENC → Intel/AMD (Linux VA-API; Windows Quick Sync, AMF) → x264; `OBSMIX_ENCODER` força o começo da lista (docs/31) |
| `app/src/TransitionEffects.*`, `ShaderTransitions.*`, `EngineTransitions.cpp`, `SelfTestTransitions.cpp` | efeitos de transição: catálogo (OBS: Fade, Cut, Wipe com 29 desenhos, Slide/Swipe 4 direções, Fade to Black, Stinger 1–4 do projeto (vídeo ou título `.gtzip`/`.obstitle`, `obsmix_gt_stinger`) com ponto de corte; próprios por shader: Zoom, Cross Zoom, Fly, Fly Rotate, Merge, Cube, Cube Zoom), menu de cada botão, API `Function=<efeito>&Duration=` e `Stinger1..4`; Merge leva o mesmo input da posição antiga à nova (docs/36) |
| `app/src/EngineListTransition.cpp`, `ListTransitionDialog.*`, `ListFader.*`, `Stinger.*`, `SelfTestListTransition.cpp` | troca de item da List em Cut, Fade ou Stinger (docs/07); `Stinger`: canal acima de todas as layers e overlays, e a transição Stinger dos botões (docs/36); `OBSMIX_SELFTEST_ONLY=listtransition` |
| `app/src/EngineDecodeSize.cpp`, `SelfTestDecodeSize.cpp` | cada vídeo no ar decodificado no tamanho em que aparece (Wipe, layers): o player reduz na GPU antes da cópia (patch 0033, `scale_cuda`, só onde o FFmpeg tem: Linux com NVIDIA); quadro que o projeto não mostra não é copiado (patch 0032, `OBSMIX_DECODE_ALL=1` desliga); `OBSMIX_SELFTEST_ONLY=decodesize` (docs/07) |
| `app/src/EngineListSync.cpp`, `SelfTestListSync.cpp` | List feita de pasta acompanha a pasta (Sync with Folder): arquivo novo entra no fim quando inteiro, apagado sai; leitura em thread a cada 3 s; `OBSMIX_SELFTEST_ONLY=listsync` (docs/07) |
| `app/src/SelfTestAudioBuffer.cpp` | um player ou input ao vivo que engasga e as trocas da List não atrasam o som de tudo (patches 0028, 0031, docs/07); `OBSMIX_SELFTEST_ONLY=audiobuffer` |
| `app/src/StingerDialog.*`, `VideoFrames.*` | janela do Stinger: o quadro do vídeo (ou do título, aberto e desenhado em thread) no ponto de corte (ms), Previous/Next frame, Remove, imagens do título trocadas ou ligadas a Data Source; `VideoFrames` lê quadros de um vídeo em thread própria (docs/36) |
| `app/src/WipeDeckWindow.*`, `EngineWipe.cpp`, `SelfTestWipe.cpp` | Wipe Deck (botão embaixo): vídeos das Lists do projeto em miniaturas, escolher de 2 a 8 e Create faz um input novo com eles lado a lado em loop (layers com Assets, layouts de `LayerLayouts`); `OBSMIX_SELFTEST_ONLY=wipe` (docs/45) |
| `app/src/Language.*`, `app/resources/i18n/pt-BR.json`, `scripts/i18n-check.py` | idioma do app: inglês (base, os `tr()` do código) ou português (Brasil) em Settings > Display, vale ao reabrir; tradutor próprio lendo o JSON inglês → tradução; termos de corte (Cut, Fade, Wipe...) ficam em inglês; texto novo: tradução no JSON e `i18n-check.py` (docs/46) |
| `app/src/OutputInput.*`, `SelfTestOutput.cpp` | input Output: o PGM como input (setinha do Add Input > Output), cópia da textura principal uma vez por quadro; no ar segura a última imagem (docs/39) |
| `app/src/Scripts.*`, `ScriptRun.*`, `ScriptsPanel.*`, `ScriptEditor.*`, `ScriptComplete.*` (sugestões), `NumberText.*`, `SelfTestScripts.cpp`, `third_party/quickjs` | scripts em JavaScript (Settings > Scripting): cada um na sua thread, chamadas à API feitas na thread da interface, salvos no preset; Test roda sem fazer nada (`ApiFunctions::check`) e diz o erro e a linha; API ScriptStart/ScriptStop/ScriptStopAll/ScriptStartDynamic; `SetText` com `+=10`/`-=10` mantém o formato do número; `OBSMIX_SELFTEST_ONLY=scripts` (docs/40) |
| `app/src/Link.*`, `EngineLink.cpp`, `AddInputLink.cpp`, `SrtStatsWindow.*`, `SelfTestLink.cpp` | obsMix Link: obsMix na mesma rede (ZeroTier/local) se acham por broadcast UDP 29799; Add Input > obsMix Connect recebe um Output + Master/bus do outro por SRT (latência 800), feed ligado pelo `/api/link` enquanto pedido; LINK em cima (verde/laranja/vermelho) e janela SRT Connections com a rede de cada SRT (`SrtLink::reports`); `OBSMIX_SELFTEST_ONLY=link` (docs/42) |
| `app/src/Updater.*`, `UpdateWindow.*`, `SupportWindow.*` (Apoie o obsMix: PIX e PayPal vindos do manifesto, nunca no repositório), `Version.hpp`, `CHANGELOG.md`, `scripts/release.ps1`, `scripts/linux-release.sh`, `linux-package.sh`, `linux-installer.sh` | versões e atualização (Windows e Linux, versão única; no Linux um `.run` que instala em `~/obsmix` e o app atualiza sozinho): `OBSMIX_VERSION`/`OBSMIX_BUILD` sobem a cada publicação; manifesto no Dropbox (endereço em `update-url.txt` do instalador, links em `scripts/release.local.json` fora do git); UPDATE em cima, download em thread com SHA-256, instala em silêncio e reabre (docs/43) |
| `app/src/SelfTestFormats.cpp`, `scripts/make-format-samples.py` | formatos de vídeo: um vídeo curto de cada, tocado no teste (`OBSMIX_SELFTEST_ONLY=formats`, pasta em `OBSMIX_SELFTEST_FORMATS`); HDR, vídeo de celular em pé, `.ts` (docs/41) |
| `app/controller/`, `NdiLoad.*`, `ApiFunctions::functionsJson` | obsMix Controller: programa à parte (sem libobs) com página de widgets que controla o obsMix pela API, sempre sincronizado (`/api` a cada 250 ms, `/api/functions`); retornos NDI/SRT/RTSP (`Receiver`, thread própria, reaproveita `NdiLoad`/`SrtLink`); Stream Deck pela porta 8098 e ação "obsMix Controller" do plugin (docs/44) |
| `app/src/PluginApi.hpp`, `Plugins.*`, `app/plugins/`, `scripts/plugin-installer.ps1/.iss` | plugins: recursos à parte em `obsmix-plugins/`, ao lado de `bin` (a atualização do obsMix troca `bin` inteira e os deixa) (aba ao lado de List/Audio Mixer, funções da API, JSON em `/api/plugin/<nome>`), Settings > Plugins, instalador próprio de cada um, fora do instalador do obsMix (docs/47); `PluginShortcuts.*`: atalhos próprios de cada plugin, à parte dos do obsMix, com as mesmas teclas (teclado, MIDI, Stream Deck); `plugins/gado`: Leilão de Gado, cadastro de leilões/telefones/lotes, lance, @, R$/kg, R$/@, JSON da operação e dos telefones para o GC, ENTRAR/TIRAR GC grava cada lote como LOTE-ANIMAIS-PESO.mp4 numa List da pasta (docs/48); `EngineClip.cpp`: gravação de clipe ao lado da gravação principal e gravação do PGM sem overlays (`startCleanClip`, interface de plugin 3) |
| `docs/` | uma doc por etapa (02–48; **31 = levantamento para Linux/Debian**, ainda não testado) |
| `INSTALL-LINUX.md`, `scripts/linux-setup.sh` | instalar e terminar o porte no Linux (instruções para o agente de IA; script de montagem) |

## Compilar e rodar (Windows)
```powershell
# feche o obsmix.exe antes (ele trava as DLLs)
& "$env:LOCALAPPDATA\Microsoft\WinGet\Links\cmake.exe" --build obs-studio/build_x64 --config RelWithDebInfo --target obsmix
obs-studio\build_x64\rundir\RelWithDebInfo\bin\64bit\obsmix.exe --demo
```
Rodar a partir da pasta `bin\64bit` (diretório de trabalho), senão a libobs não acha os `.effect` e fecha. O `--demo` usa as saídas configuradas do usuário (NDI/SRT ligados vão ao ar com a demonstração). Sem `--demo`/`--selftest` ele reabre o projeto do usuário (`%APPDATA%\obsMix\obsMix\last.obsmix`); em testes com projeto próprio, guardar e devolver esse arquivo.
Log: `%APPDATA%\obsMix\obsMix\logs\` (o mais recente).

## Instalador do Windows
`.\scripts\windows-installer.ps1` (depois de compilar) gera `obs-studio\build_x64\installer\obsMix-<versão>-setup.exe`
(Inno Setup 6). Ele leva o app, a libobs e os plugins (sem `.pdb`), o runtime do Visual C++ e o poppler
(`bin\64bit\poppler`, onde a entrada PowerPoint procura primeiro). Também leva o LibreOffice e o plugin do Stream
Deck, que o instalador oferece como opções. O NDI não vai junto: quem usa instala o NDI Runtime.
O script também gera `com.obsmix.control.streamDeckPlugin` na mesma pasta: o plugin sozinho, que instala com dois cliques
no app do Stream Deck.
Precisa de `winget install JRSoftware.InnoSetup oschwartz10612.Poppler`.

## Compilar e rodar (Linux, Debian 13)
```bash
scripts/linux-build.sh                  # compila a árvore toda (obs-studio/build_ubuntu) e instala em ~/obsmix
scripts/obsmix-run.sh --demo            # roda de ~/obsmix/bin (LD_LIBRARY_PATH, NDI, NVIDIA no notebook híbrido)
scripts/linux-install-desktop.sh        # obsMix e obsMix Controller no menu do sistema (~/.local), abrem pelo obsmix-run.sh
scripts/obsmix-run.sh --selftest <vídeo1> <vídeo2> [foto]
scripts/linux-release.sh                # publica a versão Linux no Dropbox (depois de git pull, subir a versão e compilar; docs/43)
```
Máquina nova: `scripts/linux-setup.sh` — **instala todas as dependências de uma vez** (pacotes com sudo, OBS + patches, LibDataChannel, NDI, servidor da Video Call, build); dependência nova vai para esse script, nunca "instale à mão". Patches do OBS:
`scripts/obs-export-patches.sh`. Logs: `~/.local/share/obsMix/obsMix/logs/`. Wayland funciona pelo XWayland (o app
força `xcb`). Tela: `xdotool search --name '^obsMix 1\.'` e `import -window <id>` (só a janela do obsMix).
Estado e o que falta: `docs/31-linux.md`.

## Como testar (o que funcionou)
- **Tela**: capturar só a janela do obsMix (achar pela janela cujo título começa com "obsMix 1." — o título mostra versão, formato e preset; a janela do mixer solto também é do processo) e clicar por coordenadas físicas (DPI 1,29 nesta máquina).
- **Áudio sem ouvir**: gravar a saída Master num arquivo bruto (blocos `timestamp + amostras`) a partir de `AudioEngine::render` com um gancho temporário por variável de ambiente, e analisar com Python/numpy: continuidade dos timestamps, saltos amostra-a-amostra (estalos), silêncios. Foi assim que se achou e zerou os estalos (docs/07).
- **Sequências de mídia**: gancho temporário em `main.cpp` (variável de ambiente) que executa ações com `QTimer` e loga tempo/estado do player. **Remover os ganchos antes de commitar.**
- **Perfil à parte**: `OBSMIX_PROFILE=<nome>` usa configurações, projeto, logs e dados de plugin próprios
  (`obsMix-<nome>` em AppData e no registro), sem as saídas, chaves e projeto do operador: demonstrações e prints
  do site (`OBSMIX_PROFILE=site`).
- Vídeos reais do usuário para teste: caminho na memória local (tem "Ã": converter com `qEnvironmentVariable(...).toUtf8()`, não `qgetenv`).

## Riscos ao vivo (estado em 2026-11-11, ver docs/09)
- ✅ Foto grande travava o Output (medido: até 347 quadros perdidos) → resolvido com `obsmix_still` (0 perdidos).
- ✅ Operador não via quadros perdidos → barra de status "Drops: render / encode / saída".
- ✅ Sem testes automáticos → `--selftest`.
- ✅ `Engine.cpp`/`MainWindow.cpp` gigantes → divididos por assunto.
- ⚠️ Com o programa de referência aberto na mesma máquina: paradas ocasionais de ~300 ms da renderização e estalo intermitente no teste de áudio (também na versão anterior); causa não achada (docs/10).
- ✅ Troca de item de List perdia ~0,4 quadro (o player enviava a textura do quadro pausado fora da thread de vídeo; patch 0013) e o vídeo trocado fechava no tick (patch 0014): 0 quadros em 180 trocas; teste de estresse `scripts/stress-test.py` (docs/09). Não medido em disco de rede.
- ✅ Memória subindo com muitos vídeos (arenas do malloc): `mallopt(M_ARENA_MAX, 4)` no `main` (Linux).
- ✅ Inputs mudos saindo na gravação/stream/NDI: a mistura do encoder com escala na GPU (retorno da chamada) fazia a libobs percorrer a visão principal duas vezes e misturar tudo direto (patch 0016, docs/09).
- ✅ Salvar/abrir projeto (Preset) e recuperação após queda: o obsMix reabre como estava (autosave a cada mudança, `last.obsmix`); se travar ao reabrir, na próxima abre vazio (docs/11).
- Ao criar estado novo numa entrada/mixer que o operador configura, acrescentá-lo a `Engine::projectJson()`/`loadProject()`.
