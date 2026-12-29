# Etapa 14 — Títulos (GT) e Data Sources

Pedido (2026-11-11): "sistema de títulos igual é no programa de referência... com opção de puxar dados externos de tabelas de Excel e JSON
para alterar as informações nos títulos... esses títulos entram pelo overlay... e também pode editar".
Depois: um editor de títulos parecido com o GT Title Designer. Decisão do usuário: **formato próprio em JSON**
("acho XML arcaico"); o XML do programa de referência (.gtzip) só é **lido** para importar os títulos que já existem.

## Como o programa de referência faz (levantado)

### Fontes
- Pasta do programa de referência: a pasta de títulos do programa de referência (257 itens: `GT Title`, `GT Text`, `GT Ticker`, `GT ScoreBoard`,
  `GT Timer`, `GT Social`... e títulos XAML antigos), `datasources\` (Excel, GoogleSheets, JSON, RSS, Text, XML).
- Projeto real do usuário e os títulos dele (pastas locais do usuário).
- Ajuda online do programa de referência (DataSources*.html, Title.html, GTTitleDesigner.html, Overlay.html).
- programa de referência Trial aberto para referência (usuário liberou mexer, 2026-11-11): vistos Title Editor, Data Source e Data Sources.

### Formato .gtzip
Zip com `document.xml` (UTF-16), `resources.xml` (mapa de imagens embutidas), `thumbnail.png`, imagens (nome = GUID).
```
Composition Width/Height
  Layer Name Dimensions="w,h,0" Location="x,y,0" → Layer.Composition → Composition (aninhada)
    Rectangle  Name Dimensions Location Radius="rx,ry"  Fill/Stroke = Brush (Color #AARRGGBB, Type="LinearGradient",
               StartPoint/EndPoint 0..1, GradientStop Position Color), Transform Rotate="x,y,z(rad)"
    TextBlock  Name Text FontFamily FontSize FontWeight(DemiBold/Bold/Black) TextAlign VerticalAlign
               TextWordWrapping AutoSize="Shrink" Fill Stroke Effects(Shadow BlurAmount)
    Image      Name Bitmap Source="<guid>\arquivo.png"
    QRCode     Name Dimensions Location   (o texto vem do campo "QR CODE.Text")
  Storyboard (sem Type = TransitionIn) / Type="TransitionOut" / Type="Continuous"
    animações: None, Fly(Direction), FillOffset... com Object Delay Duration Interpolation (CubicEasingInOut...)
```
Os campos editáveis são os elementos com nome: `NOME.Text`, `LOGO.Source`, `QR CODE.Text`.

### Título como entrada (no projeto do usuário)
- Input `Type="9000"`, caminho do .gtzip, `XML=<items><item name="LOTE.Text"><value>09</value>...` (valores atuais),
  `PresetsXML` (presets de texto), `CountdownXML`, `DataSourcesXML` (ligações de campo → fonte de dados):
  `<dataSource name="NOME.Text"><mapper instanceId="…" table="JSON" column="NOME" format="{0}" row="-1"/>`.
- Clique direito: **Title Editor**, **Reload**, e a lista de presets (ex.: "JOÃO DA SILVA, LEILÕES EXEMPLO").
- Vai ao ar pelos botões **1–4 (Overlay)**: clique roda o TransitionIn; clique de novo roda o TransitionOut.
  Clique direito no botão = overlay no Preview.

### Title Editor (clique direito no título → Title Editor) — visto no programa de referência
- Janela "Title Editor: <nome>". À esquerda abas **Text / Images / Color**; abaixo a lista de campos (`NOME.Text`,
  `DESCRICAO.Text`; em Images `LOGO.Source`); embaixo o botão **Live** (verde = digitação vai ao ar na hora).
- Barra de cima: ícones Fonte, diminuir/aumentar fonte, cor, relógio (ticker); **Data Source**; **Spelling**.
- Text: caixa de texto grande do campo selecionado. Images: miniatura + **Browse**.
- **Clocks ▾** (insere relógio no texto): Time of day 24 hour 00-24 `{0:HH:mm:ss}`, 0-24 `{0:H:mm:ss}`,
  12 hour `{0:hh:mm:ss}` / `{0:h:mm:ss}` / com AM PM `{0:h:mm tt}`, Countdown to Time `{0:3:00 PM|HH:mm:ss}`,
  Date International `{0:dd/MM/yy}`, Date USA, data e hora...
- **Countdown** ▶ ⏸ ■ e **Settings** (Duration, Stop Time, Format, Reverse).
- **Presets**: + − Clear Import Export; lista de presets = valores de todos os campos separados por vírgula
  (ex.: "JOÃO DA SILVA, LEILÕES EXEMPLO, <guid>\LOGO-EXEMPLO.png"); clique aplica.

### Data Source (ligação de um campo) — visto no programa de referência
- Data Source (None/fontes), **Manage**, Table (Default), Column (Auto), Row (Selected), Format `{0}`, Preview,
  "Apply to all Fields in this Title", OK/Cancel.

### Data Sources Manager — visto no programa de referência
- Janela "Data Sources": botão **+** (menu Excel/CSV, Google Sheets, JSON, RSS, Text, XML, ZoomChat | Import,
  Export, Remove All) e uma aba por fonte (ANIMAIS, EXTRAS1, EXTRAS2, INFORMACOES).
- Por fonte: URL, erro em vermelho ("ERROR: ..."), Table, **Settings**, **Delete** (confirma), grade com as linhas
  (cabeçalho = colunas; linha selecionada em azul).
- Rodapé: ⏮ ⏭, **Auto Next** + segundos, **Loop**, ⏸ (pausa a atualização), "Update data every N Milliseconds".
- "+ JSON" abre **Edit Data Source**: Name, URL/Filename + Browse, "Convert rows to columns", OK/Cancel
  (a aba já aparece; Cancel deixa uma fonte vazia — no obsMix, Cancel não cria nada).
- Fonte real INFORMACOES: `http://127.0.0.1:18452/operacao.json` (APP GC do usuário), atualiza a cada 200 ms,
  Auto Next 12 s, Loop. Resposta: array de 1 objeto com CONDICOES, LOTE, NOME, INFORMACOES, INFORMACOES_BASICAS,
  ALTURA_PESO, RACA, SEXO, PELAGEM, NASCIMENTO, ALTURA, PESO, GENEALOGIA, VENDEDOR, PACOTES_COBERTURAS (com 
),
  LANCE, LANCE_DOLAR, TOTAL_REAL, TOTAL_DOLAR, PROXIMO, SEGUINTE, SUBSEQUENTE, QRCODE_URL, TELEFONES_*.

### Data Sources (Data Sources Manager)
- Tipos: Excel/CSV (xlsx, xls, ods, csv), Google Sheets, JSON (array de objetos: cada objeto = uma linha),
  XML (URL/arquivo + XPath), RSS, Text.
- Opções: Name, "Use first row as column names", "Convert rows to columns", intervalo de atualização (`timer` ms),
  pausar. Por tabela: **Auto Next** (segundos, Loop). Seleciona a linha clicando nela; todos os títulos ligados mudam.
- Ligação no Title Editor: campo → "Data Source": Table, Column ("Auto" = mesmo nome do campo, senão pela ordem),
  Format (`"Nome: {0}"`), Row (-1 = linha selecionada).
- Atalhos: DataSourceNextRow, DataSourcePreviousRow, DataSourceSelectRow, Auto Next.
- Uso real do usuário: JSON `http://127.0.0.1:18452/operacao.json` atualizado a cada 200 ms com Auto Next 12 s
  (campos LOTE, NOME, INFORMACOES_BASICAS, GENEALOGIA, VENDEDOR, QRCODE_URL); XML de um servidor local (`http://localhost/...`)
  com XPath.

## Plano no obsMix

Formato próprio `.obstitle` (JSON; pode ser zip com `title.json` + imagens). Mesmo modelo do GT: composição,
camadas, retângulo / texto / imagem / QR code, gradiente, sombra, storyboards In / Out / Continuous.

1. **Entrada Title + render** — fonte `obsmix_title`: cada camada é desenhada com QPainter numa thread de trabalho
   (nunca na thread de vídeo) e vira textura; animações (Fly, Fade, Wipe...) são só transformações por quadro na GPU.
   Importar .gtzip → modelo JSON. Add Input ganha a página **Title** (miniaturas, pasta do programa de referência e a do usuário).
2. **Overlay 1–4 com animação** — TransitionIn ao entrar, TransitionOut ao sair, Continuous enquanto no ar.
3. **Title Editor** — lista de campos (texto, imagem), edição ao vivo, presets, Reload.
4. **Data Sources** — Manager com JSON (arquivo/URL, intervalo), Excel/CSV (xlsx: leitor próprio ou QXlsx, MIT),
   Next/Previous/Auto Next/Loop, ligação campo→coluna com Format. Rede e disco sempre fora da thread da interface.
   Depois XML/XPath (o usuário usa), Google Sheets, RSS, Text.
5. **Designer** (tipo GT Title Designer) — editor visual que salva `.obstitle`.

Tudo no projeto (`projectJson`): arquivo do título, valores dos campos, presets, ligações e fontes de dados.

## Feito (2026-11-11)

### Entrada Title (`Title.*`, `TitleSource.*`)
- `Title::load` lê o `.gtzip` (zip via `QZipReader`, header privado do Qt — Qt fixo nas obs-deps; XML decodificado
  pelo BOM porque os arquivos dizem utf-16 e muitas vezes são UTF-8) para um modelo próprio: grupos (Layer, com
  recorte), Rectangle (cantos, contorno, opacidade), Ellipse, Triangle, RightTriangle, TextBlock (fonte, peso,
  itálico, alinhamentos, NoWrap, AutoSize=Shrink, Uppercase), Image (embutida no zip ou arquivo; Stretch ou
  proporcional), QRCode (biblioteca qrcodegen, MIT, em `app/third_party/qrcodegen`), Ticker (texto parado por
  enquanto); pincéis sólido / degradê linear / radial / bitmap / transparente; efeitos Shadow (desfoque) e Skew;
  rotação. Storyboards são lidos e animados (ver "Animações", abaixo). Padrões do GT quando o atributo falta: FontSize 40,
  alinhamento esquerda/topo.
- Não suportado ainda: Mask, Crop/Feather, Bounding, Geometry, animações, Ticker rolando.
- `obsmix_title`: configurações `file`, `values` (JSON "CAMPO.Text"/"CAMPO.Source" → valor) e `presets`.
  Cada fonte tem uma thread de trabalho que carrega e desenha (QPainter) e sobe a textura; a thread de vídeo só
  desenha a textura pronta. Medido no `--selftest`: 30 trocas de texto no Overlay 1 → 0 quadros perdidos.
- Ferramenta: `obsmix.exe --render-title <arq.gtzip> <saida.png> [CAMPO=valor ...]` — comparado com o
  `thumbnail.png` dos próprios arquivos (títulos do programa de referência e os do usuário): praticamente igual.
- Formato próprio em JSON (decisão do usuário) virá com o editor visual (etapa 5); hoje o modelo é só em memória.

### Add Input > Title (`AddInputTitle.cpp`)
- Caminho + Browse, abas por pasta dos títulos do programa de referência instalado (GT Title primeiro, GT ScoreBoard,
  GT Social...) + **Recent** (histórico do obsMix), grade de miniaturas (o `thumbnail.png` de cada `.gtzip`, lido
  numa thread) sobre fundo xadrez com selo "GT". Duplo clique adiciona. Soltar um `.gtzip` na janela também.

### Title Editor (`TitleEditor.*`)
- Clique direito no título → **Title Editor** (ou Input Settings → Title Editor). Campos à esquerda na ordem do
  programa de referência (textos do elemento de cima para baixo, depois imagens), editor do campo à direita (texto; imagem com Browse
  e Default), **Live** (verde: cada tecla vai ao ar; desligado: aplica ao sair do campo/fechar), **Presets**
  (+ salva todos os campos, − remove, Clear; clique aplica). Uma janela por título.
- **Editar um preset** (2026-12-07): clique nele (os valores vão para os campos e para o título, como antes), mude os
  campos e clique em **Save Preset**. O botão só acende quando há mudança a guardar. Sem clicar nele o preset fica como
  era, para um ajuste rápido no ar não estragar o cadastro. Campos ligados (data source, relógio, countdown) mantêm no
  preset o valor que ele já tinha. Verificação no selftest (`OBSMIX_SELFTEST_ONLY=title`).
- Falta: abas Text/Images/Color, fonte/cor/tamanho, Clocks, Countdown, Import/Export de presets (Data Source já feito, ver abaixo).

### Próximo
- Animações dos storyboards no Overlay (TransitionIn/Out, Continuous, DataChange).
- Data Sources (JSON e Excel/CSV, XML; Next/Previous/Auto Next/Loop; ligação campo→coluna).

### Data Sources (2026-11-11) — `DataSource.*`, `EngineData.cpp`, `DataSourcesWindow.*`, `DataBindingDialog.*`
- Menu vermelho ☰ (canto inferior direito) → **Data Sources...**: "+" (Excel/CSV, JSON), aba por fonte, endereço e
  erro, grade de linhas (clique seleciona), Settings, Delete, ⏮ ⏭, Auto Next + segundos, Loop, ⏸, "Update data every".
- JSON: lista de objetos (ou um objeto), colunas na ordem do arquivo. CSV (`,` `;` tab, aspas, UTF-8/Latin-1) e
  .xlsx (QZipReader; abas = Table). Web via QNetworkAccessManager assíncrono; leitura de arquivo e parse em thread.
  Arquivo só é relido se mudou (tamanho/data).
- Title Editor → **Data Source**: fonte, Manage, Table, Column (Auto = coluna com o nome do campo), Row
  (Selected ou fixa), Format `{0}`, Preview, "Apply to all Fields" (só campos com coluna de mesmo nome).
  Campo ligado mostra ⛁ e "From data source ...". Ligações nas configurações do título; fontes no projeto.
- Testado com o APP GC do usuário (`http://127.0.0.1:18452/operacao.json`): título no ar com 09 / NETUNO DA
  LAGOA DOURADA / JUMENTO | MACHO | PAMPA. `--selftest`: JSON + CSV ligados e Next (16 verificações).
- XML (2026-11-12): XPath simples (`/a/b`, `//b`, `*`, `[@attr='valor']` (vários), `[@attr]`, `[n]`); cada elemento
  escolhido é uma linha; colunas = atributos, filhos (repetidos numerados: item, item2) e o texto ("Text").
- https: o plugin TLS do Qt (`tls/qschannelbackend.dll`) é copiado para junto do obsmix.exe no build.
- Testado na tela: Excel real do usuário (`CADASTRO DOS ANIMAIS.xlsx`: abas, acentos, 13 linhas), Auto Next 1 s,
  JSON por https. `--selftest`: JSON, CSV, Next e XML/XPath (17 verificações).
- Decisão do usuário (2026-11-12): Google Sheets, RSS e Text **não** serão feitos — só Excel e JSON (XML já existe).
- Falta: imagens por URL, "Convert rows to columns", Table por ligação (hoje usa a
  aba atual da fonte), atalhos DataSourceNextRow etc. (não há sistema de atalhos ainda).

## Formato próprio `.obstitle` e exemplos próprios (2026-11-12)
- Pedido: nada proprietário do programa de referência — "fazer igual mas não usar a mesma coisa". O formato nativo é **`.obstitle`**
  (JSON, `TitleFile.cpp`; estrutura comentada no topo do arquivo): texto puro (imagens = arquivos ao lado) ou zip
  com `title.json`, `thumbnail.png` e `images/` (`Title::save` grava zip).
- Exemplos com desenho próprio em `app/titles/` (copiados para `titles/` ao lado do obsmix.exe no build): Auction
  Lot, Corner Bug, Headline Bar, Lower Third - Clean, Lower Third - Gradient, Message, Scoreboard, Simple Text (texto branco com sombra no centro). Fonte Arial.
- Add Input > Title: abas **Examples** e **Recent**; não lê mais a pasta do programa de referência; sem o selo "GT".
- `.gtzip` continua só como **ponte temporária** (os títulos que o usuário já tem); **sai no final** junto
  com as outras referências ao programa de referência. O usuário vai readequar o APP GC dele ao nosso sistema.
- `--selftest` usa um título `.obstitle` (texto → salvo como zip → aberto). Numa rodada, "seek exato" falhou uma vez
  (19,4 s em vez de 20 s) e passou nas seguintes: observar.
- Pacotes gratuitos de lower thirds para OBS são, em geral, páginas HTML (fonte Navegador), não servem para o nosso
  formato; se o usuário achar algum com licença livre, dá para converter à mão para `.obstitle`.

## Title Editor: botões de dados mais claros, data/hora e contagem regressiva (2026-11-13)

Pedido: "tem dois botões Data Source... fica confuso... diferenciar (nome e cor)... adicionar um jeito de pegar data e
hora atual e a opção de criar tempo regressivo e atribuir a um texto" (no programa de referência: Countdown Settings com Duration, Stop
Time, Display Format, Reverse; e os botões Clocks / Countdown do Text Editor).

- Os dois botões do topo agora são diferentes:
  - **Edit Data Sources…** (botão comum, igual a Start/Pause): abre a janela das fontes de dados (adicionar/editar
    Excel/CSV, JSON).
  - **Link Field** (azul, com menu): o que preenche **este campo** — **Data Source Column…** (a janela de ligação de
    antes), **Date / Time…**, **Countdown…**, e **Unlink (type the text)**.
  - Na lista de campos, um campo ligado mostra um **ícone plano branco** (estilo Font Awesome, desenhado em `Icons.cpp`:
    `Database`, `Clock`, `Stopwatch`); a linha de baixo do título diz de onde vem o valor, e o texto fica só leitura.
  - A lista e o título mostram **o nome do componente** ("Headline", não "Headline.Text": os títulos são nossos, em
    JSON; o ".Text" é só como o campo é endereçado por dentro).
- **Date / Time**: um formato (HH:mm:ss, HH:mm, dd/MM/yyyy, dd/MM/yyyy HH:mm:ss, "dddd, d 'de' MMMM", "dddd, d 'de' MMMM, HH:mm:ss"... ou digitado) com exemplo ao vivo.
  **Language**: língua dos nomes de mês e dia da semana — "System" (padrão, a do Windows/Linux: pt-BR aqui) ou
  pt-BR, pt-PT, en-US, en-GB, es-ES, es-AR, fr, it, de (`TitleBinding::language`, salvo no projeto; `QLocale`).
  Antes saía sempre em inglês. `--selftest` "titulo: data na lingua escolhida" (MMMM: pt_BR "novembro", en_US
  "November"; 52 verificações). O diálogo em si não foi aberto na tela.
- **Countdown**: **Duration** (ex.: 00:05:00) ou **Until the time** (ex.: 20:30:00, conta até essa hora do dia, sempre
  ao vivo); Display HH:mm:ss / mm:ss / ss (a maior unidade não "vira": 90 min em mm:ss = 90:00); **Count up** (de 00:00
  até a duração). Com duração, aparecem **Start / Pause / Reset**; ao chegar ao fim, para (Start recomeça).
  Arredonda para cima (4,2 s faltando mostra 5; 0 só no fim).
- Por dentro: `TitleBinding::Kind` (Data / Clock / Countdown) salvo no "bindings" do título (projeto e Clone levam
  junto); `EngineTitleTime.cpp` calcula 4×/s e só manda ao título o que mudou (um relógio com segundos redesenha o
  título uma vez por segundo). O estado de uma contagem (rodando, quanto já contou) não é salvo: o projeto reabre com
  ela parada no começo.
- `--selftest` (51): "título: data/hora no campo" (ano atual), "título: contagem regressiva" (10 → 09 após 1,3 s),
  "título: pausa e reset da contagem". Na tela (`--demo` + "Simple Text"): Countdown 5 min → Start → 04:57 após ~3 s;
  Date / Time → 13:40:33 (igual ao relógio do sistema).
- Não feito: atalhos/API para Start/Pause/Reset da contagem (só no Title Editor), "Display 00:00:00 when stopped" do
  programa de referência.

## Browse do Add Input > Title mostra os .gtzip (2026-11-16)

- O filtro padrão do Browse era só `*.obstitle`; os títulos GT só apareciam escolhendo "All files".
- Agora o filtro padrão é "Titles (*.obstitle *.gtzip)". O campo do caminho diz "(.obstitle or GT .gtzip)".
- Testado na tela: numa pasta de títulos do usuário, os 8 `.gtzip` aparecem direto.

## Animações dos títulos GT (2026-11-16)

O título anima: entrada, saída, animação contínua e troca de texto. As instruções vêm
do próprio `.gtzip` (`<Storyboard>`); no `.obstitle` ficam em `"storyboards"` (ver o comentário no
topo de `TitleFile.cpp`).

**Medido no programa de referência** (o título `GC-PADRAO-2.gtzip` no Overlay 1 do programa de referência, `TitleBeginAnimation`
pela API, tela capturada quadro a quadro):

| Animação | Como é |
|---|---|
| sem `Duration` | dura **1 s** (o leitor usava 0,5) |
| curva | linear, se o arquivo não disser outra (`CubicEasingIn`…) |
| Fade | opacidade 0 → 1 (entrada), 1 → 0 (saída) |
| Fly | sem direção: entra pela esquerda (começa com a borda direita na borda esquerda da tela) e sai pela esquerda; Right/Top/Bottom do lado dito |
| Reveal `Right` | uma borda reta abre da direita para a esquerda |
| ZoomFade | esmaece e começa ~10 % maior |
| RotateContinuous | giro de moeda (eixo vertical); Speed = voltas por segundo |
| FillOffset | o preenchimento corre para a direita ~1 largura da caixa por segundo; degradê espelhado |
| None | nada (o logo com `None Speed=0.05` fica parado) |
| saída | o que não tem animação de saída fica; o Overlay tira depois |

Não medido (o programa de referência não desenhou no Preview o único título que usa): **Expand**. Feito como
"cresce a partir do lado oposto à direção" (padrão: para a direita).

Também corrigido: degradê sem `StartPoint` começa em (0,0), como no WPF/GT (82 degradês dos títulos
do usuário só têm `EndPoint`). Antes começava no meio da caixa, e o fundo parecia correr duas vezes
mais rápido.

**Quando toca:**
- Entrada: quando o título vai ao ar (Output ou Overlay), em `Engine::goingOnAir`. O `activate`
  da fonte não serve: o Engine mantém todos os inputs ativos.
- Saída: o Overlay Out toca a saída e só tira o título quando ela termina (`toggleOverlay`, com
  contador para o caso de o operador apertar de novo durante a espera).
- Contínuas: sempre.
- Troca de texto (`DataChangeOut`/`DataChangeIn` de um campo): no ar, quando o campo muda. A saída
  usa o texto antigo, a entrada o novo.
- Fora do ar (Preview), o título mostra o desenho parado.

**Como, sem pesar no ao vivo:**
- A thread do título desenha cada elemento animado numa textura própria (`Title::sprites`). Os
  elementos parados entre eles vão juntos numa textura só. Só redesenha quando os valores mudam.
- A cada quadro, a thread de vídeo só compõe as texturas com opacidade, posição, escala e recorte
  (`TitleAnim::Plan::pose`, shader próprio com opacidade).
- O FillOffset é redesenhado pela thread do título no ritmo do vídeo, só enquanto aparece; a
  thread de vídeo só envia a imagem pronta para a textura.

**Medido no obsMix** (o mesmo título no Overlay 1, `--demo`):
- a entrada, a saída e o fundo correndo batem com as capturas do programa de referência (fundo: repete a cada
  2,05 s; no programa de referência, 1,96 s);
- no ar, 15 s: tempo de render 1 ms, nenhum quadro perdido, CPU do obsMix 6 %.

**Selftest:** 3 verificações novas (`SelfTestTitle.cpp`):
- as fórmulas, contra os números do programa de referência;
- a barra esmaece ao entrar no Overlay;
- a barra esmaece na saída antes de o Overlay tirar o título, e volta ao desenho; sem perder
  quadros.

**Não testado:**
- a troca de texto na tela (só pelas fórmulas e pelo selftest);
- o Expand contra o programa de referência;
- títulos animados como layer de outro input (a entrada não toca ali).
- No primeiro teste houve uma parada de 957 quadros, uma vez, logo depois de compilar. Não se
  repetiu em quatro aberturas seguidas (0–1 perdido); causa não achada.

## Reload do título (2026-11-16)

- Botão direito no input de título > **Reload**. O arquivo é lido de novo e o título é redesenhado
  na thread do próprio título, sem recriar o input e sem tirar do ar. Os textos digitados
  continuam. Para quando o GC "trava", como se faz no programa de referência.
- Testado na tela (`--demo`, `GC-PADRAO-2` no Overlay 1): a barra de status mostrou
  "GC-PADRAO-2: reloaded" e o título continuou na tela.
- Não medido: quadros perdidos no Reload. A barra mostrou 22 perdidos na sessão inteira (abertura,
  Add Input, Overlay, menu); não separei quanto foi do Reload.

## Transparência dos degradês e logo em cubo (2026-11-17)

Título de teste: um lower third `.gtzip` do usuário.

- **Transparência:** ponto de degradê sem `Color` é transparente, como no WPF/GT. O leitor usava
  branco, e o fundo que deveria sumir no fim ficava opaco. Conferido com `--render-title`: a
  opacidade cai até 9 na ponta.
- **Cubo:** imagem com `<Image.Geometry><Geometry Type="Cube"/>` e a profundidade em `Dimensions`
  (3º número). Com `RotateContinuous`, gira como uma caixa em torno do eixo vertical, com a mesma
  imagem em cada face. Vista de frente, sem perspectiva nem sombra nas faces. Com `None`, fica
  parada, como no programa de referência (o logo do GC-PADRAO-2).
  - Testado no app: o logo gira, com duas faces visíveis e largura variando; uma volta a cada 20 s
    (Speed 0.05).
  - Não comparado com o GT/programa de referência: perspectiva, sombra e o significado de `Position="0.45"` no
    Bitmap (ignorado).
- No `.obstitle`: `"cube": true, "depth": 165`.
- Selftest: 85/85.

## Troca de texto com Live ligado (2026-11-17)

- Problema (visto pelo usuário no LANCE do GC-PADRAO-2): o valor novo aparecia antes, e depois
  fazia o fade. Com "Live" ligado no Title Editor, cada tecla é uma troca. Cada tecla reiniciava a
  animação, e o "texto antigo" guardado já era o do meio da digitação.
- Agora:
  - enquanto o valor antigo some (DataChangeOut), novas teclas não reiniciam a animação;
  - o "antigo" é o que estava na tela quando a troca começou;
  - o valor mais novo entra no DataChangeIn.
- Testado: selftest 85/85. Não testado na tela, digitando no Title Editor.

## Valores cadastrados no menu do botão direito (2026-11-17)

- O que se cadastra no Title Editor (a lista de presets do título) aparece no topo do menu do
  botão direito do input de título. Fica na mesma caixa com rolagem da List: no máximo 12 linhas, e
  o valor que está na tela vem marcado. Um clique troca o GC na hora (`setTitleValues`), como no
  programa de referência.
- Cada linha mostra os textos do preset na ordem dos campos, separados por vírgula. As imagens
  ficam de fora.
- Testado no projeto do usuário (LOWERTHIRD, 5 cadastros): o menu mostrou os 5, com o 5º (o da
  tela) marcado. Escolher o 1 trocou o NOME para "GUILLERMO SANCHEZ" (conferido pela API); voltar
  ao 5 restaurou o valor anterior.

## Title Designer, etapa 1: animações próprias, em JSON (2026-11-19)

Pedido: "o GT não está 100% compatível com as animações, então vamos construir o nosso... JSON,
nosso próprio sistema, melhor que o programa de referência e o GT Title". Esta é a base do Title Designer (plano de
4 etapas abaixo). O formato `.obstitle` já era JSON; o que mudou é o **modelo de animação**.

**Antes:** cópia do GT. "Storyboards" soltos (TransitionIn, Continuous...) apontando para os
elementos pelo nome.

**Agora (formato versão 2):** cada elemento guarda as próprias animações (`Title::Motion`,
`TitleAnim.cpp`):

```json
"animations": {
  "in":   [ {"effect": "slide", "direction": "left", "delay": 0, "duration": 0.5, "easing": "cubicOut"},
            {"effect": "fade", "duration": 0.3} ],
  "out":  [ {"effect": "wipe", "direction": "right", "duration": 0.4} ],
  "loop": [ {"effect": "spin", "speed": 0.2} ],
  "changeOut": [ {"effect": "fade", "duration": 0.2} ],
  "changeIn":  [ {"effect": "fade", "duration": 0.2} ]
}
```

| Fase | Efeitos | `amount` |
|---|---|---|
| `in` / `out` | `fade`; `slide` (left/right/up/down); `zoom`; `grow` (abre para um lado); `wipe` (descobre para um lado); `rotate` | slide: distância em px (0 = de fora da tela); zoom: escala de partida (0 = do nada, 1.1 = de 10 % maior); rotate: graus (padrão 90) |
| `loop` | `spin` (moeda; cubo gira como caixa), `scroll` (degradê corre), `blink`, `pulse` | pulse: quanto cresce (padrão 0.05) |
| `changeOut` / `changeIn` | os mesmos de in/out | |

- **Vários efeitos ao mesmo tempo** no mesmo elemento se somam (fade + slide...), cada um com o
  próprio atraso, duração e curva.
- **Curvas** (`easing`): `linear`, ou sine, quad, cubic, quart, quint, expo, circ, **back**
  (passa um pouco do ponto e volta), **bounce**, **elastic**, cada uma com In / Out / InOut
  (`cubicOut`, `backOut`...).
- **Troca de valor:** toca no elemento cujo valor mudou **e nos grupos que o contêm**. Ex.: o
  grupo do lance some e volta quando o texto do lance muda.
- **Novos em relação ao GT:** `rotate`, `pulse`, `slide` com distância, `zoom` com escala de
  partida, curvas back / bounce / elastic, troca de valor no grupo.

**Compatibilidade:**
- `.gtzip` e `.obstitle` versão 1 são convertidos ao abrir para o modelo novo
  (`TitleConvert.cpp`), com os números medidos no programa de referência: Fly → slide de fora da tela, Reveal
  Right → wipe para a esquerda, ZoomFade → fade + zoom de 1,1, RotateContinuous → spin, FillOffset
  → scroll, Blink → blink, Expand → grow.
- Ao salvar, sai sempre a versão 2.

**Testado (selftest):**
- "animações como no programa de referência": o título de teste em formato antigo (storyboards) passou igual, já
  convertido.
- Nova, "animações próprias...": slide 200 px com cubicOut (25 px na metade), wipe, zoom com
  backOut (passa de 1), pulse 1,1, grow para a esquerda, rotate 45° na metade, troca de valor do
  texto animando o grupo. Os mesmos números depois de salvar e ler de novo.
- "anima ao entrar / sai do Overlay": no ar, sem perder quadros.

**Não testado:** os títulos .gtzip do usuário na tela depois da conversão (a conversão segue as
mesmas contas de antes); `rotate` e `pulse` desenhados no ar (só a conta foi verificada).

### Plano do Title Designer (próximas etapas)
1. ✅ Animações próprias em JSON (esta).
2. ✅ Janela do Designer (abaixo), aberta pelo menu vermelho:
   - ferramentas com nome escrito (Text, Rectangle, Ellipse, Image, QR Code);
   - tela no centro (arrastar, redimensionar, girar);
   - à direita, camadas (olho, cadeado, arrastar para reordenar) e propriedades do item escolhido;
   - aba de animação com linha do tempo e botão de prévia;
   - desfazer / refazer; abre .obstitle / .gtzip, salva .obstitle.
3. ✅ Importar PSD com as mesmas camadas e textos editáveis (leitor próprio, 2026-12-14; seção abaixo).
4. Ligação com o obsMix: "Edit in Designer" num input de título, que se atualiza ao salvar.

## Title Designer, etapa 2: a janela (2026-11-19)

**Menu vermelho (embaixo à direita) → Title Designer...** Uma janela só para o app inteiro
(`TitleDesigner.*`, `TitleCanvas.*`, `TitleDesignerPanels.*`).

**Topo:** New, Open... (.obstitle e .gtzip), Save, Save As... (sempre .obstitle), Undo, Redo,
Preview (In → 1,5 s parado → Out) e o tamanho do título.
- Abrir e salvar rodam numa thread de trabalho.
- Um .gtzip aberto é salvo como título novo do obsMix (Save pede o nome).

**Esquerda:** botões com o nome escrito.
- Text, Rectangle, Ellipse, Triangle, Image..., QR Code, Group.
- Duplicate, Delete.
- A imagem vai para dentro do título (salva junto); é lida numa thread de trabalho.

**Centro (a tela do título):**
- Fundo xadrez = transparente.
- Clique escolhe o item da frente (itens travados não são escolhidos).
- Arrastar move:
  - encaixa nas bordas e no centro da tela e nas bordas e centros dos outros itens, com linha
    guia rosa;
  - Alt desliga o encaixe.
- 8 alças redimensionam (Shift no canto mantém a proporção).
- A bolinha acima gira (Shift: de 15 em 15°).
- Setas movem 1 px (Shift: 10); Delete apaga; Esc tira a seleção.
- Duplo clique num texto vai para a caixa de texto.
- Atalhos: Ctrl+Z / Ctrl+Y (ou Ctrl+Shift+Z), Ctrl+S, Ctrl+D (duplica).

**Direita, em cima: Layers.**
- A camada da frente fica no topo (como no Photoshop).
- Colunas Show (olho) e Lock (trava).
- Arrastar reordena, ou põe dentro de um grupo (só grupos aceitam).

**Direita, embaixo: Properties.** Só o que o item escolhido tem:
- Nome (sempre único; campos e data sources acham pelo nome);
- X, Y, largura, altura, opacidade, rotação;
- texto; fonte, tamanho, negrito, itálico, MAIÚSCULAS, encolher para caber, quebrar linha,
  alinhamento;
- preenchimento: nenhum / cor / degradê (2 cores e ângulo);
- borda; cantos arredondados; sombra (cor, desfoque, deslocamento);
- imagem: esticar ou manter a forma.

Cada mudança é um passo do Undo. Arrastar ou digitar num número é um passo só.

**Direita, embaixo: Animation.**
- Fases: In, Out, Loop, Change: old, Change: new, cada uma com uma frase do que faz.
- Lista de efeitos, com Add effect, Remove e Play (toca a fase na tela).
- Para o efeito escolhido:
  - efeito e direção (só quando o efeito usa);
  - "Starts after" e "Lasts";
  - "Movement" com nomes simples: Steady, Gentle, Smooth, Overshoot, Bounce, Elastic... ·
    speeds up / slows down;
  - o valor do efeito com o nome certo (distância, tamanho de partida em %, graus, quanto cresce);
  - vezes por segundo (Loop).
- **Ready-made...** dá In e Out prontos de uma vez:
  - Fade, Slide da esquerda ou da direita, Rise from below;
  - Pop (zoom com overshoot), Wipe, Grow, Drop com bounce;
  - "No animation".
- Num grupo: "dar aos itens de dentro o mesmo In / Out, um depois do outro" (0,1 s de
  intervalo).
- **Linha do tempo** da fase para o título todo:
  - uma linha por item, com uma barra do início ao fim;
  - um traço acompanha a prévia;
  - clicar numa linha escolhe o item.

**Testado no app (`--demo`):**
- Abriu pelo menu vermelho.
- Text e Rectangle adicionados; as camadas mostram o da frente no topo.
- Arrastar o retângulo: encaixou a borda no centro (Y = 540).
- "Ready-made → Pop" e Play: o retângulo cresce, passa um pouco do tamanho e assenta (quadros
  capturados).
- Aberto um GC `.gtzip` do usuário:
  - desenho igual;
  - grupo e campos nas camadas;
  - Preview tocou a animação convertida do GT (wipe e fade em sequência, WhatsApp deslizando,
    logo girando).
- Save As `.obstitle`: o JSON tem `version 2`, as animações em cada elemento, sem
  `storyboards`, e as imagens dentro.
- Fechar o obsMix com o Designer aberto:
  - antes, a janela segurava o processo aberto (corrigido);
  - agora fecha junto e pergunta se há mudanças não salvas.
- Selftest completo: tudo PASS, menos o "seek exato" antigo.

**Não testado:**
- arrastar camadas na lista (reordenar e pôr em grupo);
- redimensionar e girar pelas alças;
- Undo/Redo pelo teclado;
- a sombra e o degradê editados;
- um título salvo aqui posto no ar como input. O formato é o mesmo do selftest, que passa no ar.

**Limites desta etapa:**
- Na prévia, o fundo em degradê correndo (scroll) fica parado; no ar ele corre.
- O cubo gira como uma face só.
- Trocar a imagem de um item de imagem: ainda não (apagar e pôr de novo).

## Title Designer com layout de Photoshop (2026-11-19)

Pedido: "melhore o layout... like a photoshop com os iconezinhos".

- **Ícones brancos e planos** (`IconsDesigner.cpp`): mover, texto, retângulo, elipse, triângulo,
  QR, imagem, grupo, duplicar, lixeira, olho, cadeado, desfazer / refazer, novo, abrir, salvar,
  ajustar, alinhamentos, negrito / itálico. Cada ícone tem o nome escrito embaixo ou ao lado, já
  que o obsMix não tem dicas ao passar o mouse.
- **Barra de cima:** New, Open, Save, Save As, Undo, Redo, Preview.
- **Barra de opções** (`TitleOptionsBar.*`), como a do Photoshop:
  - ícone e nome do item, X, Y, W, H e ângulo;
  - num texto: fonte, tamanho, B, I e alinhamento em ícones;
  - em texto e formas: a cor.
- **Coluna de ferramentas** à esquerda:
  - Move, Text, Rectangle, Ellipse, Triangle e QR Code são ferramentas: escolher e **arrastar na
    tela desenha o item**. Um clique sem arrastar põe um do tamanho padrão ali. Depois volta para
    Move.
  - Image e Group adicionam na hora.
  - Duplicate e Delete.
- **Tela:**
  - Ctrl + roda dá zoom no ponto do mouse;
  - a roda move a vista (Shift: para os lados);
  - botão do meio ou Espaço + arrastar move a vista;
  - embaixo: zoom em %, Fit, 100% e a posição do mouse em pixels do título.
- **Direita:** painéis PROPERTIES e LAYERS com cabeçalho escuro.
  - As camadas têm o ícone do tipo, o olho (mostrar) e o cadeado (travar), clicáveis.
  - Embaixo, Group, Duplicate e Delete.
- **Embaixo da tela: TIMELINE · ANIMATION**, na horizontal:
  - fases e lista de efeitos;
  - o efeito escolhido;
  - a linha do tempo do título inteiro.
- `--designer[=arquivo.obstitle]` abre o Designer ao iniciar.

**Corrigido junto:** um .gtzip salvo como .obstitle perdia as imagens ao reabrir. O GT usa nomes
"pasta\arquivo" e o zip grava "pasta/arquivo"; agora a leitura aceita os dois.

**Testado (`--demo --designer=...`):**
- Os cliques e as capturas foram mandados à janela do obsMix sem trazê-la para a frente
  (PostMessage / PrintWindow), para não atrapalhar o usuário.
- Abriu o GC do usuário salvo como .obstitle, com as imagens.
- A ferramenta Rectangle desenhou com arrasto: barra de opções, Properties e Layers mostraram o
  item novo, e a ferramenta voltou para Move.
- Botão 100%: zoom no centro.
- Selftest completo:
  - 1 falha, um estalo na troca de vídeo da List (áudio, não mexido aqui; já passou várias vezes);
  - nesta rodada o "seek exato" passou.

**Não testado:**
- Ctrl + roda e Espaço + arrastar (mensagens de roda não chegam sem foco);
- os botões de alinhamento e negrito na barra;
- clicar no olho e no cadeado.

## Safe area no Title Designer (2026-11-19)

- Botão **Safe area** na barra embaixo da tela: liga e desliga, e é lembrado
  (`titleDesigner/safeArea`).
- Desenha as áreas de segurança de TV (EBU R 95):
  - **Action safe 93%** em amarelo;
  - **Title safe 90%** em azul;
  - uma cruz no centro.
- Com a área ligada, arrastar um item também encaixa nas bordas das duas áreas.
- Testado (`--demo --designer=`): o botão liga as áreas sobre o GC do usuário e continua ligado
  ao reabrir.
- Não testado à mão: o encaixe nas bordas das áreas ao arrastar.

## Troca de valor: "o novo aparece antes do efeito" (2026-11-19, não reproduzido)

Reclamação: ao lançar 1200 com o preço em 200, o 1200 aparece rápido e só depois vem o fade.

**Medido, quadro a quadro, com o título no Overlay 1:**

| Teste | Resultado |
|---|---|
| Título de teste, `setTitleValues` | o valor novo só aparece aos ~440 ms, depois do antigo sumir (0,4 s) |
| `GC-PADRAO-2.gtzip` (o CARACTERES do usuário), LANCE trocado direto | o 2.250,00 some e só depois entra o novo |
| `TESTE OBS.obstitle` e `GC-PADRAO-2.gtzip` pelo caminho real | nenhum quadro com o valor novo antes de ~0,6 s; o antigo vai sumindo e depois o novo entra |

- O "caminho real" é o mesmo do APP GC: Data Source JSON por HTTP, lida a cada 100 ms, com o
  LANCE ligado à coluna LANCE e o JSON trocado como o app troca.
- Desenhar o GC leva 15–20 ms, bem menos que o fade.
- Não achei onde o valor novo vaza.

**Selftest:** verificação nova, "troca de valor sai com o antigo e só depois entra o novo". Mede o
título quadro a quadro e falha se o valor novo aparecer antes de o antigo sumir. Rodada completa:
98 PASS.

**A confirmar com o usuário:** onde foi visto (obsMix ou programa de referência; qual título; como estava no ar).

### Achado e corrigido: digitar no Title Editor com Live (2026-11-19)

O usuário mostrou o caminho: GC no Overlay, Title Editor, mudar o valor.

**Causa:** com **Live** ligado (o padrão), o editor mandava o valor a cada tecla. Digitando
"1.200,00" sobre "2.250,00", o título recebia "1", "1.", "1.2"... Cada pedaço que chegava depois do
fade de saída virava uma troca nova. Medido no GC de um cliente (GC-PADRAO-2, campo LANCE): o
2.250,00 começava a sumir, voltava inteiro, aparecia "1.200" pela metade, sumia de novo e só no fim
entrava o 1.200,00.

**Correção** (`TitleEditor.cpp`, `TitleSource::hasChangeAnimation`):
- Num campo com animação de troca (no elemento ou num grupo que o contém), o Live espera 0,6 s sem
  digitar e manda o valor uma vez só: o antigo sai e o novo entra inteiro.
- Campos sem animação continuam indo ao ar a cada tecla.
- Trocar de campo ou fechar o editor manda na hora o que estava digitado.

**Medido (a mesma digitação, uma tecla a cada 120 ms, no GC de um cliente):**

| | O que aparece no ar |
|---|---|
| Antes | 2.250,00 some, volta, "1.200" pela metade, some, 1.200,00 |
| Agora | 2.250,00 parado enquanto digita, sai com fade, 1.200,00 entra com fade |

**Selftest:** nova verificação "digitar no Title Editor (Live) não mostra o valor pela metade".
- Sem a correção ela falha: o valor novo chegava a alpha 119 durante a digitação.
- Com a correção passa: o antigo fica em 255 e o novo em 0 até a troca.
- Rodada completa: só falhou o estalo intermitente da List (áudio, não mexido aqui).

O resumo anterior ("não reproduzido") valia para Data Source e API, que mandam o valor inteiro.

### Achado e corrigido: duas trocas quase juntas (2026-11-19)

O usuário: "continua... o meu app de GC troca o valor de uma vez e dá o mesmo bug".

**Causa** (`TitleSource.cpp`):
- O título guardava **uma** foto só do "valor antigo" (`previous`), para todas as trocas.
- Quando uma segunda troca começava enquanto a primeira ainda saía, a foto passava a ser o quadro
  de agora, que já tinha o valor **novo** da primeira. A primeira troca então mostrava o valor novo
  no lugar do antigo, antes do efeito.
- No projeto do usuário, a Data Source TELEFONES troca WHATSAPP e DESC WHATSAPP sozinha a cada 7 s
  (Auto Next), com animação de troca. Um lance que cai perto disso dá o defeito.

**Correção:**
- Cada troca guarda a própria foto do valor antigo (`Change::old`). Os quadros são compartilhados
  (`FramePtr`) e o último que os usa os apaga.
- Os quadros nunca são apagados segurando o mutex do título fora da thread de vídeo: a thread de
  vídeo pega esse mutex já com o contexto gráfico, e seria um travamento.

**Medido:**

| Caso | Antes | Agora |
|---|---|---|
| Teste (preço e outro texto trocando com 150 ms de diferença) | o preço novo aparecia até alpha 149 antes do fade | 0 |
| GC de um cliente (GC-PADRAO-2: LANCE e, 150 ms depois, WHATSAPP) | — | o 2.250,00 sai com fade e o 1.200,00 entra depois |

- Selftest: nova verificação "duas trocas quase juntas, cada valor sai antes do novo entrar".
  Rodada completa: 100 PASS.
- Não testado: com o APP GC de verdade lançando ao vivo, no projeto do usuário.

## Title Designer: mover camada fechava o obsMix (corrigido 2026-11-19)

"Se eu tento mover a camada para organizar trava tudo e fecha." Duas causas no painel Layers:
- Clicar numa camada mudava a seleção, e a seleção **refazia a lista inteira** dentro do próprio clique: o item
  apertado sumia (às vezes o arrasto nem começava). Agora a seleção só marca o item (`markCurrentLayer`); a lista
  só é refeita quando o título muda.
- Ao soltar, a lista era refeita por um timer que, no Windows, dispara **dentro do laço do arrasto** (OLE), com o
  Qt ainda mexendo nos itens: fechava. Agora a lista própria (`LayersTree`) só aplica a nova ordem depois que o
  arrasto termina por completo, e a camada arrastada continua selecionada.
- Testado com o mouse de verdade (`--demo --designer=` um título de teste): três arrastos seguidos (descer, subir
  ao topo, subir), sem fechar; ordem, desenho, Timeline e seleção corretos. Não testado: arrastar para dentro de
  outro grupo.

## Title Designer: seleção múltipla e alinhamento (2026-11-19)

Pedido: "seleção múltipla... segura Shift, marca mais que um objeto e move os dois juntos... alinhamento: marco dois ou
mais itens e alinho para esquerda, direita ou centro entre eles".

- **Selecionar vários**: Shift ou Ctrl + clique no desenho põe/tira o item; na lista Layers, Shift (intervalo) e Ctrl
  (um a um). Um item dentro de um grupo selecionado conta como o grupo.
- **Mover juntos**: arrastar qualquer um dos selecionados move todos (o encaixe nas guias vale para a caixa em volta
  deles); setas movem todos (Shift: 10 px); um Ctrl+Z desfaz o arrasto inteiro. Clicar sem arrastar num dos
  selecionados deixa só ele. Delete apaga todos. Com vários não há alças de tamanho/giro (só com um).
- **Barra Align** (na barra de opções, sempre que há seleção): esquerda, centro, direita · topo, meio, base ·
  distribuir na horizontal / vertical (3 ou mais, espaços iguais). Com dois ou mais itens, alinha entre eles (a caixa
  em volta de todos); com um só, ao título. Alinha pelas caixas dos itens (um texto alinhado à direita dentro da caixa
  continua assim).
- Com vários selecionados, a barra mostra "N items selected"; Properties mostra o item principal (o último clicado).
- Código: `TitleDesignerSelection.cpp` (seleção, mover, alinhar), `TitleCanvas.cpp`, ícones novos em
  `IconsDesigner.cpp`.
- **Testado** com o mouse de verdade (`--demo --designer=` título de teste): Shift+clique em 3 itens, Align Left,
  arrastar os 3 juntos, Ctrl+Z, clique simples deixando um, Shift+clique na lista. **Não testado**: distribuir,
  alinhar topo/meio/base, Ctrl+clique, Delete com vários, grupos na seleção.
- Barra de opções com **altura fixa** (38): antes ela crescia com a caixa de fonte de um texto e o palco pulava a
  cada clique ("o tamanho não é fixo, aí o palco fica movendo"). Medido: o palco começa na mesma altura com nada
  selecionado, com um texto e com dois itens.

## Title Designer: a janela não estoura mais para a direita (2026-11-21)

"Se eu aumentar pela lateral a largura... dá um bug nas dimensões do app como um todo" (campo VENDEDOR do GC
CARACTERES). Visto na tela do usuário: a coluna da direita (Properties / Layers) e o "1920 x 1080" do topo ficavam fora
da janela. Medido com uma sonda temporária: janela 1707 de largura (lógica); a barra de opções com um texto selecionado
pede 1454 e o painel de animação 1122 (+ ferramentas + painel lateral). Com pouca folga, qualquer coisa a mais (painel
lateral alargado, janela menor, tela menor) faz o mínimo passar da janela, e o Qt desenha o conteúdo mais largo que ela.
- A barra de opções fica numa área que corta a ponta direita quando falta espaço (não empurra mais a janela).
- O painel de animação rola para o lado quando estreito (`SidewaysScroll`: o conteúdo sempre na altura visível, sem
  rolar para cima/baixo nem pedir mais altura).
- Testado (cópia do CARACTERES.obstitle, executável de teste à parte): maximizada igual a antes; janela de 1400 px com
  VENDEDOR selecionado: tudo dentro, "1920 x 1080" visível, painel lateral inteiro, animação com rolagem lateral.
- Reproduzido uma vez antes da correção (arrastando um item com o painel lateral alargado); depois não deu mais para
  forçar com o mesmo passo, por isso o teste foi a janela estreita, que garante o caso pior.

## Ticker: texto correndo (2026-11-22)

"No title faltou a função de ticker... da esquerda para a direita, da direita para a esquerda... velocidade... modo
contínuo com um espaço e também o modo que passa até o final e depois volta passando de novo."
- Propriedade do texto (`Title::Ticker`, Properties > **Ticker**): "Run the text across its box", **Direction** (Right
  to left / Left to right), **Mode** (Continuous: repete com **Gap** px entre o fim e o próximo começo; Pass: entra de
  um lado, sai inteiro do outro e recomeça), **Speed** (px/s). Uma linha só; recortado pela caixa; as animações do
  elemento (fade, slide...) continuam valendo por cima. Arquivo: `"ticker": {"direction","speed","mode","gap"}`. O
  "Ticker" do GT (.gtzip) vira ticker ligado (direita para a esquerda).
- `TitleTicker.cpp`: a faixa é desenhada uma vez (uma cópia do texto, + gap quando contínuo; nunca maior que o
  texto, sem passar do limite de textura) e a cada quadro só se escolhe que pedaço aparece e onde
  (`tickerSegments`), na GPU (TitleSource) ou na prévia do Designer. Muda o valor (Data Source / Title Editor) → a
  faixa é refeita.
- Achado: desenhar a mesma textura várias vezes no mesmo efeito exige reaplicar a textura a cada desenho (só a
  primeira cópia aparecia).
- Testado: selftest "ticker corre na velocidade e direção certas (pass) e repete (contínuo), só dentro da caixa":
  305 px em 1001 ms (esperado 300), repetições pela caixa toda, nada fora dela; no Designer, Properties > Ticker e
  Preview com o VENDEDOR do GC CARACTERES (cópia). Não testado: Left to right na tela, texto vindo de Data Source
  trocando com o ticker rodando, títulos .gtzip com Ticker.

## Recent do Add Input > Title (2026-11-22)
"Se salvar qualquer coisa no Title Designer, quero que ele já venha em primeiro lugar nos Recent do input Title; a
mesma coisa se eu der um Browse e selecionar um arquivo de título."
- `AddInputDialog::rememberTitle(path)`: Save / Save As do Title Designer (depois de gravado) e o Browse da página
  Title põem o arquivo em primeiro no Recent. O Browse ainda mostra a aba Recent com ele selecionado.
- Testado com cópias de um título de exemplo (na pasta de rascunho; Recent do usuário guardado antes e devolvido
  depois): Save no Designer → primeiro no Recent (visto na página Title, com miniatura); Browse (digitado na janela de
  arquivo do Windows) → primeiro, selecionado e com o caminho preenchido.

## Texto "craquelado" com fonte variável (2026-11-28)
- Com a Roboto instalada como fonte variável (um arquivo só, `Roboto-VariableFont_wdth,wght.ttf`), os textos dos
  títulos saíam com falhas dentro das letras. A fonte variável desenha cada letra com pedaços sobrepostos, e o
  contorno do texto (`QPainterPath::addText`) era preenchido com a regra par-ímpar do Qt: onde dois pedaços se
  sobrepõem, ficava vazio.
- Agora o contorno usa `Qt::WindingFill` (`Title.cpp`, `textPath`), e o traço (borda do texto) é feito sobre o
  contorno unido (`simplified()`), sem linhas por dentro das letras.
- Conferido na tela, no título do projeto do usuário (Roboto variável): antes, as letras rachadas; depois, inteiras.
  Não rodado: o `--selftest` (o projeto estava aberto para a transmissão).

## Borda por fora (Outside, 2026-11-28)
- Title Designer → Border → **Outside** (marcado por padrão, pedido do usuário: "nunca vou usar inside"): a borda
  inteira fica por fora das letras / da forma. É desenhada primeiro com o dobro da largura (cantos arredondados) e o
  preenchimento por cima esconde a metade de dentro. Desmarcado: centrada na beirada, como antes (metade sobre o
  preenchimento).
- Vale para texto e formas. No `.obstitle` só se grava `"strokeOutside": false`; arquivos antigos (sem a chave)
  abrem com a borda por fora.
- Selftest (`OBSMIX_SELFTEST_ONLY=title`): caixa branca com borda vermelha de 10 px, vermelho só do lado de fora
  com Outside e dos dois lados desmarcado. 9 PASS.
- Não testado: a caixinha clicada no Title Designer de verdade.

## Estilo da fonte: todas as variações da família (2026-12-12)
- O usuário: o Title Designer "não reconhece a família toda das fontes": a Roboto tem várias variações e só
  aparecia uma. Só havia a família e os botões B / I (peso 400 ou 700).
- Agora, ao lado da fonte (barra de opções e painel Font), a caixa **Style** lista os estilos que a família tem de
  verdade (`FontStyleBox`), do mais fino ao mais grosso, cada um seguido do itálico, e as larguras (Condensed...)
  depois. A Roboto instalada como fonte variável tem 36: Thin... Black e Condensed Thin... Condensed Black Italic.
- Vários estilos têm o mesmo peso (Black e Condensed Black são os dois 900), então o título guarda o **nome do
  estilo** (`Element::fontStyle`, `"style"` no `.obstitle`) e desenha com `QFont::setStyleName`. Peso e itálico
  continuam gravados: numa máquina sem aquele estilo, sai o mais parecido. B / I voltam a escolher só por peso e
  itálico (o nome sai). Trocar a família mantém o estilo se a nova tiver um com o mesmo nome.
- Testado na tela (Linux): título com "Condensed Black" abre estreito, a lista mostra os 36 estilos em ordem,
  escolher "Light" muda o texto na hora e salva `"style": "Light"`, que volta selecionado ao reabrir.
- Selftest `OBSMIX_SELFTEST_ONLY=title`: dois estilos do mesmo peso de uma família da máquina desenham larguras
  diferentes e o nome volta igual do arquivo. 11 PASS.
- Não testado: no Windows (a lista de estilos vem do DirectWrite e pode diferir).

## Photoshop (.psd / .psb) como título (2026-12-14)

**Title Designer → Open** (ou Add Input > Title) aceita `.psd` e `.psb`. O arquivo abre como um título novo, sem
nome; **Save** grava em `.obstitle`. Leitor próprio do formato publicado, sem biblioteca de fora
(`TitlePsd.cpp`: arquivo, camadas e texto; `TitlePsdEffects.cpp`: efeitos e o texto interno do Photoshop).

O que vira o quê:
- **Camada de texto → texto editável**: conteúdo, fonte (o nome PostScript do Photoshop, "Montserrat-ExtraBold",
  procurado entre as fontes instaladas, com o estilo pelo nome), tamanho, cor, alinhamento, MAIÚSCULAS,
  espaçamento entre letras (tracking), sombra e contorno (efeitos de camada), **degradê no preenchimento**
  (Gradient Overlay) e **degradê na borda** (Stroke com Fill Type Gradient): viram o degradê do próprio título
  (Fill / Border > Linear ou Radial), editáveis no Designer. Texto de caixa quebra linha na
  caixa; texto de ponto não quebra.
  - A posição é acertada pelo próprio desenho do Photoshop (os pixels da camada): o tamanho das linhas de cada
    fonte não bate exatamente com o motor de texto do Photoshop.
  - **Todo texto vem editável** (pedido do usuário, 2026-12-14: no GC os textos são os campos):
    - fonte **não instalada** neste computador: o texto guarda o nome da fonte do arquivo ("Open Sans", estilo
      "Bold") e é desenhado com outra até ela ser instalada; ao abrir, o Designer diz quais fontes faltam (janela
      Fonts) e o log também;
    - texto com mais de um estilo (duas cores, duas fontes, tamanhos diferentes): editável com o estilo que cobre
      a maior parte dele.
- **Camada de imagem** (pixels, forma, objeto inteligente) → imagem no lugar, com opacidade e visibilidade; máscara
  de camada e máscara de recorte (clipping) aplicadas. Efeitos **desenhados na imagem**: sombra, brilho externo,
  contorno (fora, dentro, centro; cor ou degradê), sobreposição de cor e de degradê; Fill do Photoshop só no
  pixel, não nos efeitos.
- **Degradês** (2026-12-14): paradas de cor e de transparência com ponto médio, ângulo, escala, deslocamento,
  inverter; tipos Linear, Radial, Refletido, Ângulo (na imagem; no texto vira linear) e Losango (vira linear).
  No texto, o degradê cobre as letras como no Photoshop (a área dos pixels da camada).
- **Grupo** → grupo, com nome, opacidade e visibilidade.
- Camadas de ajuste e vazias ficam de fora. Arquivo sem camadas: a imagem achatada.
- RGB, tons de cinza e CMYK (conversão simples, sem perfil de cor); 8 e 16 bits. 32 bits não.
- Não reproduz: modos de mesclagem (tudo vira Normal), padrão sobreposto, chanfro, brilho interno,
  texto em curva. Texto com rotação mantém a rotação, sem o acerto de posição pelos pixels.

**Letter spacing** (novo no título, em pixels) aparece nas propriedades do texto e é salvo no `.obstitle`
(`letterSpacing`).

Testado (2026-12-14):
- os 15 PSD/PSB da pasta de logos do usuário abrem (10 ms a 4,7 s; o maior, 56 MB, CMYK);
- desenho comparado com a imagem achatada que o Photoshop guarda no arquivo: diferença média abaixo de 1 % em 12
  deles, 2,7 % num com texto em fonte diferente; nos CMYK a ferramenta de comparação lê errado, o nosso está certo
  na conferência visual;
- aberto no Title Designer: grupos, camadas e textos editáveis no lugar;
- selftest "titulo: PSD abre com grupo, camadas no lugar, transparencia e camada escondida" (gera um PSD pequeno);
- selftest "titulo: PSD com degrade no preenchimento e na borda ... em imagem e texto": o PSD de teste tem uma
  camada de imagem e uma de texto com Gradient Overlay vermelho→azul e Stroke de 4 px com degradê verde→amarelo;
  confere as cores nas duas pontas e que o texto continua texto, com os dois degradês no Fill e na Border.

Não testado: efeitos de camada num arquivo real feito no Photoshop (os PSDs do usuário não têm efeito ligado; os
efeitos foram testados no PSD que o selftest escreve),
máscaras, recorte, 16 bits e PSB com camadas.

## Recorte, borda suave, estilo por campo e animação de grupo (2026-12-29, de um colaborador)

- **Crop** e **Feather** em cada elemento (`Element::crop`, normalizado; `feather` em pixels do título), lidos do
  GT e salvos no `.obstitle`.
- **Estilo do texto por input** (Title Editor, linha de cima do campo): fonte, tamanho em **px**, Bold, Italic,
  Colour..., alinhamento e **As designed** (volta ao do arquivo). Fica nos valores do input (`<CAMPO>.Style`), não
  muda o arquivo; salvo no projeto e nos presets do editor.
- **Animação de grupo**: o que o grupo faz (posição, escala, giro, opacidade, recorte) vale para os filhos
  (`Pose::inherited`, `Plan::compose`), também na prévia do Designer. DataChange de um GT que aponta um campo
  (`Motion::field`) anima quando aquele campo muda.
- **Desenho**: peças guardadas por elemento (só a que mudou é redesenhada); preenchimento em movimento numa thread
  própria (`fillWork`), pedido um quadro adiante pelo relógio da libobs; a fonte usa o tempo do quadro da libobs. As
  texturas continuam **pré-multiplicadas** e o quadro feito para valores antigos ainda é mostrado (digitar rápido não
  apaga o título). Durante a TransitionOut os valores novos esperam e entram quando o título sai do ar (`offAir`).
- **Testado**: `OBSMIX_SELFTEST_ONLY=title`, 13 PASS (o ticker falhou uma vez numa primeira rodada porque o título
  carregou antes e a medição pegou o texto saindo da caixa; passou nas duas seguintes).
