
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

Cada atalho é de **Press** (aperto) ou **Release** (soltura). O **Find** (Stream Deck) e o **Learn** (MIDI)
reconhecem sozinhos o que chegou: apertar grava Press; para Release, segura-se a tecla/botão, clica-se Find/Learn e
solta-se. O estado aparece ao lado da tecla no editor ("Key 2 (Stream Deck Original) · Release") e na coluna When da
lista; o campo **When** mostra o reconhecido e serve para escolher à mão (tecla do teclado). A mesma tecla pode ter um atalho no aperto e outro ao soltar
(segurar para falar: AudioOn em Pressed, AudioOff em Released); a checagem de repetidos é por tecla + When.

- **Stream Deck**: os dois plugins avisam também a tecla solta (`/api/streamdeck?release=<id>`). Uma tecla com os dois atalhos mostra o título e o tally do de aperto.
- **Teclado**: o soltar de uma tecla cujo aperto era de um atalho roda os atalhos Released dela (mesmo que os
  modificadores tenham sido soltos antes ou o foco tenha mudado).
- **MIDI**: nota solta (note off ou velocity 0) roda os Released; um CC usado como botão é solto ao descer de 64.
- Salvo no preset (`"release": true` no atalho).
- Plugin do StreamController: o id da tecla (número de série do aparelho, lido por USB) é calculado uma vez, não a
  cada 300 ms; o log do StreamController mostra "obsMix Shortcut: Key N (...) is <id>" e avisa quando o obsMix não
  responde.
- **Testado**: selftest `atalhos: apertar e soltar` (tecla do Stream Deck e F9: aperto e soltura; Find entrega Press e
  Release; nota/CC reconhecidos como Press/Release; salvo e lido de volta; `OBSMIX_SELFTEST_ONLY=shortcuts`); a API aceita `release=`; o plugin carregou e
  identificou a tecla do usuário ("Key 2 (Stream Deck Original)"). **Não testado**: com o aparelho na mão, nem a
  nota MIDI solta (só o aperto está no selftest), nem o plugin do Windows (só `node --check`).
