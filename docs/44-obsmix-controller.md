# 44 — obsMix Controller

Programa à parte (`obsmix-controller.exe`, ao lado do `obsmix.exe`) para montar uma página de controles do obsMix
com widgets e operar por ela, em outro computador da rede ou na mesma máquina. Não usa a libobs: fala com o obsMix só
pela API (docs/15).

Código: `app/controller/` (alvo em `app/controller/controller.cmake`, incluído no fim do `app/CMakeLists.txt`).
Usa do app: `Theme`, `Icons`, `PageDialog`, `Widgets`, `FlowLayout`, `NdiLoad`, `SrtLink`.

Ícone próprio da mesma família do obsMix e do Title Operator (mesmo círculo escuro com anéis; laranja do Preview,
verde do Output, ponto vermelho de no ar), com três faders dentro (`app/controller/resources/controller-logo.svg`).
O `.ico` sai do SVG: `obsmix-controller.exe --write-icon app/controller/resources/controller.ico`.
Nenhum retorno vem pronto: o operador adiciona os que quiser (Add Widget > Return); os campos começam vazios.

## Qual obsMix (este computador, rede local, ZeroTier)

O botão em cima (`CONNECTED · <nome>` / `OFFLINE · <endereço>`) abre a janela **Connection**:

- **obsMix on the network**, por rede: THIS COMPUTER, depois cada rede deste computador (placa de rede ou ZeroTier,
  com o endereço dele nela) e os obsMix achados nela, ELSEWHERE (ouvidos fora dessas redes) e USED BEFORE. Duas
  formas de achar (`NetFinder`): o anúncio do obsMix Link (UDP 29799, a cada 2 s) e a **busca** ao abrir a janela
  (e em Search again): cada endereço de cada rede recebe uma batida TCP na porta da API (8088 e a digitada; 0,8 s,
  96 de cada vez) e quem responde é perguntado em `/api/link/info`. Assim aparece mesmo onde broadcast não passa
  (ZeroTier que bloqueia, VPN). Redes maiores que /22 (ZeroTier /16) são buscadas só no /24 deste computador.
  Placas virtuais do Windows (vEthernet: WSL/Hyper-V) e pontes do Docker ficam fora. Obsmix achado pela busca é
  perguntado de novo a cada 3 s (some 10 s depois de fechar). Uma linha por obsMix (pelo id): o desta máquina vira
  127.0.0.1. Clique preenche, duplo clique conecta.
- Endereços usados antes (até 8, `recentHosts`), em cinza: para uma ZeroTier que não deixa passar broadcast, basta
  digitar o IP ZeroTier uma vez.
- Endereço e porta digitados; **Connect** salva e passa a usar. A API do obsMix escuta em todas as placas (8088);
  no outro computador o firewall precisa deixar o obsMix entrar (o instalador cria a regra).

Testado: redes desta máquina listadas (Ethernet e ZeroTier); obsMix falso no WSL (só HTTP, sem anúncio) achado pela
busca em ~10 s; obsMix desta máquina listado uma vez; ligação pelo IP da rede local (CONNECTED); IP que não existe →
OFFLINE e a barra de baixo diz onde procurou. Não testado com um segundo computador nem pela ZeroTier.

## Qualidade da imagem dos retornos

A imagem é reduzida no tamanho real da tela do retorno, em pixels de verdade (com a escala do Windows, 125/150 %),
avisado pela própria tela quando muda de tamanho (antes o tamanho podia ficar o do começo, pequeno, e a imagem era
esticada: saía borrada e quadriculada mesmo com NDI em qualidade alta). Redução por média de área (`SWS_AREA`),
ampliação bicúbica; desenhada um para um (`setDevicePixelRatio`). Vale para NDI, SRT e RTSP. Medido com um NDI de
teste 1080p cheio de texto: texto de 24 px legível, antes borrado.

## Sincronismo (sempre igual ao obsMix)

- `Connection` lê `GET /api` (XML de estado) a cada 250 ms, sem empilhar pedidos; 3 falhas seguidas → OFFLINE em
  vermelho em cima, e volta sozinho.
- Ao conectar, lê `GET /api/functions` (novo no obsMix): as funções da API em grupos, com o que pedem (Input, Value) e o
  texto de ajuda. É dali que vem a lista de funções dos botões; nada fica escrito à mão no Controller.
- Toda lista de inputs (escolher input, widget Inputs, Video List) é refeita quando o estado muda: input ou vídeo
  adicionado/removido no obsMix aparece/some na hora. Input que sumiu continua escolhido, marcado
  "(not in obsMix now)", e volta a funcionar se aparecer de novo (referência pela chave, com o título como reserva).
- Depois de enviar uma função, o estado é lido de novo na hora.

## Widgets (Add Widget)

| Widget | O quê |
|---|---|
| Inputs | um botão por input do obsMix, com tally (vermelho no ar, verde no Preview), filtro; clique = Preview ou Cut |
| Video List | os vídeos de uma List: atual em verde, tempo/restante, Previous/Play/Next, Loop, Auto Next, filtro, duplo clique toca |
| Return (NDI / SRT / RTSP) | o retorno do obsMix (ou qualquer fonte) na tela, ver abaixo |
| Button | uma ou mais ações (função + input + valor + espera), acende com o tally de um input |
| Text | escreve num campo de título (Send ou enquanto digita) |
| Label | mostra o texto de um campo de título ou um texto fixo |
| Score | placar: +N / −N / Reset num campo |
| Timer | contagem regressiva, cronômetro ou relógio num campo; ações quando a contagem acaba |
| Text List | linhas (colunas por Tab ou `;`) enviadas aos campos de um título; Previous/Next, filtro, abre txt/csv |
| Volume | volume e Audio on/off do Master ou de um input |
| T-Bar | fader de transição (SetFader) |

Edit (cadeado em cima): no canto de cada widget, engrenagem (propriedades), duplicar e X (apagar); arrastar move, o canto redimensiona (grade de 10), duplo clique abre as propriedades, botão
direito duplica/remove; Delete e Ctrl+D. A página salva sozinha (`last.obsmixctl` em AppData, `QSaveFile` em thread)
e também como arquivo `.obsmixctl` (JSON) por New/Open/Save/Save As.

## Retornos (NDI, SRT, RTSP)

`Receiver` recebe e decodifica numa thread própria e reconecta sozinho quando o sinal cai (sem imagem por 3 s →
conecta de novo, 1 s entre tentativas). Imagem:

- no máximo 30 por segundo, tirando quadros **por contagem** (60 → um sim, um não), nunca pelo relógio: ritmo
  regular. Medido com NDI 1080p60 de teste: 30,1 imagens/s, intervalo 33 ms (máx. 38 ms);
- reduzida ao tamanho do widget com libswscale (bilinear) na thread de recepção; o NDI chega em UYVY (o mais barato
  para o runtime);
- só a imagem mais nova espera a interface (nunca uma fila de imagens velhas).

Reaproveita o que o obsMix já tem:

- **NDI**: o carregamento do runtime saiu do `Ndi.cpp` para `app/src/NdiLoad.cpp` (mesmo código nos dois programas,
  recepção por TCP no Windows); lista de fontes achadas na rede, atualizada sozinha; opção de qualidade menor.
- **SRT**: `SrtLink` (o mesmo das entradas SRT e do obsMix Link), caller ou listener, latência, senha; o MPEG-TS vai ao
  FFmpeg por AVIO próprio, como no `RtspSource`.
- **RTSP**: FFmpeg com as opções de baixo atraso da fonte RTSP. **Busca na rede** (`NetFinder`): o obsMix anuncia no
  broadcast do obsMix Link (UDP 29799, a cada 2 s) a porta RTSP e as saídas com RTSP ligado (`rtsp`, `rtspOutputs` em
  `Engine::linkInfo`); o Controller lista "Computador - Output N (o que mostra)" e um clique preenche o endereço.
  **Search cameras** procura câmeras IP por ONVIF (`Onvif.cpp`, a mesma busca do Add Input > RTSP).

**Som**: desligado sempre que a página abre; o botão **Sound off/on** embaixo da imagem (ou a tecla do Stream Deck,
ação "Sound on / off") liga para quem precisa ouvir de longe. Só decodifica o áudio enquanto ligado (no NDI o runtime
nem entrega o som). `AudioOut`: 48 kHz estéreo float, anel curto (no máximo 150 ms na fila, para não atrasar da
imagem), silêncio quando falta, `QAudioSink` (Qt Multimedia, copiado para junto do exe no Windows). Medido com o tom
do servidor RTSP de teste: 175 blocos seguidos sem falta.

**Janela solta (Pop out / Put back)**: o botão **Pop out** embaixo da imagem tira o retorno da página para uma janela
própria (vale para NDI, SRT e RTSP: é o mesmo widget), que se arrasta, aumenta e leva a outro monitor; **duplo clique**
na imagem põe em tela cheia no monitor onde ela está, **Esc** sai. O card fica com "In its own window" e o botão vira
**Put back**; fechar a janela (X) também prende de volta. A mesma imagem muda de lugar (não abre outra recepção). A
página guarda a janela (`popOut`: posição, tamanho, tela cheia) e a reabre solta no mesmo lugar; se aquele lugar não
está mais em nenhum monitor, abre ao lado do card.

O Controller não carrega a libobs: `app/controller/obs-shim/util/{base,platform}.h` dão `blog()` e `os_gettime_ns()`
ao código dividido. Assim ele também compila mesmo com o obsMix aberto (não copia as DLLs da libobs).

## Stream Deck

O Controller abre `http://127.0.0.1:8098/deck` (`DeckServer`): lista os widgets com o tally e as ações de cada um
(`/deck?press=<id>&action=<ação>`). O plugin do obsMix (docs/27) ganhou a ação **obsMix Controller**: na tecla se
escolhe o widget e o que ela faz; o título é o nome do widget e a cor segue o tally.

## Botão do Controller numa tecla do Stream Deck (Find)

Como os atalhos do obsMix: na tecla do Stream Deck vai a ação **obsMix Controller** com Widget em **Set in the
Controller (Find)**; no Controller, Properties do widget > **Stream Deck key** > **Find** e apertar a tecla. A tecla
passa a apertar aquele widget (a primeira ação dele), com o nome dele como título e a cor do tally. Uma tecla por
widget (ligar a outro tira do anterior); **Remove** desliga. Salvo na página (`"streamDeck": {key, label}` no
widget). Protocolo: tecla sem widget escolhido chama `/deck?key=<device:col,row>&label=...`; com Find esperando, o
Controller pega a tecla; senão roda o widget ligado; a resposta traz `"keys"` (tecla → widget) para o título. Ainda
dá para escolher o widget na própria tecla, como antes.

Testado (Stream Deck simulado, obsMix falso): botão Cut, Find, tecla 3 apertada → "Key 3 (Stream Deck)"; OK; tecla
de novo → título "Cut" e `Function=Cut` no obsMix; salvo na página. Não testado com Stream Deck de verdade.

## Abrir

Menu Iniciar (obsMix Controller), menu vermelho do obsMix (**obsMix Controller...**, `MainWindow::openController`:
o `obsmix-controller` ao lado do `obsmix`, processo à parte) ou atalho na área de trabalho (opção do instalador,
desmarcada).

## Página de exemplo: mesa de corte

**New > Example: switcher panel** monta uma página como um painel de corte: telas PREVIEW e PROGRAM (retornos NDI das
saídas 2 e 1 do obsMix, com o nome do computador dele; 600 x 400, a imagem em 16:9 entre as barras), fila PROGRAM
(CutDirect, acende só no ar) e fila PREVIEW (PreviewInput, acende só em Preview) com os botões 1-8, knobs de volume
(Master e inputs 1-3), T-Bar, CUT, FADE, REC/STR/FTB/FULL (vermelhos enquanto ligados) e F1-F4 livres. Tudo na grade
de 10 px (um widget tem no mínimo 80 x 60).

- **Input por número**: nas listas de input há "Number 1 (now: ...)" etc.: segue o input que tiver aquele número
  (chave `#N` na página), então os botões 1-8 continuam certos quando os inputs mudam.
- **Button > Lights**: em Preview e no ar / só no ar / só em Preview; **Red while**: gravando, transmitindo, FTB, tela
  cheia.
- **Without the box** (Properties de qualquer widget): sem a caixa e sem a barra do nome, só o controle na página (o
  Volume mostra o nome embaixo). Os botões do exemplo ficam com a caixa (a borda); knobs e T-Bar sem.
- **Volume > Style**: Fader ou Round knob (o knob do obsMix: arrastar para cima/baixo, Shift fino, roda do mouse).
- **T-Bar** desenhado como o do obsMix (trilho escuro, o percurso em roxo, alça clara); deitado quando o widget é mais
  largo que alto; arrasta pela distância, nunca pula para o clique; a roda do mouse não mexe.
- **Filtro nas listas de input e de função**: clicar na caixa seleciona o que está lá; digitar parte do nome (em
  qualquer lugar, maiúscula ou não) mostra só o que bate ("ptz" → H5 PTZ LEILOEIRO, H6 PTZ ASSESSOR; "input1" → as
  OverlayInput1...). Um texto que não é input volta ao escolhido ao sair. A setinha abre a lista inteira.
- **Hidden Inputs**: o Controller sempre lê os escondidos (`/api?Hidden=1`, H1, H2...); nas listas de input (ações,
  Light with, Volume...) vêm sempre, depois dos outros. O widget Inputs só os mostra com **Show the Hidden Inputs too**.
- **New** com uma página sem nome (a padrão) guarda a atual como `Untitled <data>.obsmixctl` antes (antes ela era
  apagada).

## Tecla do teclado

Properties de um widget que pode ser apertado (o mesmo que tem tecla no Stream Deck): **Keyboard key**, clicar e
apertar a tecla (F1-F12, letra, Ctrl + tecla). Aperta o widget (a primeira ação dele) enquanto a janela do Controller
está na frente; não enquanto se digita numa caixa de texto nem em Edit. Uma tecla por widget. Salvo na página
(`"keyboard"` no widget). Os atalhos completos (MIDI, várias ações) continuam no obsMix (docs/27).

## Instalador

Vai junto no instalador do Windows (atalho "obsMix Controller" no menu Iniciar, regra no firewall para os retornos).
O `windows-installer.ps1` copia o `obsmix-controller.exe` à parte: o filtro de cópias antigas (`obsmix-*.exe`) o
deixava de fora (achado em 2026-12-10, antes de qualquer versão publicada com o Controller). O plugin do Stream Deck
vai sempre (mesmo sem o app do Stream Deck instalado ainda); um app do Stream Deck aberto é fechado antes da cópia e
aberto de novo depois (`--runinbk`: ele só lê os plugins ao iniciar).
No Linux é instalado pelo `cmake --install` junto com o obsMix (não testado no Linux).

## Testado (2026-12-11, Windows): janela solta

- Retorno NDI: Pop out abre a janela com a imagem (960×540), o card mostra "In its own window"; duplo clique → tela
  cheia (2560×1600), Esc → volta; a página salva `popOut` e, reaberto o Controller, a janela volta solta no mesmo
  lugar; fechar a janela (X) devolve a imagem ao card e tira `popOut` da página.
- Não testado: levar a outro monitor (esta máquina tem um só).

## Testado (2026-12-10, Windows)

- Página com todos os widgets: tally, textos de título lidos ao vivo, Video List com os vídeos.
- Sincronismo: AddInput/RemoveInput no obsMix aparecem/somem no widget Inputs na hora.
- Text List mandando linha aos campos de um título; Timer pelo `/deck`; plugin com um Stream Deck simulado.
- Retorno RTSP (servidor de teste) e SRT (FFmpeg como listener): imagem; o SRT volta sozinho quando o envio para e
  recomeça.
- Retorno NDI com fonte de teste 1080p60 (barra andando): fluido, medido acima.
- Busca RTSP com um anúncio simulado de obsMix (saídas 1 e 4): lista, clique preenche, OK conecta.
- Som pelo RTSP de teste (medido sem tocar no alto-falante).
- **Não testado**: Search cameras com câmera ONVIF de verdade, anúncio de um obsMix real com RTSP ligado (só
  simulado), Stream Deck de verdade, Linux.
