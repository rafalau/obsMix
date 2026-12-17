# Etapa 16 — Input Settings: Position e Layers

Pedido (2026-11-12): "em cada input do programa de referência é possível ir em configurações... tem layer com 10 layers e editar esses
layers mudando posição, escala, rotação, crop e borda... tudo isso é importante".

Referência: no programa de referência Trial da máquina foram vistas as páginas **Position** e **Layers** do Input Settings da entrada
2 (só olhadas, a janela foi fechada sem mudar nada):
- **Layers**: 10 linhas (número, liga/desliga, entrada, Edit) e uma grade de layouts prontos com Import, Export, Add e Remove.
- **Position**: um seletor no topo (Main, 1 a 10) com Copy e Paste.
  - Zoom, Zoom X, Zoom Y, Pan X, Pan Y e Rotate, cada um com régua, número e Reset; Rotate tem ainda o botão 90°.
  - Cropping com Crop X1, Y1, X2 e Y2.
  - Border com Colour, Thickness e Radius.
  - Reset All e uma prévia embaixo.
- O **Edit** de uma layer abre a página Position já com aquela layer escolhida.

## Como ficou no obsMix

- **Input Settings → Position** (`InputSettingsPosition.cpp`). Desde 2026-11-12 ("achei muito confuso... dividir em
  abas... bordas com sliders como os outros") a página tem o seletor (Main / Layer N, Copy, Paste, Reset All) em cima,
  **três abas — Position, Cropping, Border —** e a prévia embaixo. Na aba Border: Border (liga/desliga), Colour, e
  **Opacity, Thickness e Radius como réguas com número e Reset** (iguais às de Zoom/Pan), Position (Inside/Outside) e
  Sides. Testado na tela: arrastar a régua da espessura (4 → 29) e da opacidade (100 → 50 %) muda a prévia na hora.
  - O seletor no topo escolhe o que editar: **Main** (a imagem da própria entrada) ou **Layer 0 a 9**. As layers aparecem com o nome da entrada que mostram.
  - **Zoom**, **Zoom X** e **Zoom Y**: régua de 0 a 2; no campo numérico vão até 5.
  - **Pan X** e **Pan Y**: régua de −2 a 2. A unidade é meia tela: 0,5 leva o centro da imagem a um quarto da tela; Pan Y positivo é para cima.
  - **Rotate**: em graus, régua de −180 a 180; o botão **90°** gira um quarto de volta.
  - **Cropping** (X1, Y1, X2, Y2): em pixels da saída, sobre a largura e a altura da imagem. A parte que fica não muda de lugar.
  - **Border**:
    - Colour, Thickness e Radius (cantos arredondados), em pixels da saída. Os cantos arredondados também cortam a
      imagem. Ao ligar a borda sem valores, ela começa com 4 px.
    - Mais completo que o programa de referência (pedido de 2026-11-12: "escolher quais lados... transparência da borda... borda interna
      e borda externa"):
      - **Opacity** (0–100 %), separada da cor (o seletor de cor não mexe nela).
      - **Position**: **Inside** (sobre a borda da imagem, como antes) ou **Outside** (em volta: a imagem não muda de
        tamanho nem de lugar; com todos os lados, a borda segue os cantos arredondados).
      - **Sides**: Top, Bottom, Left, Right (por exemplo só em cima e embaixo). Por fora, um lado cobre o canto quando o
        lado vizinho também tem borda.
  - **Copy** e **Paste** passam pela área de transferência, em JSON (`"format":"obsmix-position"`). Funcionam entre entradas e entre layers.
  - **Arrastar e rolar na prévia** (pedido de 2026-11-13, "no programa de referência eu clico na própria imagem do PiP, arrasto e solto
    onde quero... e se rolo o scroll ele mexe no zoom"): arrastar com o botão esquerdo move a imagem escolhida no
    seletor (Main ou a layer) — o deslocamento do mouse vira Pan X/Y (a imagem acompanha o cursor); a roda muda o Zoom
    (×1,1 por passo, 0,01–5; **com Ctrl apertado, ×1,01** — devagar, para ajuste fino; testado: 3 passos com Ctrl
    0,300 → 0,309, sem Ctrl 0,309 → 0,411). As réguas acompanham. Testado na tela: PiP arrastado (Pan −0,579 / −0,416), 3 passos de
    roda (Zoom 0,300 → 0,399). Não feito: clicar numa layer para escolhê-la (move sempre a do seletor).
  - **Perspective X / Y** (trapézio, efeito 3D; pedido de 2026-11-13): −1..1. X > 0 o lado direito maior (o esquerdo
    "vai para longe"), < 0 o esquerdo; Y > 0 a parte de baixo maior, < 0 a de cima. No shader do `VideoProxy`
    (`unwarp`): a altura varia em linha reta de um lado ao outro e a textura é corrigida pela profundidade (a imagem
    também se comprime para o lado de longe, como uma foto girada de verdade); crop, cantos e borda seguem o trapézio
    (a borda afina do lado de longe). O valor da régua vai até 0,9 por dentro, para nenhum lado sumir. Selftest
    "camadas: trapézio (perspectiva)"; na tela, 0,6 no PiP: lado direito alto, esquerdo curto.
  - **Crop Left+Right / Crop Top+Bottom** (aba Cropping): cortam a mesma quantidade dos dois lados de uma vez (pixels por
    lado; ligam o Cropping e mexem em X1/X2 ou Y1/Y2, que acompanham). Na tela: 400 → X1 400, X2 1520.
  - **Reset All**, e a prévia da entrada embaixo. A prévia tem a proporção do projeto (como Preview e Output): o preto
    é exatamente o quadro da saída, e numa entrada transparente (Blank) dá para ver onde as layers ficam.
  - Tudo vale na hora; Enter num campo confirma o valor e **não** fecha a janela.
- **Input Settings → Layers**:
  - 10 linhas, cada uma com o número, uma caixa de liga/desliga, a entrada (None ou outra entrada, por número e nome) e **Edit**.
  - Ao lado, **Layouts** prontos, com desenho próprio: Picture in picture (com borda), Side by side, Side by side cropped,
    Top and bottom cropped, One and two, Four; desde 2026-12-14 são 22 (ver "Mais layouts prontos").
    - Clicar num layout posiciona as layers 1, 2, 3...; as entradas de cada layer são escolhidas na lista.
  - Ainda não feito: Import, Export, Add e Remove de layouts do usuário.
- **Numeração 0 a 9** (pedido de 2026-11-12; o programa de referência usa 1 a 10): a layer 0 é a de baixo, para um fundo
  (background); os layouts prontos usam as layers 1, 2, 3... e deixam a 0 livre.
- **A layer 0 fica acima da imagem principal, e a 9 por cima de todas.**
- Por dentro o motor continua chamando as layers de 1 a 10 (0 = imagem principal) e o projeto grava esse número em
  `"layer"`; a tela mostra `Input::layerNumber()` (= posição − 1).
- A layer mostra a outra entrada **montada, como ela aparece sozinha**: a imagem com a posição dela, as layers dela e o
  fundo do chroma dela (mudança de 2026-11-13; antes mostrava só a imagem, e uma Blank montada com layers ficava
  transparente dentro de outra — bug relatado: "criei um input WIPE que tem esse chroma lado a lado... vem o
  apresentador mas não vem o fundo... se eu criar uma Blank, adicionar um fundo e o chroma, aí nem aparece nada").
  - Para nunca aparecer uma entrada dentro dela mesma, o motor **recusa** uma layer que formaria um laço, em qualquer
    profundidade e contando também as layers desligadas (`Engine::showsInput`); na tela a escolha volta para o que era.
  - "No ar" também desce os níveis: quando a entrada vai ao Output, as entradas e assets das layers das layers tocam
    (`layersGoingOnAir` / `layersMaybeIdle` recursivos, `isLayerOnAir` / `isAssetOnAir` também).
  - Uma List na layer acompanha os itens dela (a cena dela segue a List).
  - Consequência: se a entrada usada como layer tem fundo de chroma, ele vem junto e cobre o que estiver por baixo dela
    na entrada de fora (ex.: Blank 2 = BG 1 + EXEMPLO CHROMA com fundo próprio → aparece o fundo do chroma).
  - `--selftest` "camadas: entrada com layers dentro de outra" (vermelho dentro de uma Blank, a Blank dentro de um azul:
    vermelho no meio; o laço é recusado, também por uma layer desligada). No projeto do usuário, as duas WIPE passaram
    a mostrar o apresentador com o fundo.
- **No ar**:
  - Quando a entrada vai para o Output ou para um overlay, os vídeos e as Lists das layers ligadas começam a tocar junto. Quando ela sai, eles pausam, a menos que ainda estejam no ar por outro caminho.
  - O tally também acende nas entradas usadas como layer.
  - O áudio das layers não entra sozinho no mixer: cada entrada tem o seu canal no mixer.
- **Blank** (Add Input ▴ → Blank, docs/12): entrada transparente, feita para montar telas só com layers.
- Apagar uma entrada a tira de todas as layers que a usavam.
- **Projeto**:
  - `"position"` e `"layers"` são salvos em cada entrada (só o que foge do padrão), e a layer guarda o número da entrada.
  - Ao abrir o projeto, as layers são ligadas depois que todas as entradas existem.
  - **Clonar entrada** copia a posição e as layers.
- **Trocar o formato de saída** (Settings → Output Size) reposiciona tudo no tamanho novo.

## Como funciona por dentro

- **Modelo**: `Placement` (Engine.hpp) guarda a posição de uma imagem; `Layer` guarda a entrada, se está ligada, o `Placement`, o proxy e o item na cena. Cada entrada tem `placement` e `layers[10]`.
- **Funções**: `EngineLayers.cpp` tem `setPlacement`, `setLayerInput`, `setLayerEnabled`, `applyPlacement`, o JSON e o "no ar" das layers.
- **Cena da entrada**: o item da imagem principal fica embaixo e as layers ficam por cima, na ordem 0 a 9 (como aparecem na tela).
  - Zoom e Pan viram uma caixa (`bounds`, que mantém a proporção) centrada no ponto do Pan; Rotate é a rotação do item.
- **`VideoProxy.cpp`**: o proxy só-vídeo saiu do `AudioEngine` e ganhou um `Frame`:
  - **Zoom X e Y**: o proxy estica a imagem, e a caixa estica junto, então 2× em X dá o dobro da largura sem deformar a proporção da caixa.
  - **Crop, borda e cantos**: um shader próprio (efeito em texto dentro do código; a libobs converte para GLSL no Linux).
    - A imagem é desenhada numa textura e o shader recorta, com borda antisserrilhada, arredonda os cantos e pinta a borda por dentro.
    - Imagem sem crop nem borda é desenhada direto, sem custo extra.
  - Um proxy que aponta para outro proxy mostra o **conteúdo** dele. É assim que a layer segue a List.
- **Borda externa**: o proxy fica maior nos lados com borda (`Geometry` em `VideoProxy.cpp`: espessura ÷ escala da
  cena), e `applyPlacement` aumenta a caixa (`bounds`) pela mesma espessura em pixels da saída e desloca o centro
  (girado junto com a rotação), assim a escala e o lugar da imagem não mudam. O shader desenha numa "tela" com essa
  margem (`canvas`, `offset`).
- **Shader compilado uma vez**, ao registrar o tipo na abertura (antes compilava um por proxy, no primeiro desenho com
  borda/crop, na thread de vídeo). O log mostra "frame effect compiled in N ms" (1 ms nesta máquina, com o cache).
- **Limite**: o caminho com crop ou borda desenha numa textura sRGB de 8 bits. Para HDR, ver depois.

## Testes

- **Borda (lados, opacidade, interna/externa)**: `--selftest` "borda: externa só em cima e embaixo" (verde acima e
  abaixo, vermelho dos lados, a imagem com o mesmo tamanho) e "borda: interna só na esquerda" (pixels). Na tela
  (`--demo`): Layer 1 = Azul em Picture in picture, borda 30 px, 50 %, Outside, só Top/Bottom; depois todos os lados
  com raio 24 e rotação 15°: certo. Quadros perdidos 0/0/0 em cada passo (uma rodada anterior teve 9, e outra 125 já
  na abertura, antes de qualquer ação; três aberturas seguidas e a repetição do cenário deram 0 — causa não achada).
- **`--selftest`** (22 verificações na época): cinco novas, conferidas nos **pixels** que a cena desenha (renderização na textura e leitura de volta):
  - "camadas: layer com zoom, pan e borda": a layer azul fica no quarto superior direito, com borda verde por dentro.
  - "camadas: crop e zoom da principal": metade da layer cortada; a imagem principal com zoom 0,5 e preto em volta.
  - "camadas: clone/projeto guarda as layers": o Clone passa pelo mesmo JSON do projeto, e a cópia sai com a layer e as posições.
  - "camadas: Blank transparente com layer": a entrada Blank é transparente em volta e mostra só a layer.
  - "camadas: apagar a entrada tira a layer".
  - "formato de saída" agora espera o item no centro (540,960), não mais no canto.
- **Na tela** (`--demo`, entrada Vermelho):
  - Layer 1 = Azul e layer 2 = Verde com Side by side: certo na prévia, no Preview e na miniatura.
  - Picture in picture com rotação de 15°, borda de 40 px, raio de 12 e Crop X1 300: certo.
  - Drops 0/0/0.
- **Não testado ainda**:
  - layer com vídeo tocando no ar (o play automático);
  - salvar e reabrir um arquivo de projeto com layers (o JSON é o mesmo do Clone, que o selftest confere; falta o passo de abrir o arquivo);
  - Copy e Paste;
  - formato vertical com layers.

## Flip horizontal e vertical (2026-11-23)

- "Preciso que nos inputs tenha a opção de flip horizontal e flip vertical" — "pode ser nas configurações do input,
  na primeira tela onde tem Clone Input". Input Settings > General: linha **Flip** com **Flip Horizontal** e **Flip
  Vertical**, acima do Clone Input.
- Faz parte da posição do input (`Placement::flipH` / `flipV`, salvo no projeto como `"flipH": true`); aplicado como
  escala -1 no item da cena — a libobs mantém a imagem no lugar dentro da caixa (zoom, pan, rotação, crop e borda
  continuam valendo; a borda espelha junto). As layers usam o mesmo `Placement` (sem controle na tela por enquanto).
- Selftest "posicao: flip horizontal e vertical (e salvo no projeto)": uma layer azul recortada no canto de baixo à
  direita do quarto superior direito vai para o canto de cima à esquerda com os dois flips; o clone (JSON) guarda.
  115 PASS. Tela conferida no `--demo`.

## Cor errada em vídeo 10 bits (2026-11-19)

- Reclamação do usuário: um vídeo HEVC Main 10 (yuv420p10le, BT.709, faixa limitada) ficava com
  outra cor no obsMix.
- Medido contra o primeiro quadro decodificado pelo ffmpeg: no obsMix a média era 48/38/33 contra
  95/91/88, ou seja, bem mais escuro e saturado.
- Causa: a libobs entrega vídeo 10 bits como textura linear (16 bits float). O `VideoProxy`
  desenhava a fonte com a escrita sRGB desligada, então os valores lineares iam direto para a
  saída sRGB, sem codificar. Vídeo de 8 bits chega já em sRGB e não sofria.
- Correção: o proxy se declara `OBS_SOURCE_SRGB` e desenha a fonte com a escrita sRGB ligada
  (`renderSrgb`), como a libobs faz nas fontes dela. Vale no caminho simples e no de crop/borda.
- Medido depois: o vídeo 10 bits 95,1/91,5/88,1 (referência 95,2/91,4/88,0). Um vídeo 8 bits
  ficou igual antes e depois (157,3 → 157,4). Selftest 93/93.
- Não testado: o vídeo 10 bits com crop/borda ou layers; vídeo HDR (PQ/HLG).

**Layer com borda/crop com cor errada no Linux (2026-12-05):** no WIPE ESTUDIO do usuário a imagem da direita
(layer com borda em cima e embaixo) saía esbranquiçada, com manchas e faixas no escuro. O desenho com moldura
(`VideoProxy`, textura de 8 bits) era gravado de volta com escrita sRGB ligada — codificado duas vezes. Agora a
escrita sRGB fica desligada nesse desenho final. Conferido na tela (CENARIO 2 no Preview e dentro do WIPE ESTUDIO:
mesma cor) e no `--selftest` ("camadas: layer com borda mantem a cor": azul 20,20,220 sai 20,20,220). Não testado
no Windows (lá o D3D grava pelo mesmo caminho; conferir se a cor continua certa).

## Cor de fundo do input (2026-12-08)

⚙ do input > General > **Background: Fill around the picture with a colour**. Preenche com uma cor o que a imagem não
cobre (celular em pé numa Video Call, imagem com zoom menor) ou deixa transparente. Antes, esse espaço ficava sempre
transparente.

- Clicar no quadrado escolhe a cor e já liga a opção. Vale na hora, também no ar. Não aparece no input do tipo Colour.
- Por dentro: `Engine::setBackColour`, uma `color_source` do tamanho da saída, embaixo de tudo na cena do input (do
  fundo do Colour Key também). Depois de criada ela só é escondida, para a ordem das layers não mudar no ar.
- Salva no projeto (`background`) e mantida no Clone e no Change. O conta-gotas do Colour Key não a enxerga.
- Verificações no `SelfTestCaption.cpp` (2, grupo `caption`): ordem com fundo do key e layer, projeto, Change, desligar.
- Testado: grupo `caption` (5 de 5) e a página na demonstração. Selftest completo: 185 verificações passaram (as 4 de RTSP
  que falharam, por a câmera de teste não ter iniciado, passaram repetidas no grupo `rtsp`). **Falta**: escolher a cor pela
  janela de cores e uma chamada de verdade com o celular em pé.

## Mais layouts prontos (2026-12-16)

Para o Wipe Deck (docs/45), são 31: entraram três em tela cheia, quatro com espaço e em tela cheia, cinco (3) e oito (3).

## Mais layouts prontos (2026-12-08)

⚙ do input > Layers > **Layouts**: 27 novos, além dos 6 que já existiam. São 9 de duas janelas (uma grande e uma menor),
1 de três em linha, 9 de seis, 4 de sete (4 em cima, 3 embaixo) e 4 de nove, com e sem margem ou espaço.

- A lista ficou em três colunas de desenhos pequenos, sem nome embaixo, em ordem de número de janelas. O número no
  desenho é o da layer; a layer 0 continua livre para o fundo.
- A imagem nunca estica: numa janela de outra proporção, o que sobra é cortado por igual dos dois lados (Cropping).
- **Três em linha** (2026-12-14, a partir de dois modelos montados pelo usuário, fundo na layer 0): o antigo
  (26,5 % com espaço largo) saiu. Entraram dois:
  - **Three in a row**: três quadrados de 32 % da largura, com 1 % entre eles e nas bordas;
  - **Three in a row, cropped**: três janelas de 31,7 % × 40 % (laterais cortadas), com 1,3 % entre elas.
- **Six, spaced** (2026-12-14, pedido do usuário: janelas maiores, só um espaço pequeno): de 29,6 % com 3,3 % / 4,7 %
  de espaço para 32 %, com 1 % entre as janelas e nas bordas (na vertical o mesmo espaço em pixels, 1,8 % da altura).
- **Large and one / two / three right** (2026-12-14, a partir de um modelo do usuário): janela grande na layer 1
  (76,7 %) e, à direita, uma coluna de 1, 2 ou 3 janelas iguais (layers 2...), com 1 % de espaço entre todas e nas
  bordas. A coluna nunca passa da altura da grande: com uma, ela tem metade da altura, centralizada; com 2 ou 3, elas
  preenchem a altura da grande (`largeAndColumn`).
- **15 removidos** (2026-12-14, escolhidos pelo usuário): Picture in picture; os 9 de uma janela pequena ao lado de
  uma grande (Large and narrow right e Narrow left and large, cada um em 3 versões; Square left; Small left; Tall left,
  spaced); Six, two strips; Six, cropped, margin; Six, cropped, spaced; Seven, small; Nine, small. Ficaram 22.
- Um layout só posiciona as layers que usa. As outras continuam como estavam: ao passar de nove para duas janelas, as que
  sobram têm de ser desligadas na lista.
- Por dentro: `LayerLayouts.*`. `rows()` monta fileiras iguais centradas e `pair()` uma janela grande com uma menor; um
  layout novo é uma linha em `build()`.
- Testado: grupo `caption` do selftest (6 de 6), com a verificação nova "camadas: layouts prontos, cada janela no seu
  lugar" (os 33, lidos nos pixels), e na tela, clicando num layout de seis. **Não testado**: o selftest completo depois
  desta mudança, formato vertical, imagem de câmera ou chamada nas janelas.

## Borda para fora por padrão (2026-12-17)

Ligar a borda de uma layer (ou do input) que ainda não tinha borda já escolhe **Outside** (em volta da imagem). Projetos
salvos com borda por dentro continuam por dentro.
