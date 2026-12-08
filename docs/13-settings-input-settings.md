# Etapa 13 — Settings, Input Settings, Audio Settings; Clonar entrada

Pedido: "a parte de settings também prefiro... configuração dos canais de áudio no Audio Mixer mais parecido com o programa de referência... configuração de áudio, bus, se clicar na engrenagem do input também... implementando o que temos atualmente e com o tempo vamos inserindo funcionalidades... quero a opção de clonar input também".

Referência: no programa de referência do usuário foram vistas as páginas do **Settings** (Display, Outputs, Options, Recording, Audio, Audio Outputs, About). A janela foi fechada com Cancel, sem nada alterado.
- Abrir o Input Settings no programa de referência foi bloqueado pelo modo automático, então nada foi aberto além do Settings.
- Input Settings e Audio Settings seguem os textos das telas do programa de referência.

## Visual comum (`PageDialog`)

- Todas essas janelas e o Input Select (Add Input) usam a mesma base:
  - menu à esquerda, página à direita com rótulos alinhados à direita (os principais em negrito), rodapé com os botões — a disposição do programa de referência;
  - visual moderno escuro (pedido do usuário: "deixar mais moderno o layout só"), combinando com a janela principal:
    cantos arredondados, item escolhido do menu com faixa azul, foco dos campos em azul (#3B8EF0),
    botão principal (OK/Close, o `default`) em azul;
  - checkbox, setas das listas e dos campos numéricos são SVGs em `app/resources/` (`check.svg`, `chevron*.svg`, no `obsmix.qrc`):
    no Qt, estilizar o indicador apaga o desenho nativo, então o ícone precisa vir de um arquivo.
  - Todas as cores ficam só no `StyleSheet` de `PageDialog.cpp`.
- `FormPage` monta as páginas no formato rótulo + campo.

## Uma janela só, que não prende a principal (`AppWindow`, 2026-12-08)

Pedido: a janela minimizada sumia, e as de configuração prendiam a principal ("às vezes preciso correr, cortar").

- **Uma janela extra por vez**: abrir outra opção põe a nova no lugar da anterior, que fecha. A de OK/Cancel fecha como
  Cancel (o que não teve OK se perde); Input Settings e Audio Settings já aplicam na hora.
- A janela é independente (sem "dono" no sistema): botão na barra de tarefas, minimizar e maximizar, vai para trás ao
  clicar na principal, que nunca fica bloqueada. Pedir a mesma janela de novo a traz de volta, mesmo minimizada.
- Ficam ao lado, sem contar como a janela extra: Title Designer (pode ter trabalho não salvo) e List/Mixer/PTZ soltos.
- Continuam prendendo: perguntas (fechar, parar transmissão), escolher arquivo ou cor, Open Preset, duração da transição.
  As janelas de dentro do Settings e do Input Settings (ajustes de um Output, gatilho, atalho) prendem só a delas.
- Atalhos: com uma janela de configuração em foco valem as teclas F e as combinações com Ctrl/Alt. As outras teclas são dela.
- Janela nova: `AppWindow::show`, ou `AppWindow::showDialog` com `new` (nunca `exec()` na pilha, salvo perguntas). Ela
  precisa fechar quando o input dela é fechado. O OK do Settings grava dispositivos, buses e pasta só se mudaram ali.
- Selftest: `OBSMIX_SELFTEST_ONLY=windows`.
- Em aberto: a interface parou 18 s e 12 s em duas rodadas desse teste, e não se repetiu em mais de 25; causa não achada.

## Settings (botão Settings no topo)

- **Display**:
  - **Master Frame Rate** (23.976, 24, 25, 29.97, 30, 50, 59.94, 60) e **Output Size** (lista: 4K, QHD, Full HD, HD,
    SD, PAL, NTSC, vertical 1080x1920 / 720x1280, quadrado, 4:5 — ou digitar LARGURAxALTURA):
    é o formato do Program, da gravação e do streaming.
    - Aplicado ao dar OK, ao vivo (`Engine::setVideoFormat` → `obs_reset_video`; a imagem para por um instante) e
      lembrado para a próxima vez (`video/*` nas configurações). Bloqueado enquanto grava ou transmite.
    - Na troca, os codificadores guardados são descartados (estão presos à saída de vídeo antiga), cada entrada é
      reajustada à tela e Colour/FTB passam a preencher o novo tamanho.
    - **Cuidado (libobs)**: a posição das camadas é guardada relativa à proporção da tela; sem repor a origem,
      16:9 → vertical jogava a imagem para fora (tudo preto) e vertical → 16:9 deslocava para o lado.
      O `--selftest` verifica isso ("formato de saída").
    - Barra de status: "1080p29,97" para 16:9; outros formatos mostram o tamanho todo ("1080x1920p59,94").
    - Barra de título da janela: `obsMix 0.1 - 1080p29,97 (1920x1080) - preset.obsmix`
      (`MainWindow::updateTitle`, atualiza ao trocar o formato ou o preset).
    - Testado: 720p59,94, 1080x1920, 1080x1080, 4K, volta a 1080p; gravação conferida em 1080x1920 e 1080x1080.
  - **Fullscreen**: em qual monitor, a mesma escolha do ▾ ao lado de Fullscreen.
- **Recording**: Default Folder for Recordings (formato e qualidade continuam no ⚙ do Record).
- **Audio**: Automatically Mix Audio, Fade To Black includes Audio.
- **Audio Outputs**:
  - Master Output e Headphones;
  - barramentos A–G: dispositivo, ligado, nome e "To Master";
  - Default Bus for New Inputs (padrão **None**: input novo entra sem bus e com o Audio desligado, docs/12);
  - Always show all Bus buttons in Audio Mixer.
- **About**: versões (libobs, Qt, NDI, placa de vídeo).
- **OK aplica e Cancel descarta**.
- O ⚙ do Master/A–G no Audio Mixer abre o Settings direto em Audio Outputs. Antes abria uma janela própria, que foi removida.
- Não implementado, por isso fora do menu: Outputs/NDI/OMT/SRT, Options, Performance, Decoders, External Output, Web Controller, Tally Lights, Shortcuts, Activators, Scripting, Alerts.

## Input Settings (⚙ da entrada, ⚙ do Preview/Output, duplo clique na imagem da entrada, ou "Input Settings..." no clique direito)

- **Duplo clique na imagem da entrada** (pedido do usuário, 2026-11-19): o 1º clique põe no Preview, o 2º abre o Input Settings. Antes mandava para o Output (Quick Play). Testado no `--demo`: "Verde" foi para o Preview, o Output não mudou e abriu "Input Settings — 2 Verde".

- **General**:
  - Name e Category.
  - A fonte da entrada, conforme o tipo:
    - Video/Image: o arquivo, com **Change** (abre outro arquivo; Mark In/Out zeram; o nome acompanha se era o nome do arquivo);
    - List: **Edit Items**;
    - Web Browser: o endereço, com **Interact**;
    - Colour: o quadrado da cor para trocar;
    - NDI: o nome da fonte.
  - Resolution.
  - Automatically mix audio e o botão **Audio Settings**, só em entradas com som.
- **Close**: as mudanças valem na hora.
- O clique direito continua abrindo o menu rápido.
- **Position** e **Layers**: ver docs/16.
- Não implementado: Colour Adjust, Colour Key, Colour Correction, Effects, Triggers, Tally Lights, Advanced. (PTZ: docs/26.)

## Audio Settings (⚙ da entrada no Audio Mixer)

- **General**: Name, Gain + Reset, -20 dB Pad, Channel, Delay em milliseconds, Visible in Mixer; medidor Post ao lado.
- **Equaliser**: Enable EQ, 10 bandas, Reset.
- **Compressor**: Enable Compressor, Ratio, Threshold.
- **Noise Gate**: Enable Noise Gate, Threshold.
- **Bus Mixer**: Master e Bus A–G (os desligados aparecem cinza), Automatically mix audio, Solo.
- Tudo vale na hora; o rodapé tem só **Close**.

## Clonar entrada

- Clique direito → **Clonar entrada**: cria uma cópia logo depois da original.
- A cópia leva a mesma fonte, as configurações, os marks, os itens da List, a categoria e o canal do mixer (fader, barramentos, EQ...).
- `Engine::cloneInput` usa o mesmo JSON do projeto (`inputJson` / `inputFromJson`, separados de `projectJson` / `loadProject`), então tudo o que o projeto grava, o clone também copia.

## Testado (2026-11-11, `--demo`)

- **Na tela:** todas as páginas do Settings; Input Settings de um áudio (Ring05.wav) → Audio Settings (General, Equaliser, Bus Mixer); clique direito → Clonar entrada na entrada 2: apareceu "3 Verde" e as outras andaram uma casa.
- **Perdas de quadro:**
  - Numa primeira rodada, a barra mostrou Drops: render 440, sem causa identificada.
  - Repetindo toda a sequência (Settings em todas as páginas → Cancel, Input Settings → Audio Settings → Close, Clonar), deu 0/0/0.
  - Parado por 3 minutos: 0/0/0. Os 440 da primeira rodada não se repetiram; a causa não foi encontrada.
  - Se voltar a aparecer, vale observar se coincide com o programa de referência tocando na mesma máquina (docs/10).
- `--selftest`: 11/11 PASS (2 rodadas).
- **Não testado na tela:** Change de arquivo, Edit Items/Interact pelo Input Settings, OK do Settings mudando dispositivos de áudio. No `--demo` as configurações de áudio são as mesmas do uso real, então foi usado só o Cancel.

## Clone Input no Input Settings (2026-11-12)

Pedido: "nas configurações do input preciso de um Clone Input... se eu mudar os layers, muda somente naquele que é o
alvo".

- Botão **Clone Input** na página General (embaixo de Resolution), azul para ficar visível. Também continua no menu do botão direito da entrada,
  agora em inglês ("Clone Input").
- A cópia é **independente**: fonte própria (mesmo arquivo e configurações), posição, layers, mixer, marcas; vai logo
  depois da original. A janela fecha e **abre o Input Settings da cópia** — dali em diante o alvo é a cópia.
- O título da janela mostra o número da entrada ("Input Settings — 2  Vermelho"), porque a cópia tem o mesmo nome.
- `--selftest` "clone: mudar a cópia não muda a original": tira a layer e a posição da cópia; a original continua com
  a layer, o zoom e o crop, e a imagem que ela desenha é idêntica, pixel a pixel, à de antes.
- Na tela (`--demo`): Vermelho com Azul em Picture in picture → Clone Input → abriu o Input Settings da cópia (2) →
  layer 1 = None → na grade, a 1 continua com o PiP e a 2 ficou só vermelha.
- Junto: corrigida uma corrida achada pelo selftest no "Play depois do fim" (docs/07): logo depois do restart o
  player ainda informa o tempo antigo, e o `checkMarks` pausava de novo; agora "já está no Out" fica marcado até o
  tempo voltar.

## Change (Input Settings > General) — 2026-11-15

- **No programa de referência** (guia p. 71): "Click Change to change the source of this input while preserving all settings including
  colour adjustments, chroma key, position and multi view". O botão abre o Input Select na página do tipo do input,
  com o número dele.
- **No obsMix**: botão **Change** no General de **todos** os inputs. Antes só Video/Image trocavam o arquivo; agora
  qualquer input pode virar qualquer tipo.
  - Abre o Add Input como **"Change Input N"**, na página do tipo atual (`AddInputDialog::pageFor`), com o Number
    travado.
  - O input criado entra no lugar do antigo (`Engine::replaceInput`): mesmo **número**, **Position**, **Layers** (e o
    fundo do Colour Key), **Colour Adjust**, **Colour Key**, **categoria**, tile minimizado e as **configurações de
    áudio** (fader, rotas, modo, DSP).
  - O que mostrava o antigo passa a mostrar o novo antes de ele sair, sem quadro preto: **Output** (corte direto),
    **Preview**, **overlays** e **layers de outros inputs**.
  - O nome passa a ser o da fonte nova. No fim, o Input Settings reabre no input novo.
- **Testado**:
  - `--selftest` "change: nova fonte mantem numero, posicao, cor, layer e preview": vermelho (zoom 0,5, brilho 0,2,
    layer de outro input, no Preview) trocado por azul; o azul ficou no número 5, com zoom 0,5, brilho 0,2, como
    layer e no Preview (70 verificações, todas PASS).
  - Na tela: Input Settings do input 1 (cor) → Change → "Change Input 1" na página Colour → troquei para Photos (pasta
    de teste). O input 1 virou "photos - foto0.jpg", no número 1 e ainda no Preview; a barra de status mostrou
    "Changed: input 1".
- **Não testado**: Change de um input que está no ar (Output) e de um que está em overlay, na tela.

## General: Automatically Play / Restart / Pause with Transition (2026-11-15)

- **No programa de referência** (Input Settings → General): "Automatically mix audio", "Automatically Play with Transition",
  "Automatically Restart with Transition", "Automatically Pause after Transition" e "Sharpen".
- **No obsMix**, para entradas com transporte (Video, List, Photos), três caixas por entrada:
  - **Play**: ao entrar no ar, toca. Ligado por padrão; desligado nas Photos.
  - **Restart**: ao entrar no ar, volta ao começo. No Video, volta ao Mark In; na List, ao começo do item atual; nas
    Photos, à primeira foto. Desligado por padrão.
  - **Pause**: ao sair do ar, pausa. Ligado por padrão.
  - Antes, o obsMix sempre tocava e sempre pausava. O padrão continua o mesmo, agora configurável.
  - Ficam salvos no projeto e passam para o Clone e para o Change.
- **"Automatically mix audio" saiu da página**: é o Auto (follow) do mixer, e o usuário preferiu um lugar só. Os
  inputs novos já entram sem Auto (Settings → Audio, desligado por padrão).
- **Sharpen**: não foi feito (o usuário não vê uso).
- **Testado**:
  - `--selftest` (81 verificações, todas PASS):
    - "auto play desligado: vai ao ar parado";
    - "auto restart: volta ao ar do início, tocando" (de 15 s para 1,2 s);
    - "auto pause desligado: fora do ar continua tocando; salvo no projeto";
  - na tela: a página General com as três opções.

## Menu do botão direito do input mais enxuto (2026-11-19)

Pedido: "não precisa ter tantos itens... deixar só os essenciais".

- **Ficam:** os itens do tipo de input (itens da List, Title Editor, Reload, velocidade,
  SlideShow, PTZ, Video Call, Reset...), **Input Settings...** e **Category**.
- **Saem:**
  - Enviar ao Preview: é o clique na imagem;
  - Quick Play: tem o botão;
  - Fechar entrada: é o X do input;
  - Renomear: está no Input Settings.
- **Clone Input** fica (o usuário pediu de volta), menos em **Video Call** (é um convidado só) e
  **câmera** (o mesmo dispositivo aberto duas vezes trava). `canClone()` (Engine.hpp) vale para o
  menu, o botão do Input Settings e o próprio `Engine::cloneInput`.
- Os textos da categoria passaram para inglês (Category / None).
- Testado (`--demo`, clique direito num input de cor): o menu mostra "Input Settings...",
  "Clone Input" e "Category". Não testado com câmera nem Video Call (não há no demo).

## A mesma câmera / placa de captura ou o mesmo áudio não entram duas vezes (2026-11-19)

Pedido: "não puxar a mesma entrada de placa de captura 2x, a mesma câmera".

- **Add Input > Camera:** se o dispositivo já está aberto noutro input, não cria e avisa
  ("... is already open in input N (nome)"). Aberto duas vezes, o dispositivo trava.
- **Add Input > Audio Input:** o mesmo dispositivo de áudio ou o System Audio também não entram de
  novo ("This audio is already input N"). Duas vezes, o som seria somado duas vezes no mixer.
  - Application Audio não é comparado: o programa é achado pelo título da janela, que muda.
- `Engine::inputUsingCamera` / `inputUsingAudioDevice`. O Clone já não existe para câmera
  (`canClone`).
- Selftest: "audio input: o mesmo audio nao entra duas vezes" (System Audio).
- Não testado com câmera real: o teste não abre dispositivos do usuário.

Parada longa da interface (em aberto, 2026-12-08): no selftest das 16:07 foram 12,9 s entre o "stopping" e o "stopped" da
saída NDI (`~NetSender`, na thread da interface; normalmente ~15 ms). Outras paradas de 10 a 20 s nos testes do mesmo dia
não aparecem junto com o NDI, então a causa ainda não está provada.
