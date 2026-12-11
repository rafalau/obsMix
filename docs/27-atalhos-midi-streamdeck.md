
## Stream Deck configurado no obsMix (2026-12-03, pedido do usuário)

Como no programa de referência: no Stream Deck, a tecla só recebe a ação; o que ela faz se escolhe no obsMix.

- **Plugin**: ação nova **obsMix Shortcut**, além da obsMix Function de antes, que continua.
  - Na página da tecla, só host/porta do obsMix (padrão 127.0.0.1:8088).
  - A tecla se identifica por `<aparelho>:<coluna>,<linha>`. O nome que aparece no obsMix é "Key N (nome do
    aparelho)", com N contado da esquerda para a direita, de cima para baixo.
  - Apertar a tecla chama `GET /api/streamdeck?press=<id>&label=<nome>`.
  - A cada 300 ms o plugin lê `GET /api/streamdeck` (JSON: `{"keys":{"<id>":{"title","tally"}},"finding"}`) e põe
    na tecla o título e o tally.
- **obsMix, Shortcuts > Add**: linha **Stream Deck** com **Find**: o próximo aperto de uma tecla com a ação Shortcut
  fica no atalho (como o Learn do MIDI). Clear tira.
  - A lista ganhou a coluna Stream Deck; uma tecla só pode ter um atalho, e a repetida pede para substituir.
  - Salvo no preset (`"streamDeck": {"key", "label"}` no atalho).
- **O que a tecla mostra**:
  - título: a Description do atalho, ou a função e o nome do input;
  - tally: vermelho no ar (Output ou Overlay), verde no Preview, só quando o atalho tem um input próprio.
- **Testado**:
  - no app (`--demo`): Add → Find → aperto simulado na API → "Key 8 (Stream Deck)"; CutDirect com "2 Verde"; o
    aperto pôs o Verde no ar e o tally virou "program";
  - plugin com um app do Stream Deck falso (Python, websockets): título "CutDirect / Verde", imagem do tally, e o
    keyDown rodou o atalho;
  - o plugin instalado no Stream Deck do usuário foi atualizado e registrou de novo; as teclas obsMix Function de
    antes continuam.
- **Não testado**: com o aparelho na mão (arrastar a ação nova para uma tecla e apertar).
- **Não feito**: a miniatura ao vivo do input na tecla (Display: Thumbnail no programa de referência, ~4×/s).

### Linux: a mesma ação no StreamController (2026-12-04)

O plugin do StreamController (`streamdeck/streamcontroller/com_obsmix_Control`, `install.sh`) ganhou a ação
**obsMix Shortcut**, igual à do Windows: a tecla só avisa o aperto (`/api/streamdeck?press=<serial do
aparelho>:<coluna>,<linha>&label=Key N (<modelo>)`) e a cada 300 ms põe o título (rótulo do centro) e o tally
(fundo vermelho/verde) que o obsMix manda. As ações obsMix Function e Push to Talk continuam.

- A identificação da tecla usa o número de série do aparelho (no Windows, o id que o app da Elgato dá): um preset
  levado de um sistema para o outro precisa de um novo **Find** em cada tecla.
- **Testado**: o plugin carrega no StreamController do usuário (log sem erro) e o obsMix responde em
  `/api/streamdeck`. **Não testado**: arrastar a ação para uma tecla, Find e apertar (precisa do aparelho na mão).

### Apertar e soltar (2026-12-04, pedido do usuário)

Como no programa de referência: no editor do atalho há **um campo só, Shortcut**, para teclado, MIDI e Stream Deck
(as linhas Key / MIDI Learn / Stream Deck Find / When saíram). Clica-se no campo e usa-se a tecla; ele guarda o
último código que chegou:

- apertou e **soltou**: fica a soltura ("Key 2 (Stream Deck Original) Release", "F9 Release", "Note 60 ... Release");
- apertou e **segurou** (e clicou no campo de novo para parar): fica o aperto ("... Press").

Para segurar para falar: um atalho no Press (AudioOn) e outro no Release (AudioOff) da mesma tecla. O campo escuta
até ser clicado de novo ou outra coisa ser clicada; um atalho novo já abre escutando. A lista mostra uma coluna
Shortcut ("Key 2 (Stream Deck Original) Press"). Repetido = mesma tecla e mesmo estado.

- **Stream Deck**: os dois plugins avisam também a tecla solta (`/api/streamdeck?release=<id>`). Uma tecla com os
  dois atalhos mostra o título e o tally do de aperto.
- **Teclado**: a soltura de uma tecla cujo aperto era de um atalho roda os atalhos Release dela (mesmo que os
  modificadores tenham sido soltos antes ou o foco tenha mudado). No campo, Tab/Enter/Esc/Espaço também valem.
- **MIDI**: nota solta (note off ou velocity 0) é Release; um CC usado como botão é Press ao subir de 64 e Release
  ao descer. Fader de volume segue a posição.
- Salvo no preset (`"release": true` no atalho).
- Correção (2026-12-07): desde "várias teclas no mesmo atalho" o editor ignorava a soltura da tecla do Stream Deck e
  ficava sempre em *On press*. Agora o selftest confere também o campo do editor.
- Plugin do StreamController: o id da tecla (número de série do aparelho, lido por USB) é calculado uma vez, não a
  cada 300 ms; o log do StreamController mostra "obsMix Shortcut: Key N (...) is <id>" e avisa quando o obsMix não
  responde.
- **Crash corrigido** (Linux): o seletor de funções (Shortcut e Triggers) derrubava o app ao abrir com uma função já
  escolhida: o Qt 6.8 com a acessibilidade do GNOME (AT-SPI) quebra ao selecionar item numa lista ainda não
  mostrada (`QAccessibleTableCell::rect`). A seleção agora é feita depois de a lista aparecer.
- **Testado**: selftest `atalhos: apertar e soltar` (Stream Deck e F9: aperto e soltura; Find entrega Press e
  Release; nota/CC reconhecidos; salvo e lido de volta; `OBSMIX_SELFTEST_ONLY=shortcuts`) e triggers; a API aceita
  `release=`; o editor aberto e fotografado (sem crash); o plugin identificou a tecla do usuário.
  **Não testado**: o campo com teclas de verdade (cliques simulados não chegam no Wayland), o aparelho Stream Deck
  e o controlador MIDI na mão, o plugin do Windows (só `node --check`).

### Imagem do input na tecla do Stream Deck (2026-12-04, pedido do usuário)

Como no programa de referência: no editor do atalho, **Key shows: The Stream Deck key shows the input's live
picture**. A tecla mostra a imagem ao vivo do input do atalho, com o tally como borda (vermelha no ar, verde no
Preview), em vez do título. Salvo no preset (`"streamDeck": {"picture": true}`).

- **obsMix** (`DeckPictures.*`): a thread de vídeo, logo depois de montar a imagem principal
  (`obs_add_main_rendered_callback`), desenha cada input pedido numa textura de 144×144 (o tamanho da maior
  tecla; enquadrado, preto em volta) a cada 250 ms e lê de volta na passada seguinte (nunca espera a GPU, como os
  scopes, docs/30). Uma thread própria põe a borda do tally e faz o JPEG (~4 KB). Nada roda se nenhuma tecla pede
  imagem, nem se o plugin parou de perguntar há 3 s (Stream Deck fechado).
- **Quadrada** (2026-12-07, pedido do usuário): a imagem preenche a tecla toda; mostra o meio do quadro e corta as
  laterais (antes o 16:9 inteiro, com faixas pretas em cima e embaixo).
- **API**: `/api/streamdeck` manda, nessas teclas, `picture` (JPEG em base64) e `pictureId` (muda a cada imagem;
  o plugin só troca a imagem da tecla quando muda) e título vazio.
- **Plugins**: StreamController põe a imagem com `set_media`; o do Windows com `setImage` (data URL JPEG). Sem
  imagem (input removido, opção desligada) voltam ao título e tally de antes.
- **Testado**: selftest `stream deck: tecla mostra a imagem do input` (144×144, cor do input, borda verde no
  Preview) e `tally como borda da imagem, sem perder quadros` (no ar: borda vermelha, 0 quadros perdidos).
  **Não testado**: na tecla de verdade (StreamController e app da Elgato), nem com inputs de vídeo/câmera (o
  selftest usa um input de cor).

### Janelas novas: lista e editor como uma frase (2026-12-04, pedido do usuário: "muito simplória")

- **Editor** (`ShortcutEditor.cpp`): três passos numerados, que se leem como uma frase: **1 When I use** (o
  campo grande que escuta: tracejado azul enquanto espera, depois mostra o que pegou com o desenho do teclado, da
  mesa MIDI ou do Stream Deck: "Stream Deck · Key 2 / Stream Deck Original", "MIDI · Note 36 / Channel 1 ·
  porta"), com **On press | On release** num botão de duas partes logo abaixo (o campo ainda detecta sozinho
  segurar/soltar, mas agora dá para ver e trocar), **2 obsMix does** (botões rápidos Cut, Fade, PreviewInput,
  OverlayInput1, AudioOn, AudioOff, StartStopRecording + a busca e a lista de antes + uma linha com o que a função
  faz), **3 On** (Input, Value só quando a função usa, Note). Para tecla do Stream Deck aparece **The Stream Deck
  key shows**: dois cartões com o desenho da tecla, *Name and tally* ou *Live picture* (era a caixa "Key shows").
  Rodapé: Try it now, Cancel, Save.
- **Lista** (`ShortcutsWindow.cpp`, página **Shortcuts** do Settings, acima de About, como no programa de referência;
  o botão de grade embaixo abre o Settings nessa página; as mudanças valem na hora, não esperam o OK): busca e **+ Add shortcut** no alto; cada linha com a tecla desenhada (F1,
  Ctrl+2, 36, 2), o tipo (Keyboard / MIDI · Note / Stream Deck), *On press* em azul ou *On release* em laranja,
  a função, o input, a nota/valor e Edit/Remove (Remove pergunta antes). Sem atalhos: uma tela vazia que diz o
  que fazer.
- Visual comum (estilo, desenhos, peças) em `ShortcutsLook.*`; `Shortcuts.cpp` ficou só com o motor.
- **Testado**: as janelas renderizadas por um gancho temporário (`QWidget::grab`, removido) com teclado, MIDI e
  Stream Deck, lista vazia e cheia; selftest dos atalhos todo PASS. **Não testado**: clicar de verdade (no
  Wayland os cliques simulados não chegam), as teclas/aparelhos reais nessa janela nova.

- **Editor quebrado dentro de Settings** (corrigido 2026-12-07): aberto a partir da página, o editor herdava os tamanhos
  mínimos dos botões de Settings; a caixa que escuta a tecla virava uma linha roxa e o conteúdo saía pela direita. Agora
  ele é filho da janela, não da página. Conferido na tela (antes e depois).

### Várias teclas no mesmo atalho (2026-12-07, pedido do usuário)

"Às vezes quero o botão do Stream Deck e também algum do meu teclado para fazer a mesma coisa."

- **Editor**: embaixo da primeira tecla, **+ Add another key** abre outra caixa que já escuta; teclado, MIDI e Stream
  Deck misturados, quantas quiser. Com mais de uma, cada uma tem **Remove**. *On press / On release* vale para o
  atalho todo. O que a tecla do Stream Deck mostra vale para todas as teclas de Stream Deck dele.
- **Lista**: uma linha por tecla na mesma entrada. A busca acha por qualquer uma.
- Tecla que já é de outro atalho (mesmo press/release): pergunta se troca. Só essa tecla sai do outro; ele só é
  apagado se ficar sem nenhuma.
- Por dentro: `ShortcutTrigger` (uma tecla) e `Shortcut::also` (as outras); no projeto, a primeira fica onde sempre
  esteve e as outras em `"also"`. Projetos antigos abrem como eram.
- **Testado**: selftest `atalhos: varias teclas no mesmo atalho` (duas teclas de Stream Deck e F9, salvo e lido,
  projeto antigo); editor, lista e a pergunta de troca vistos na tela, com uma tecla simulada. **Não testado**: com o
  Stream Deck e o controlador MIDI de verdade.


## Ação "obsMix Controller" (2026-12-10)

O plugin (1.1) tem uma terceira ação: aperta um widget do obsMix Controller (docs/44) pela porta 8098 dele.
Na tecla se escolhe o widget e o que ela faz; título e tally vêm do Controller.

## Os mesmos atalhos no obsMix Controller (2026-12-10)

O sistema de atalhos é o mesmo código nos dois programas. O que ele precisa do programa fica numa ponte,
`ShortcutHost` (`ShortcutHost.hpp/.cpp`): inputs com nome e tally, funções por grupo e o que cada uma pede, rodar uma
função, scripts, janela que segura as teclas (Title Designer) e a imagem do input na tecla do Stream Deck.

- obsMix: `EngineShortcutHost` (`ShortcutHostEngine.*`), com o Engine e a API; dono do `DeckPictures`.
- Controller: `ControllerShortcutHost` (`app/controller/ShortcutHostController.*`), com o que lê do obsMix
  (`/api`, `/api/functions`); a função vai ao obsMix pela rede (não espera; offline: erro "obsMix is not connected").
- `Shortcuts` é dono da ponte e a deixa em `ShortcutHost::current()` (os seletores de função, também os dos
  Triggers, usam essa). Janela, editor em 3 passos, MIDI (RtMidi) e Find/Learn são os mesmos arquivos.

Tecla do Stream Deck: a ação **obsMix Shortcut** do plugin (1.2) tem **Set in: obsMix / obsMix Controller**. Com
Controller, fala com a porta 8098 dele, que responde `/api/streamdeck` igual ao obsMix (press/release/label, título
e tally das teclas). A imagem ao vivo do input na tecla é só do obsMix.

Instalador: o plugin vai **sempre** (mesmo sem o app do Stream Deck instalado ainda); um app do Stream Deck aberto é
fechado antes da cópia e aberto de novo depois (`--runinbk`, ele só lê os plugins ao iniciar).

Testado: selftest `shortcuts` (8) e `triggers` (2) PASS depois da divisão; no Controller, janela e editor iguais,
listas de funções e de inputs legíveis (capturadas abertas), F9 → `PreviewInput` e teclas "obsMix Shortcut" num
Stream Deck simulado (título "CUT", "PreviewInput / LOWERTHIRD"; tecla 1 → `Cut`), contra um obsMix falso que só
registra as funções. Plugin 1.2 copiado e carregado no app do Stream Deck desta máquina. Não testado: Stream Deck de
verdade apertando uma tecla do Controller, MIDI no Controller, o instalador novo rodando (só compilado).
