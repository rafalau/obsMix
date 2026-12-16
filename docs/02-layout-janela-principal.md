# Etapa 1b — Layout da janela principal

Medidas de referência da janela principal (janela de 2560×1494 px, área útil).

## Estrutura vertical (de cima para baixo)

| Faixa | y | Altura | Conteúdo |
|---|---|---|---|
| Barra superior | 45–87 | 42 | Preset: New, Open▾, Save, Save As▾, Last · Fullscreen▾ (centro) · Pause Inputs, Basic, Settings▾, ? (direita) |
| Monitores | 87–869 | 782 | Preview · coluna de transições · Output |
| Barra de categorias | 869–902 | 33 | Abas de cor com nome editável + busca · List, Audio Mixer (direita) |
| Entradas + mixer | 906–1464 | 558 | Grade de entradas (rolável) · divisor · mixer de áudio (578 px) |
| Barra inferior | 1464–1509 | 45 | Add Input▾ · ⚙Record · ⚙External · ⚙Stream▾ · ⚙MultiCorder · ⚙PlayList · Overlay e ícones (direita) |
| Barra de status | 1509–1539 | 30 | `1080p29,97 EX FPS: 30 Render Time: 4 ms GPU Mem: 0 % CPU programa de referência: 0 % Total: 8 %` |

## Monitores (faixa superior)

Divisão horizontal: **Preview 1187 px · Transições 178 px · Output 1187 px**. Preview e Output são simétricos.

Cada monitor, de cima para baixo:
1. **Cabeçalho** (39 px): número e nome da entrada; à direita, ícones (cor, layout e ⚙). Laranja no Preview, verde no Output.
2. **Vídeo** (642 px): 16:9 exato sobre 1141 px de largura.
3. **Timecode** (45 px, fundo preto): `posição / duração / restante`.
4. **Transporte** (60 px): barra de posição com marcações · Restart · ⏮ · ⏭ · ▶.
5. Colunas laterais de 23 px dos dois lados: medidores de áudio.

Coluna de transições (largura 178, botões 147×52, espaçamento de 61 px):
- Quick Play, Cut, e **4 transições configuráveis com seta ▾** (aqui: Fade, Merge, Wipe, CubeZoom).
- FTB.
- **Overlays 1–8** em grade 4×2 (botões de 34×34).
- **T-Bar** (176×90).

## Barra de categorias

Abas com nome e cor definidos pelo usuário (no preset capturado: TODOS OS CANAIS, TRANSMISSÃO, MULTIVIEW, TITLES, CALLS + 2 sem nome), seguidas de um campo de busca. À direita: botões List e Audio Mixer.

## Grade de entradas

Bloco de entrada (~312–322 × 275 px):
- **Cabeçalho**: número + nome + ✕ (fechar). A cor indica o estado: laranja = no Preview, verde = no Output, azul = normal.
- **Miniatura** ao vivo.
- **Linha 1**: overlays 1 2 3 4 · GO · Cut · ↻ loop · ▶/⏸.
- **Linha 2**: overlays 5 6 7 8 · Audio (verde quando ligado) · 🖥 preview grande · ⚙ configurações.

Outros elementos da grade:
- Faixas verticais estreitas (39 px) com texto rotacionado (ex.: "INSTANTES"): não são separadores, são **entradas
  minimizadas** (visto no programa de referência em 2026-11-12).

Feito no obsMix (2026-11-12, `InputTile.cpp`):
- **Botão direito na barra do título minimiza** a entrada numa faixa de 24 px: a cor do estado, o número em cima e o
  nome subindo. Botão direito na faixa restaura; clique esquerdo nela leva a entrada ao Preview. Fica salvo no projeto
  (`"minimized": true`).
- **Arrastar pela barra do título** (ou pela faixa) e soltar sobre outra entrada move a arrastada para aquele número; as
  do meio andam uma casa (`Engine::moveInput`). A entrada sob o cursor fica laranja enquanto se arrasta.
- Testado na tela (`--demo`): minimizar e restaurar a 2 (Verde); arrastar a 4 (Amarelo) até a 1, soltando sobre a
  miniatura: virou 1 e as outras andaram. Não testado: arrastar com a grade rolada e com filtro de categoria ligado.
- Blocos de largura dupla (612 px).

## Mixer de áudio (direita)

- Abas verticais **OUTPUTS** e **INPUTS**.
- Canais de saída: **Master** e os barramentos (aqui: B), cada um com ⚙, S (solo), i, mute, fader com medidor e botão de fone.
- Canais de entrada (ex.: CALL, VINHETA, TRILHAS): número + nome, pan, ⚙, S, → (roteamento), mute, fader com medidor, e botões de barramento **M** (Master) e **A–G**.
- Duplo clique no volume não faz nada além do clique (até 2026-12-16 levava a 100 %: sem querer, no ar, ficava alto demais).

## Paleta (amostrada do screenshot)

| Uso | Cor |
|---|---|
| Fundo geral | `#1E2328` |
| Barras (superior, inferior, status) e fundo do mixer | `#0A0F14` |
| Botões | `#293038` |
| Botões de transição | `#404B56` |
| Cabeçalho do Preview / estado em preview | `#FF8C00` |
| Cabeçalho do Output / estado no ar / Master | `#006400` |
| Cabeçalho de entrada normal | `#1A3C75` |
| Botões 1–8 da entrada | `#18305E` |
| Barra de timecode | `#000000` |
| Aba OUTPUTS do mixer | `#006BB7` |
| T-Bar | `#656565` |
| Texto do formato na barra de status | `#00FF00` |
| Categorias | vermelho `#8B0000`, verde `#006400`, laranja `#FF8C00`, roxo `#800080`, azul `#0087FF`, azul escuro `#2626A8` |

## Pendente

Capturar as telas secundárias (Settings, Input Settings, Add Input, Audio Settings, Overlay, Recording, Streaming, MultiCorder, PlayList, Title Editor). Isso exige abrir cada uma, o que só deve ser feito fora de uma produção ao vivo.

## Preview / Program menores (2026-11-11)
- Ao diminuir a área dos monitores (divisória ou janela), cada monitor (cabeçalho, imagem, tempo,
  controles) fica só da largura da imagem, na proporção do Output, centralizado na sua metade — sem tarjas pretas
  nas laterais (`AspectBox` em `Widgets.*`; segue Settings → Output Size).
- A coluna do meio esconde os botões de transição que não cabem (do último para o primeiro); Quick Play, Cut, FTB,
  overlays e T-Bar ficam sempre. A linha do tempo diminui a fonte para caber.
- A altura que o operador deixa na divisória (monitores × entradas) fica salva e volta ao abrir o app
  (`SplitterMemory`, `window/monitorsShare` nas configurações do app, não no projeto). Fica salva como fração da
  altura, então a proporção se mantém ao mudar o tamanho da janela ou de tela.
  Só o arraste do operador é salvo: o QSplitter também avisa "movido" quando ele mesmo se ajusta ao abrir.
- A janela principal abre sempre maximizada. No GNOME (XWayland), o pedido de maximizar feito antes de a janela
  aparecer era ignorado e ela abria em 1600×950; agora o pedido é repetido 300 ms depois (`main.cpp`).

## Medidas refinadas pelo programa de referência (2026-11-11, medidas em pixels reais a 150 %)
| Parte | programa de referência | obsMix (lógico ×1,5) |
|---|---|---|
| Barra de cima | 42 px, botões 35 | 29 → 43 px, botões ≈ 34 |
| Coluna de transições | 147 px de largura, botões 52 de altura | 100 → 150, botões 34 → 51 |
| Overlays 1–8 | 34×34, espaço 3, mesma largura dos botões | 4×2 quadrados preenchendo a coluna, espaço 2 → 3 |
| Bloco de entrada | 312 de largura, cabeçalho 38, imagem 177, 2 linhas de botões de 28 | 208 → 312, cabeçalho 24 → 36+2, imagem 118 → 177, linhas 18 → 27 |
| Barra de baixo | botões 38 | 32 → 48, botões 25 → 38 |
- Botões da coluna do meio e das barras com contorno de 1 px mais claro e texto semi-negrito.
- Filete de 1 px (#353E48) separando a barra de baixo das entradas.

## Prévia grande do input (botão de telinha no tile) — 2026-11-15

- **No programa de referência** : não abre janela. A prévia aparece **dentro da janela principal**, por cima de tudo
  entre a barra de cima e a de baixo, em 16:9, centrada e com borda branca fina. Um clique nela fecha.
- **No obsMix antes**: cada clique abria uma janela própria, sem dono. Ela ia para trás do obsMix e se acumulava
  (o usuário notou: "vai gargalando", porque cada uma desenhava o input).
- **Agora** (`BigPreview.*`): existe **uma** prévia só, filha da janela principal, no formato do
  Output. Ela se ajusta quando a janela muda de tamanho, e o botão de outro input troca o que ela mostra. Um clique
  fecha. Fechada, ela não desenha nada. Se o input for removido, a prévia fecha.
- **Testado na tela** (`--demo`):
  - o botão do input 1 mostrou a prévia vermelha entre as barras, e a lista de janelas do processo continuou com uma
    só;
  - um clique fechou a prévia sem mexer no Preview nem no Output.
- **Não testado**: trocar de input com a prévia aberta (os tiles ficam cobertos).

## Arrastar um input para uma aba de categoria (2026-11-16)

- Arrastar o tile de um input **pelo título** e soltar numa **aba colorida** da barra de categorias coloca o input
  naquela categoria. Soltar em **TODAS** tira o input da categoria.
- Enquanto o tile está sobre a aba, ela acende (borda amarela). Ao soltar, a barra de status confirma
  ("Verde: category 1", ou o nome da categoria, se ela tiver um).
- Continua valendo arrastar o título sobre outro tile para mudar o número do input.
- A categoria vai no projeto, como antes (autosave).
- Testado na tela (`--demo`):
  - "Verde" arrastado para a aba vermelha: o filtro vermelho mostrou só ele;
  - arrastado de volta para TODAS: "no category", e a aba vermelha ficou vazia;
  - três arrastos seguidos não perderam quadros.

## Rodinha do mouse sobre um input (2026-11-16)

- Com o mouse sobre a miniatura de um input, a rodinha não rolava a área de inputs: a miniatura (uma janela de vídeo
  nativa) ficava com a rodinha, e era preciso tirar o mouse de cima do input.
- Agora uma imagem só fica com a rodinha quando alguém a usa (a página Position, para dar zoom com a rodinha); nas
  outras (tiles, monitores), a rodinha passa adiante e a área de inputs rola.
- Testado na tela com 21 inputs: a rodinha sobre a miniatura do input 1 rolou a área.
- Não testado na tela: o zoom pela rodinha na página Position (o código dela não mudou).

## Confirmação ao fechar (2026-11-16)

- Fechar o obsMix (X da janela, Alt+F4) sempre pergunta "Close obsMix?". Se estiver gravando ou
  transmitindo: "Recording or streaming is still on. Close obsMix anyway?".
- O selftest não passa por aqui: ele sai com `QCoreApplication::exit`.
- Testado: pedido de fechar no `--demo` → a pergunta apareceu e o app continuou aberto.
- Janelas de confirmação (todas, `confirmDestructive`) maiores: texto 14 px com margem, sem largura mínima (cresce na proporção; largura fixa ficou larga demais),
  botões 80×26, letra 13 px. Não conferido na tela (só compilado).

## Sem avisos na barra de baixo (2026-11-17)

- O usuário não quer os avisos que apareciam na barra de status depois de uma ação, ou ao abrir um
  projeto com input faltando. Um aviso longo até desconfigurava a tela.
- `MainWindow::showNotice` agora só escreve no log (`[obsMix] notice: ...`).

## Record / Stream vermelhos por inteiro (2026-11-17)

- Ligados, o botão, a engrenagem e a seta (Stream) ficam vermelhos (`syncOutputButtons`,
  propriedade `live`).
- Testado: Record no `--demo` → botão e engrenagem vermelhos. O Stream usa o mesmo código, mas não
  foi testado (iniciaria uma transmissão).

## List e Audio Mixer soltos, cada um na sua janela (2026-11-17)

- Antes, o alfinete soltava o painel inteiro (List + Audio Mixer juntos, trocados pelas abas).
- Agora cada um solta sozinho. O alfinete do painel solta o que está aparecendo, e ele vai para uma
  janela própria ("obsMix — List" / "obsMix — Audio Mixer").
  - A aba dele some da barra: abas só para os painéis presos.
  - O outro continua preso, com a sua aba.
  - Os dois soltos: o painel da direita some, e os inputs ocupam a largura toda.
- Para prender de volta: o alfinete da janela solta, ou fechar a janela.
- Cada janela lembra a sua posição e reabre solta (`mixer/...` e `list/...` no registro).
- "Edit Items" de uma List com a List solta traz a janela dela para a frente.
- Testado no `--demo`:
  - soltei o mixer: janela própria, e só a aba List ficou;
  - soltei a List: duas janelas, sem abas;
  - fechei a janela do mixer: ele voltou preso com a aba, e a List continuou solta.

## Input novo cai na aba de cor aberta (2026-11-23)

- "Se estou na aba vermelha e adiciono um input, ele já deve cair na aba onde estou; hoje cai só em TODAS e tenho que
  arrastar." Agora o input criado pelo **Add Input** ou **arrastando um arquivo** para a janela recebe a categoria
  da aba aberta (`MainWindow::putInShownCategory`); em TODAS continua sem categoria. Salvo no projeto como antes.
- Testado no `--demo`: aba vermelha aberta (vazia), Add Input > Colour > OK → a cor nova aparece nela. Não testado:
  arrastar um arquivo com uma aba aberta.
- Faltava o **Blank** da setinha do Add Input (cria direto, sem o diálogo): o usuário viu que não ia para a aba.
  Corrigido e testado (aba vermelha → ▴ → Blank → aparece nela). Os outros itens da setinha abrem o diálogo.

## VU dos inputs e do Master (2026-12-04, pedido do usuário)

Como no programa de referência: um medidor de nível fino (estéreo, sem escala) **na lateral direita inteira de cada
bloco de input que tem som** e **à direita dos botões de transição para o Master**, do Quick Play aos overlays,
acima do T-Bar, sem estreitar os botões (`LevelMeter.*`).
- Escala -60…0 dBFS; verde até -18, amarelo até -6, vermelho acima; sobe na hora e desce ~24 dB/s; cinza quando o
  input (ou o Master) está mudo.
- Input: o nível da própria fonte (`VolMeterTap`, o mesmo do mixer, antes do fader); a coluna do medidor existe em
  todos os blocos (o bloco ficou 7 px mais largo), só os que têm som (`OBS_SOURCE_AUDIO`) acendem.
- Master: `AudioEngine::masterPeak()`; a parte do meio da barra de cima ficou da largura dos botões + medidor.
- Todos os medidores são redesenhados por um timer só (50 ms), e só quando mudam um pixel.
- **Testado**: no preset real com vídeos tocando (medidor do input e do Master acendendo, captura da tela).
  Mudo (cinza) visto num input com o áudio desligado. **Não testado**: muitos inputs com som ao mesmo tempo (custo), input cujo dispositivo reconecta
  (o medidor segue a fonte criada com o bloco).

## Visual novo, agora o padrão (2026-12-04)

Pedido: "mude a interface... para diferenciar... não quero que mude a funcionalidade, apenas layout"; feito numa
cópia (`novo-visual`) e, aprovado pelo usuário, trazido para o `main`. O funcionamento é o mesmo; só muda a aparência.

- **Paleta** (`Theme.hpp`): fundo cinza-azulado (#23262E, barras #1B1D23, botões #3A4050), destaque **violeta**
  (#8B6CFF) no lugar do azul; Preview **verde** (#16A34A) e Program **vermelho** (#DC2626); input fora do ar com
  cabeçalho cinza (#4A5163). Cantos arredondados nos botões e campos.
- **Barra de cima**: marca "obsMix" + "PRESET"; botões sem moldura. **Cut** violeta.
- **Monitores**: cabeçalho de 32 px na cor do tally, com a etiqueta PREVIEW / PROGRAM, número e nome
  (`MainWindow::monitorTitle`); sem borda preta em volta.
- **Inputs**: borda de 2 px sempre (cinza parado, cor do tally quando ativo, laranja ao arrastar), para o bloco não
  mudar de tamanho; cabeçalho de cor sólida; **VU deitado embaixo da imagem**, da largura dela (o `LevelMeter` se
  desenha deitado quando é mais largo que alto).
- **Abas** retas embaixo, como abas de verdade. **Busca** arredondada acima da linha das abas: procura cada palavra
  no nome ou pelo número, mostra "3 of 19" / "No input found", Esc limpa.
- **Demais janelas** (Settings, Add Input, Input Settings, Audio, Shortcuts, Assets, Data Sources, Performance, Title
  Editor/Designer, List...): mesma paleta. O que vai para o ar (títulos, MultiView, sorteio, caption, OFFLINE) não
  mudou de cor.
- Testado pelas fotos de cada janela (ver os commits do `novo-visual`). Não visto na tela: Title Editor/Designer,
  Audio Settings do canal, Call Manager, Raffle, SlideShow, páginas PTZ/Colour/Triggers.

**VU embaixo da imagem do input com restos de imagem ao rolar (2026-12-05, Linux):** a barra era desenhada
semitransparente sobre o card, logo abaixo da janela de vídeo (nativa); ao rolar a lista, a faixa não era
redesenhada por baixo e a barra escurecia em cima de pedaços da imagem ("craquelado", bem visível nos inputs sem
som, ex. LOWERTHIRD). Agora o VU do input é opaco, pintado sobre a cor do card (`LevelMeter::setBackground`).
Conferido numa foto depois de rolar várias vezes: cada linha das barras tem uma cor só. Os VUs do mixer e do Master
continuam como eram.
