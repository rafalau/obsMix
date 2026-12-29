# Etapa 27 — Atalhos configuráveis (Shortcuts), como no programa de referência

Pedido (2026-11-19): "atalhos configuráveis igual é no programa de referência... é possível atribuir atalho para
qualquer controle no app... no programa de referência se configura do zero".

## Como funciona

- **Menu vermelho (embaixo à direita) → Shortcuts...**: abre a lista (Key, Function, Input, Value),
  com Add, Edit (ou duplo clique), Remove e Close.
- A lista começa **vazia**: o operador atribui cada atalho.
- **Add / Edit**:
  - **Key**: aperte a tecla, com Ctrl / Shift / Alt se quiser;
  - **Function**: a lista de funções por grupo (Transition, Overlay, Playback, List / Photos, Audio,
    Title, Data Sources, Recording / Streaming, PTZ);
  - **Input**: nenhum, Preview, Output, ou um input. É guardado pela *key* do input, que não muda
    se a numeração mudar;
  - **Value**: o volume, o número do item, o texto...;
  - **Description** (opcional): uma nota do operador para organizar ("Lance – leilão"), mostrada na
    lista;
  - **Test** roda o atalho na hora.
- **As funções são as da API** (`ApiFunctions::run`, docs/15). O atalho faz exatamente o que o
  `Function=` do programa de referência faz: Cut, Fade, OverlayInput1, Play, NextItem, SetVolume,
  StartStopRecording, PTZMoveUp...
- **Uma tecla, um atalho:** atribuir uma tecla já usada pergunta se substitui.
- **Onde vale:** em todo o app (janela principal, painéis soltos, saídas em tela cheia), menos:
  - enquanto se digita numa caixa de texto ou número (um "1" no texto de um título não corta);
  - com um diálogo modal aberto;
  - no Title Designer, que tem os próprios atalhos.
- **Salvo com o projeto**, por preset como no programa de referência (`"ui"."shortcuts"`): New começa sem atalhos,
  abrir um preset traz os dele.
- Cada atalho usado vai para o log: `[obsMix shortcut] F9 PreviewInput: ...`.

Código: `Shortcuts.*` (lista, janelas, filtro de teclas do app),
`ApiFunctions::functionGroups()`.

## Testado

- Selftest "atalhos: tecla roda a função, não enquanto digita, salvo no projeto":
  - F9 → PreviewInput de um input muda o Preview;
  - com o foco numa caixa de texto, F9 não faz nada;
  - a lista lida de volta do JSON fica igual.
- Duas rodadas completas: 103 PASS. A primeira teve 1 estalo e um salto de buffer de 256 ms de uma
  fonte de vídeo, durante um engasgo da máquina (memória baixa); a segunda passou inteira.
- No app (`--demo`): a janela Shortcuts abre vazia pelo menu vermelho e o Add mostra o editor
  (Key, Function, Input, Value, Test).

## Não testado / fica para depois

- Atribuir e usar atalhos na mão, pela janela (o teste usou a mesma lista por código).
- O que o programa de referência também tem e ainda não há aqui: "trigger on key up", controladores MIDI / X-keys,
  importar / exportar a lista, funções da interface que não estão na API (tela cheia, Title
  Designer...).

## Plugin do Stream Deck (2026-11-19)

Pedido: "compatibilidade com Stream Deck... o plugin você deve criar para integração ao obsMix".

**Plugin próprio:** `streamdeck/com.obsmix.control.sdPlugin`.
- Formato atual do SDK da Elgato: Node.js, sem dependências.
- O Stream Deck (7.6 aqui) baixa o Node 20 sozinho.

**Ação "obsMix Function"** (categoria obsMix no Stream Deck):
- Cada botão tem **Function**, **Input**, **Value**, **Tally** e o endereço do obsMix (host e
  porta, padrão 127.0.0.1:8088).
- **Apertar** manda `http://host:porta/api/?Function=..&Input=..&Value=..`: a mesma API do programa de referência
  (docs/15), então toda função dos atalhos vale aqui.
- **Tally:** com um input escolhido, o botão fica **vermelho** com o input no ar (Output ou
  Overlay) e **verde** no Preview. O estado é lido a cada 300 ms, uma vez por obsMix.
- **Configuração:**
  - o plugin lê a lista de inputs do obsMix (o painel do Stream Deck não pode ler direto, por
    CORS);
  - "Refresh inputs" relê;
  - aparece "Connected: N inputs" ou "obsMix not found".
- Falha (obsMix fechado, função errada): o botão mostra o alerta do Stream Deck.
- Log do plugin: `obsmix-plugin.log` na pasta do plugin.

**Instalar:** copiar a pasta para `%APPDATA%\Elgato\StreamDeck\Plugins\` e reiniciar o app do
Stream Deck. Feito nesta máquina: o log do Stream Deck mostra
"[com.obsmix.control] Plugin connected".

**Atenção, programa de referência aberto na mesma máquina:** a porta 8088 fica com ele, e um botão em 8088 falaria
com o programa de referência. Nesse caso, mudar a porta em obsMix (Settings > Web Controller / API) e no campo
"obsMix" do botão.

**Testado** (Stream Deck simulado em Python, obsMix `--demo` na porta 8188):
- registro do plugin;
- botão escuro ao aparecer;
- apertar = "PreviewInput 3" no log do obsMix, e o botão ficou verde;
- lista de inputs enviada ao painel;
- depois de um Cut, o botão ficou vermelho.

**Não testado:** apertar um botão físico do Stream Deck (falta configurar um botão no app do
Stream Deck).

## Controlador MIDI (2026-11-19)

Pedido: "compatibilidade com dispositivo MIDI... controlador".

- Cada atalho pode ter uma **tecla**, um **controle MIDI** ou os dois. Coluna "MIDI" na lista.
- No editor: **MIDI → Learn**. O obsMix escuta todos os controladores; você aperta o botão ou mexe
  o fader / knob, e ele grava a porta, o tipo (Note ou Control), o canal e o número. **Clear** tira.
- **Botão (note on):** roda a função.
- **Fader / knob (control change):**
  - em **SetVolume / SetMasterVolume / SetFader** com Value vazio, a posição do fader é o valor
    (0–100; SetFader 0–255): o fader do controlador vira o volume;
  - em qualquer outra função, funciona como botão: roda ao passar da metade para cima.
- **Só os controladores usados ficam abertos.** No Windows, um dispositivo MIDI só pode ser aberto
  por um programa de cada vez; assim os outros ficam livres para o programa de referência ou outro app.
  - O Learn abre todos só enquanto escuta.
  - Um controlador ocupado por outro programa é tentado de novo a cada 3 s (aviso uma vez no log).
  - Controlador plugado depois é achado sozinho.
- Biblioteca: **RtMidi 6.0.0** (MIT), código em `app/third_party/rtmidi`, compilado junto: WinMM
  no Windows, ALSA no Linux, CoreMIDI no macOS. Código: `Midi.*`.
- Salvo com o atalho no preset (`"midi": {port, kind, channel, number}`).
- Fader movendo não escreve no log a cada passo; botão sim (`[obsMix shortcut] ... Note 60 ch 1 (...)`).

**Testado:** compila e roda; o selftest tem a verificação "atalhos: botão e fader de controlador
MIDI", por portas de loopback.

**Não testado:**
- Nesta máquina o Windows não mostra nenhuma porta MIDI aos programas: as de loopback do serviço
  MIDI 2.0 não aparecem. O teste foi **pulado** (SKIP).
- Precisa ser testado com o controlador do usuário plugado: Learn de um botão e de um fader.

## Espera depois de seek: 0,5 s de novo (2026-11-19)

- Na mudança da troca da List (docs/07), a espera por estabilização tinha caído de 0,5 s para
  0,2 s para tudo.
- Depois disso, "áudio sem estalos" falhou em 4 de ~14 rodadas, quase sempre logo após um seek ou
  restart.
- Agora: 0,2 s só na troca da List para outro arquivo; seek e restart voltam a 0,5 s.
- Medido:
  - 3 rodadas: 2 sem estalo, 1 com um estalo no início de um arrasto da barra (caminho que cala na
    hora, igual a antes);
  - com o comportamento antigo do mixer, 2 rodadas sem estalo nesse teste, mas o estalo antigo da
    troca da List apareceu em 1.
- A máquina teve saltos de buffer de ~300 ms em algumas rodadas (memória baixa). Fica em
  observação: se o operador ouvir estalo ao arrastar a barra, voltar aqui.

### Correções do plugin (2026-11-19, depois do uso pelo usuário)

**O vermelho não aparecia.**
- Os botões do usuário eram "Cut" com Input = Preview ("0"). O tally só reconhecia um input pelo
  número, nome ou key; "0" e "-1" não batiam com nenhum, e o botão ficava escuro.
- Agora Preview e Output seguem o input que está neles. Um botão de input específico (ex.: "Cut /
  CAMERA 1") fica vermelho com ele no ar e verde no Preview.
- As cores vão em **PNG** (`imgs/tally-*.png`), e não em SVG, que o Stream Deck pode não desenhar.
- Testado (Stream Deck simulado, só lendo o obsMix do usuário): botão "Output" vermelho e
  "Preview" verde.

**A lista de funções não rolava.**
- Era uma caixa com sugestões (datalist).
- Agora é uma **lista de escolha com rolagem, agrupada** (Transition, Overlay, Playback...).
- Uma função digitada antes que não esteja na lista continua escolhida.

Plugin atualizado no Stream Deck e o app reiniciado: "Plugin connected".

**Não testado:** com os botões físicos.

**Ainda não ficava vermelho (o usuário: "ficou verde mas se coloco no ar não fica vermelho").**
- O botão era "Cut / Preview". O que está no Preview muda a cada corte, então o botão seguia o
  novo Preview e ficava verde de novo.
- Agora botões com Preview / Output **não acendem**: não têm um input próprio.
- O tally é de um botão com **input específico**, como no programa de referência (PreviewInput / CutDirect / Cut com
  CAMERA 1...). O painel do botão explica isso.
- Testado só lendo o obsMix do usuário: botão do input 18 (no ar) vermelho, do 14 (Preview) verde,
  do 1 apagado.

### Hidden Inputs no plugin do Windows (2026-12-08, versão 1.0.1)

- O plugin lê o estado com `?Hidden=1`, como o do Linux: na ação **obsMix Function**, a lista de Input mostra também as
  entradas ocultas (H1, H2..., depois das outras), com tally, inclusive em overlay. Funções `HideInput` e `ShowInput` na lista.
- Testado (Stream Deck simulado, só lendo um obsMix com 11 ocultas): as 11 na lista; oculta no Preview verde; o input no
  ar e o do overlay vermelhos. Não testado: oculta em overlay, apertar a tecla física.

## Várias ações na mesma tecla (2026-12-08)

Pedido: definir a tecla, escolher a função e ir somando outras ("cut input X, bus X no Master, mute mic 1").

- No editor, cada ação é uma linha: a função (select com busca dentro, `FunctionSelect`), o Input e o Value, só os que a
  função usa, e embaixo o que ela faz. **+ Add another action** soma uma linha; com mais de uma, **Up** / **Down** /
  **Remove**. (A lista grande de funções sempre aberta confundia; trocada por select em 2026-12-09, a pedido.)
- Ao usar a tecla, todas rodam na ordem; uma que falha não impede as outras (vai para o log). Try it now roda todas.
- Com um fader MIDI, as funções de volume sem Value seguem o fader; as outras rodam como botão.
- Tecla do Stream Deck: nome, tally e imagem vêm da primeira ação que tem um input próprio; "+2" diz quantas há a mais
  (a Note, se houver, é o nome).
- No preset: `"then": [{function, input, value}]` no atalho; os atalhos antigos abrem iguais.
- Plugin do Stream Deck 1.0.2: os espaços iam como `+` ("Key+3+(Stream+Deck)", e também num texto do Value); agora `%20`.
- Código: `Shortcut::actions()`, `ShortcutActions.*`. Selftest (grupo `shortcuts`): quatro ações numa tecla do Stream
  Deck com uma que falha no meio, volta do JSON, e mais uma somada pelo editor. Usado pelo operador com uma tecla
  do Stream Deck (Cut + BusXSendToMasterOn). Não testado: fader MIDI de verdade.

## Exportar e importar os atalhos (2026-12-17, pedido do usuário)

Pedido: "um botão para exportar as configurações" dos atalhos (o usuário monta um projeto novo para cada transmissão).

- Rodapé da página Shortcuts: **Import...** e **Export...** (Export apagado sem atalhos). Arquivo `.obsshortcuts`
  (JSON): `{"obsmix": "shortcuts", "version": 1, "shortcuts": [...], "inputs": {key: {name, number}}}`; os atalhos
  como o preset guarda, mais nome e número de cada input que eles usam.
- O input do atalho é guardado pela chave dele, que só vale no projeto onde foi criado. Ao importar, cada input é achado
  pela chave, senão pelo nome, senão pelo número; não achado fica "(input removed)" (dá para trocar no Edit).
- Importar **substitui** os atalhos do preset (pergunta antes, se houver algum). Arquivo gravado e lido numa thread;
  a pasta fica lembrada (`shortcuts/dir`). Aviso flutuante "N shortcuts exported/imported".
- Código: `exportShortcuts` / `importShortcuts` em `ShortcutsWindow.cpp`. Selftest (grupo `shortcuts`): exporta,
  troca a chave do input (outro projeto) e importa, achando pelo nome e, com o nome trocado, pelo número; arquivo que
  não é de atalhos é recusado. Visto na tela; a janela de escolher arquivo não foi clicada no teste.

## Stream Deck no Linux: StreamController (2026-11-29)

O programa da Elgato não existe no Linux. Lá o Stream Deck roda no **StreamController** (Flathub,
`com.core447.StreamController`), e o obsMix tem um plugin próprio para ele em `streamdeck/streamcontroller/`.

- **Instalar**: `streamdeck/streamcontroller/install.sh` copia o plugin para
  `~/.var/app/com.core447.StreamController/data/plugins/com_obsmix_Control`; depois é preciso reiniciar o
  StreamController.
- **Acesso ao aparelho sem root**: uma regra udev em `/etc/udev/rules.d/60-streamdeck.rules`, para o fabricante
  `0fd9` (usb e hidraw, `TAG+="uaccess"`).
- **Ação "obsMix Function"**:
  - Function: lista com busca (`functions.json`, tirada de `ApiFunctions::functionGroups`);
  - Input: os inputs do obsMix, lidos na hora;
  - Value;
  - Tally: vermelho no ar, verde no Preview;
  - endereço (host:port, padrão 127.0.0.1:8088).
- **Ação "obsMix Push to Talk"**:
  - segurar a tecla roda `AudioOn` no input; soltar roda `AudioOff`;
  - a tecla mostra um microfone: branco em fundo vermelho com o som ligado, cinza e riscado com ele desligado;
  - o estado vem do `muted` do XML do obsMix, então mostra o que está de fato no obsMix.
- **Estado**: uma thread lê o XML do obsMix a cada 300 ms para todas as teclas.
- **Hidden Inputs** (2026-12-07): o plugin lê o estado com `?Hidden=1`. As entradas ocultas aparecem na lista de Input
  (H1, H2..., depois das outras) e têm tally e estado do microfone como as demais. Antes elas não apareciam, e uma tecla
  de Push to Talk num microfone oculto não acompanhava o som. Funções `HideInput` e `ShowInput` na lista.
- **Testado**: o plugin carrega no StreamController 1.5.0-beta.16; a leitura do estado acha os inputs; os ícones
  são desenhados. Não testado: apertar a tecla física.

## Ligar e desligar um atalho (2026-12-29)

- Cada linha da lista tem **On**: desligado, o atalho fica guardado (tecla e ações) e não faz nada até ser ligado de
  novo. Salvo no preset e no arquivo exportado (`"enabled": false`).
- A regra continua: **uma tecla, um atalho**; os atalhos do obsMix e os de cada plugin não se misturam.
- Ação `PTZMoveToVirtualInputPosition`: uma caixa só com todas as posições salvas (câmera · posição), com busca.
