# Etapa 18 — Input Settings: Colour Adjust e Colour Key (chroma / luma)

Pedido (2026-11-12): "adicionei um vídeo de exemplo com chroma key... nas configurações do input preciso ter essa opção
de fazer o recorte chroma... pode ver como é no programa de referência, mas se quiser pode usar como é nativo no OBS... além disso os
ajustes de branco, cor, saturação... estão em Colour Adjust e Colour Key, para fazer chroma ou luma".

Referência: os textos do programa de referência: páginas **Colour Adjust** (Hue, Sat, Red/Green/Blue,
Auto White Balance, White/Black Stretch, Gain/Lift/Gamma...) e **Colour Key** (Chroma Key, Luma Key, Auto Chroma Key
Presets...). As telas do programa de referência não foram abertas desta vez (o usuário estava usando o programa de referência).

## Como ficou

- **Input Settings → Colour Adjust** (`InputSettingsColour.cpp`), réguas como as da Position:
  - Brightness, Contrast, Gamma, Saturation (−1 = cinza), Hue (graus).
  - **White Balance**: Red, Green, Blue (−1..1: abaixo de 0 tira do canal, acima soma), **Auto White Balance** (deixa a
    imagem que está na tela neutra, "grey world", ignorando o que o key tirou e os extremos) e **Reset**.
- **Input Settings → Colour Key**: **Off / Chroma Key / Luma Key**, Reset.
  - Chroma: Key Colour (Green, Blue, Magenta ou Custom com seletor), Similarity, Smoothness, Spill Reduction
    (faixas e padrões do OBS: 400 / 80 / 100).
  - Luma: Black Level, Black Smoothness, White Level, White Smoothness (o que for mais escuro / mais claro some).
  - Na prévia da página o que foi tirado aparece preto; no Output e sobre outras entradas é transparente.
- Vale onde a entrada aparecer: miniatura, Preview, Output, overlays e **quando ela é layer de outra entrada** (é
  assim que se põe uma pessoa de chroma sobre um fundo).
- Projeto: `"colourAdjust"` e `"colourKey"` na entrada (só o que foge do padrão); o Clone copia.

## Por dentro

- `EngineColour.cpp`: filtros nativos do OBS na fonte da entrada — `chroma_key_filter_v2` ou `luma_key_filter_v2`
  primeiro (vê a imagem da câmera), depois `color_filter_v2`. **Cuidado:** os ids sem `_v2` são as versões 1,
  obsoletas, com outras faixas (a opacidade do color_filter v1 é 0–100: com 1.0 a imagem saía quase preta — achado
  pelo selftest).
- Um filtro só existe enquanto o ajuste não é o padrão. Quando o conjunto muda, os filtros são tirados e recolocados
  na ordem certa (o primeiro adicionado é aplicado primeiro); mudar um valor só atualiza o filtro.
- List: as fotos são desenhadas por duas fontes de imagem próprias; elas recebem os mesmos filtros.
- White balance: o filtro multiplica e soma em luz linear (cores dadas em sRGB); o Auto White Balance calcula os
  ganhos nesse espaço. `Engine::snapshot` lê a imagem (160×90) na GPU só ao apertar o botão.
- `InputSettingsWidgets.hpp`: a régua (label, slider, número, Reset), a prévia e o quadradinho de cor, agora comuns às
  páginas Position, Colour Adjust e Colour Key.

## Testes

- `--selftest` (44 verificações; 4 novas, lendo os pixels): "cor: chroma key verde (e o clone leva junto)", "cor: luma
  key tira o branco", "cor: saturação −1 deixa cinza" (130,130,130), "cor: auto white balance neutraliza" (210,150,90 →
  160,160,153).
- Na tela (`--demo` com o vídeo do usuário `EXEMPLO CHROMA.mp4`, sem tocar no projeto dele): Colour Key → Chroma Key,
  verde, valores padrão: fundo todo fora, cabelo e paletó limpos; como layer 1 da entrada Vermelho: a pessoa sobre o
  vermelho, sem borda verde; Colour Adjust → Saturation −1 na Vermelho: o fundo ficou cinza e a pessoa (layer) continuou
  colorida. Quadros perdidos 0/0/0.
- **Não testado**: Luma Key e Custom/Blue na tela (só selftest/luma); Auto White Balance num vídeo real; câmera ao vivo;
  List com fotos e key; desempenho com várias entradas com chroma ao mesmo tempo.
- **Não feito** (o programa de referência tem): conta-gotas para pegar a cor clicando na imagem, presets de chroma automático, Lift /
  Gamma / Gain por roda de cor, White/Black Stretch, Key/Fill de outra entrada.

## Conta-gotas e fundo do chroma (2026-11-12)

Pedido: "é importante que eu consiga pegar uma amostra do verde igual é no programa de referência, pois nem sempre dá para ter o mesmo
tom" ("dei o verde como exemplo": qualquer cor) e "uma opção de escolher um canal ou asset para ir por baixo do próprio
input que fez o chroma".

- **Conta-gotas**: com Chroma Key ligado, clicar na prévia da página Colour Key pega a cor daquele ponto (média de 5×5,
  lida da imagem **sem** o key, `Engine::sampleColour`) e passa a recortar essa cor (Key Colour = Custom).
  - O chroma do OBS compara só a cor (CbCr), não o brilho. Uma amostra como ela é (um verde mais escuro e apagado) fica
    perto do cinza, e com a Similarity padrão o recorte levava junto o terno, a camisa e a pele (visto na tela com o
    vídeo do usuário: a imagem ficou toda preta). Por isso o conta-gotas usa o **matiz** da amostra com a cor cheia (o
    tom exato daquela tela, mais amarelado ou mais azulado) e ajusta a **Similarity** para 75% da distância entre essa
    cor e o cinza (`ColourKey::similarityFor`; para o verde ≈ 390, quase o padrão). A régua continua livre para ajuste.
- **Background** (na página Colour Key): None, qualquer entrada ou asset, mostrado **por baixo** da própria entrada (o
  que o key tira deixa ver o fundo). Por dentro é a "layer 11" (`Input::KeyBackground`), abaixo da imagem principal;
  usa tudo das layers (proxy, no ar toca junto, projeto, Clone, assets). Na tela as layers continuam 0–9.
- `--selftest` (46): "cor: conta-gotas pega qualquer cor e tira" (um azul-petróleo 40,160,200 amostrado exato,
  recortado, e um cinza continua visível) e "cor: fundo do chroma por baixo, layer por cima" (vermelho no canto, layer
  azul no meio, o Clone leva o fundo).
- Na tela (`--demo` com `EXEMPLO CHROMA.mp4`): clique no verde → Custom, Similarity 389, a pessoa inteira; Background =
  "6 List" → a foto por baixo da pessoa.

## Conta-gotas como o do programa de referência (2026-11-13)

Pedido: "só o conta-gotas não ficou como eu queria... tira o select de cor, deixa a caixa de cor com a opção do
conta-gotas... dali puxa o conta-gotas e seleciona do fundo... é importante que o verde seja visível sempre que for usar
a cor... veja como é no programa de referência" (o usuário pôs o mesmo vídeo no programa de referência, entrada 31).

- **No programa de referência** (visto na entrada 31, Input Settings → Colour Key, sem mudar nada): no topo, a caixa Colour Key, um
  **quadrado com a cor**, o botão do **conta-gotas** e o da paleta. O conta-gotas abre a janela **"Auto Colour Key"**:
  um quadro parado da entrada **sem o key**, em tamanho real com barras de rolagem, e "Select a colour to use as the
  key"; o clique escolhe a cor. A janela foi fechada sem escolher.
- **obsMix agora**: saiu a lista Green/Blue/Magenta/Custom. Fica o **quadrado da cor + Eyedropper** (o quadrado também
  abre). O Eyedropper abre **"Pick Key Colour"**: um quadro parado da entrada sem o key e sem o Background
  (`Engine::pictureWithoutKey`, no tamanho da saída, mostrado até 1280×720), com a cruz no cursor; o clique tira a média
  de 7×7 pixels do quadro inteiro, guarda **a cor como foi clicada** (é ela que aparece no quadrado) e fecha. O clique
  direto na prévia da página deixou de pegar cor.
- Por dentro, o OBS recebe o **matiz** da cor clicada com a cor cheia (`ColourKey::keyFor`) e a Similarity é ajustada
  para não chegar ao cinza (`similarityFor`), como antes.
- Testado na tela com `EXEMPLO CHROMA.mp4`: o quadro apareceu verde; clique no fundo → quadrado com o verde da tela,
  Similarity 389, a pessoa inteira. `--selftest` 46/46.

## Pendência: falhas intermitentes no selftest

Neste dia, com o programa de referência aberto na máquina, "audio sem estalos" falhou em cerca de 1 a cada 3–4 rodadas (1 estalo) e "seek
exato" algumas vezes ("got 0"); as outras verificações passam. As duas rodam antes das novas e já apareciam antes, mas
estão mais frequentes que nos dias anteriores. Próximo passo: medir com o programa de referência fechado e comparar com uma versão
anterior, para saber se algo de hoje (ex.: `restart_on_activate=false` forçado, o fim antecipado do vídeo) mudou isso.

## Chroma key próprio (2026-11-19)

Pedido: "parece que o programa de referência recorta melhor o chroma... o vídeo de exemplo tem o fundo bem uniforme, diferente de
quando faço, que o verde tem algumas nuances e reflexo... no programa de referência é muito mais fácil chegar num resultado melhor".

- **programa de referência** (guia 24, p. 77–78): Tolerance por canal (Red/Green/Blue), "Chroma Key" (régua), "Chroma Key Filter" (tira
  o halo verde e deixa o fundo mais transparente), Anti Aliasing, Auto Chroma Key Presets 1/2/3.
- **Medido antes de mudar** (Python, scripts de simulação no scratchpad): um quadro do vídeo de exemplo com o fundo
  deixado irregular (lado escuro, sombra, ponto de luz estourado, faixa amarelada, canto azulado, ruído, cor 4:2:0 e
  reflexo verde na borda da pessoa); verdade = recorte do quadro limpo.
  - No melhor ajuste o chroma do OBS e a diferença de cor ficam parecidos (erro ~0,5 %); o padrão do OBS (400/80)
    comia a pessoa (o terno e a pele ficam perto do cinza).
  - **Facilidade**: só 2–4 % das combinações de ajuste do OBS ficam boas; com a diferença de cor **normalizada pelo
    brilho**, 31–36 %. Tolerance entre 45 e 75 dá erro ~2 % (faixa larga).
  - Reflexo: o OBS deixa 0,7 de excesso de verde na borda e acinzenta (muda 1,0 no resto); a diferença de cor deixa 0
    e não muda o resto.
- **Feito**: filtro `obsmix_chroma_key` (`ChromaKey.cpp`, shader próprio), no lugar do `chroma_key_filter_v2`:
  - o matiz da cor escolhida é girado para o verde (em volta do eixo do cinza), então serve para qualquer cor;
  - transparência = quanto o pixel é "mais verde que os outros canais" relativo ao próprio brilho e à cor escolhida
    (a cor fica como clicada: o conta-gotas não mexe mais em régua nenhuma);
  - Smooth Edges (3×3); Spill Removal: o verde desce até o maior dos outros canais dentro da pessoa (camisa amarela
    continua amarela) e até a média deles na borda e até ~3 px dela (sem linha oliva);
  - página Colour Key: Key Colour + Eyedropper, **Tolerance** (55), **Softness** (10), **Spill Removal** (100),
    **Smooth Edges**. Projetos antigos com chroma voltam com esses padrões (os números do OBS eram outra coisa).
- **Testado**: selftest 106 (novo: "chroma com fundo irregular": verde médio, sombra, brilho e tom amarelado saem;
  pele, terno e camisa branca ficam; o conta-gotas azul-petróleo também); no app (`--demo`, gancho temporário) a imagem
  irregular e o quadro do exemplo: fundo fora, borda sem verde; 9 cópias com chroma no ar = render 1,2 ms.
- **Não testado**: câmera real com o verde do usuário (só simulação); sobram pontinhos no canto mais escuro da imagem
  de teste (verde quase preto + ruído: subir a Tolerance resolve); Luma Key não mudou (ainda o do OBS).
- Achado: a libobs não transpõe matrizes de efeito; o shader lê as linhas enviadas como colunas.

## Controle fino do chroma (2026-11-30)

Pedido do usuário: o recorte de uma câmera não ficava preciso. Novos controles na página Colour Key:

| Controle | O que faz |
|---|---|
| **Show Matte** | mostra a máscara em preto e branco: branco = fica, preto = sai. Também sai no Output enquanto marcado, e se desliga sozinho ao fechar a janela. Não é salvo. |
| **Clip Black** (0–100) | o que está abaixo vira transparente: tira o véu cinza do fundo |
| **Clip White** (0–100) | o que está acima vira sólido: fecha furinhos na pessoa |
| **Shrink Edge** (-10..10 px) | puxa a borda para dentro (+) ou para fora (-): tira a linha da cor do fundo em volta da pessoa |
| **Edge Blur** (0–10 px) | suaviza a borda; substitui a caixa "Smooth Edges", que equivale a 1 px |

- **Roteiro, que também aparece na página**:
  1. Eyedropper no fundo;
  2. Show Matte;
  3. Tolerance até o fundo ficar preto;
  4. Clip Black até não sobrar cinza nele;
  5. Clip White até a pessoa ficar toda branca;
  6. Shrink Edge 1–2 px;
  7. Edge Blur para suavizar.
- **Shader**:
  - blur numa grade 3x3 com `blur` pixels de espaçamento;
  - shrink pelo máximo (ou, se negativo, mínimo) de 8 vizinhos a `shrink` pixels;
  - níveis da máscara em `clip_black` / `clip_white`.
- **Selftest** (`OBSMIX_SELFTEST_ONLY=assets`): fundo verde com um quadrado branco.
  - A máscara sai branca no quadrado e preta no fundo.
  - Shrink 8 px recorta um ponto a 4 px da borda de dentro.
  - Clip Black 90 tira um ponto meio recortado de um degradê verde → cinza.

## Chroma novo, pelo método do programa de referência (2026-12-07)

Pedido do usuário: "o nosso não está bom... com muito esforço consigo um resultado medíocre"; no programa de
referência o recorte é muito superior. O método dele foi estudado e o miolo do `obsmix_chroma_key` foi refeito
do mesmo jeito (código próprio). Os controles da 2026-11-30 (Tolerance única, Softness, Spill, Clip Black/White,
Shrink Edge, Edge Blur) saíram.

- **Recorte por diferença de cor** (`Chroma Key Filter`), nos valores sRGB do vídeo, com o matiz da cor do key
  girado para o verde:
  - verde "esperado" do pixel = média do vermelho e do azul, mais `(maior − menor)² / 2` (amarelo e azul-claro
    podem ter mais verde e não são confundidos com o fundo; num key azul, só a média);
  - `sobra = verde − esperado`; `alpha = 1 − 2·(sobra / (1 − Threshold))³`;
  - a curva cúbica deixa a pessoa sólida e a borda firme. Pixel escuro não tem como ter muita sobra, então
    sombra, cabelo e terno escuro ficam sem ajuste;
  - spill: a sobra é dividida em 3 partes iguais entre os canais (o brilho total não muda, sem borda escura
    ou oliva).
- **Recorte duro**: pixel dentro de cor do key ± Tolerance Red/Green/Blue (0–255) e, com **Key Gap** (0–64),
  verde acima do vermelho e do azul por essa margem → sai inteiro.
- **Anti Aliasing**: Low = cada vizinho totalmente recortado (16, até 2 px) tira 11,8 % do alpha (borda
  puxada para dentro); Medium / High = na borda, média 3×3 / 5×5 (pontos a 1,5 e 2,5 px). Tudo numa passada
  só (os vizinhos são recortados de novo no shader).
- **Auto Presets** (botões 1, 2, 3; a cor do key fica):
  - 1: filtro ligado, Threshold 70, Key Gap 64, tolerâncias 0, AA Off (é o padrão);
  - 2: igual com Threshold 80 e AA Low;
  - 3: tolerâncias R64 G128 B64 (key azul: R64 G64 B128), Key Gap 16, Threshold 50, AA Off. Com a cor padrão
    (verde puro) o recorte duro não pega um fundo mais escuro; com o Eyedropper no fundo, pega.
- Projeto: `keyFilter` (só se desligado), `threshold`, `keyGap`, `toleranceRed/Green/Blue`, `antiAlias`.
  Projetos antigos abrem no preset 1: os números antigos tinham outro significado.
- **Testes**:
  - selftest completo 173/173. "chroma: Show Matte, Anti Aliasing e Threshold" (no lugar do de Shrink/Clip):
    a borda do quadrado vai de 255 para 74 com AA Low (6 vizinhos recortados: 1 − 6·0,118, o valor calculado);
    o véu meio recortado some com Threshold 90. "chroma com fundo irregular": a sombra do teste passou a
    (30,110,32), porque no preset 1 uma sombra muito escura (18,70,20) fica meio transparente, como no
    programa de referência; no preset 2 ela sai;
  - na tela, com um vídeo real de chroma: presets 1, 2, 3 e AA Medium/High sobre fundo vermelho. Cabelo
    grisalho inteiro, sem contorno verde, terno e camisa sólidos; os botões de preset atualizam as réguas.
  - **Não testado**: câmera ao vivo, fundo azul, desempenho com AA High em várias entradas ao mesmo tempo
    (25 leituras por pixel), e comparação lado a lado com o programa de referência no mesmo quadro.

## Prévia maior na página Colour Key (2026-12-07)

Pedido: "melhore o layout, só preciso ver a tela maior para poder recortar". Colour Key e Background ficaram na mesma
linha, em cima; os controles do chroma, em duas colunas (à esquerda cor, presets, filtro, Threshold e Anti Aliasing;
à direita Key Gap, tolerâncias e Show Matte); as duas explicações viraram uma linha só. Na janela padrão a prévia foi
de 614×345 para 1302×732 px (medido na tela).
