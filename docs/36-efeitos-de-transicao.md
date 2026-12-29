# 36 — Efeitos de transição e Stinger

Pedido (2026-12-04): "na API tem CubeZoom mas não tem esse efeito aqui... dá para adicionar mais efeitos?",
"veja se o OBS tem mais opções", "Stinger pode adicionar, é algo que vou querer usar".

## O que o OBS já tinha

Fade, Cut, Slide e Swipe (4 direções), Wipe com 35 desenhos (iris, relógio, persiana, barn door, xadrez, círculos,
nuvem, cortina, leque, espiral, aquarela, zigue-zague...), Fade to Color e Stinger. O obsMix só usava Fade, Wipe
(um desenho), Slide e Swipe (uma direção). **Não há** zoom, cubo nem fly no OBS.

## Como ficou

- **Catálogo** (`TransitionEffects.*`): cada efeito tem um nome (salvo no projeto e usado pela API), um rótulo e o
  grupo do menu. Projetos antigos (que guardavam o id da libobs, `fade_transition`...) abrem igual.
- **Efeitos próprios** (`ShaderTransitions.cpp`): um shader na GPU, uma técnica por efeito, registrados como
  transições da libobs (`obsmix_*_transition`), então rodam pelo botão, pela T-Bar e cruzam o áudio como as do OBS:
  - **Zoom**: a nova cresce do centro por cima da antiga.
  - **Cross Zoom**: a antiga avança com desfoque radial e brilho; a nova sai dela.
  - **Fly** / **Fly Rotate**: a antiga sai voando para a esquerda diminuindo, a nova entra pela direita (girando).
  - **Merge**: dissolve suave, a antiga avançando um pouco e a nova se acomodando.
  - **Cube** / **Cube Zoom**: caixa 3D girando (perspectiva calculada no shader, por raio); no Cube Zoom ela se
    afasta bem no meio do giro.
- **Menu da setinha de cada botão de transição** (`MainWindowOutputs.cpp`): Fade, Merge, Cut, Fade to Black no topo;
  submenus **Zoom / 3D**, **Wipe** (29 desenhos), **Slide** e **Swipe** (4 direções); **Stinger...**; Duration.
- **Stinger**: um vídeo seu tocado por cima (logo, vinheta; WebM/MOV com alfa mantêm a transparência), e o
  **ponto de corte** em ms (quando o vídeo cobre a tela, a imagem de baixo troca). O botão roda pelo tamanho do
  vídeo + 250 ms (lido numa thread de trabalho, `MediaProbe`); o vídeo fica em memória (`preload`), nada é lido do
  disco no ar. Salvo no projeto (`stingerPath`, `stingerPointMs`).
- **Janela do Stinger** (`StingerDialog.*`): mostra o quadro do vídeo no ponto de corte. Escolhe-se arrastando,
  digitando os milissegundos (de 1 em 1) ou com Previous frame / Next frame. O xadrez aparece onde o vídeo é
  transparente: o corte certo é onde não sobra xadrez. Os quadros são lidos numa thread própria (`VideoFrames.*`,
  FFmpeg); fechar a janela não espera o disco. O menu do botão mostra o ponto atual ("Stinger cut point: N ms...").
- **Acima de tudo** (2026-12-15): o Stinger é desenhado num canal próprio da saída (9), acima de todas as layers e
  dos 8 overlays; só o Fade to Black (canal 11) o cobre. Por isso a transição é nossa (`obsmix_stinger_transition`,
  `Stinger.*`) e não a do OBS, que desenha embaixo dos overlays. As saídas com overlays escolhidos (`CleanFeed`) também o mostram.
- **Remove** (na janela) e **Remove Stinger** (no menu): esquece o vídeo, também no projeto; o botão volta ao Fade.
- **API**: `Function=<efeito>` para todos (Fade, Merge, Zoom, CrossZoom, Fly, FlyRotate, Cube, CubeZoom, Iris,
  Clock, VerticalSlide...), com `Duration` em ms. Se algum botão tem o efeito, usa esse botão; senão o efeito roda
  sozinho (1 s sem Duration). `Stinger1`..`Stinger4`: os botões que são Stinger, na ordem.

## Testado

- 2026-12-15 (Windows): `OBSMIX_SELFTEST_ONLY=transitions`, 6 PASS, com três novos: a imagem de baixo troca no ponto
  escolhido (vídeo transparente feito pelo teste, corte em 1200 ms: antiga em ~1050, nova em ~1350), a janela mostra o
  quadro do instante pedido com a transparência, e remover volta ao Fade. No app, com um MOV com alfa: avançar quadro,
  arrastar, OK e Remove, conferidos no projeto salvo.
- No app (projeto do usuário, pela API, fotos no meio de cada transição): Cube Zoom, Zoom, Cross Zoom, Fly,
  Fly Rotate, Merge, Cube, Iris, Clock, Spiral, Vertical Slide — todos desenharam certo.
- Stinger no botão 4 com um vídeo de teste de 2 s (gancho temporário, removido; o `last.obsmix` do usuário foi
  guardado e devolvido): o vídeo cobriu a tela e o Program trocou.
- `--selftest` completo no Linux: 153 PASS, 1 FAIL já conhecido (quadros perdidos enviando SRT/NDI/RTSP, docs/09); numa rodada anterior o estalo da troca de List acusou 1 vez e passou na seguinte. `OBSMIX_SELFTEST_ONLY=transitions` (`SelfTestTransitions.cpp`), 3 PASS: os 7 shaders compilam, no
  meio a imagem não é só a antiga nem só a nova, terminam na nova inteira; Stinger lê a duração do vídeo e corta.

## Não testado

- Som do vídeo do Stinger: o OBS mistura o áudio da transição fora do mixer do obsMix; pode sair sem passar pelo
  fader do Master ou ir para os buses. Conferir antes de usar Stinger com som.
- Browse da janela do Stinger e WebM com alfa na prévia dela; T-Bar com os efeitos novos; Windows (shader só visto no Linux/GL).
- Os efeitos de Photos (SlideShow) continuam com a lista própria (docs/19).

## Stinger 1–4 e título como Stinger (2026-12-29, trazido de uma versão de um colaborador)

- **Quatro Stingers do projeto** (`Engine::setStingerBank`, salvos em `stingers` no projeto; projetos antigos, que
  guardavam um Stinger por botão, abrem com ele no Stinger do número do botão). O menu de cada botão tem
  **Stinger 1..4** com **Use Stinger N** e **Choose a video or title...** / **Settings...**; qualquer botão roda
  qualquer um, e a API `Stinger1`..`Stinger4` roda aquele Stinger mesmo sem botão com ele. Mudar o vídeo de um
  Stinger muda todos os botões que o usam; remover volta esses botões ao Fade.
- **Título como Stinger** (`.gtzip` / `.obstitle`): uma fonte de mídia própria (`obsmix_gt_stinger`, `Stinger.cpp`)
  cujo tempo é a TransitionIn e depois a TransitionOut do título; o Stinger dura isso (sem os 250 ms do vídeo). O
  título é carregado pela thread da própria fonte (`TitleSource`), nada de disco na thread de vídeo; a duração vem de
  `TitleSource::animationLengths` quando ele fica pronto. Na janela do Stinger o título é aberto e desenhado numa
  thread de trabalho (o pedido mais novo vence); cada imagem do título pode ser trocada (**Picture...**) ou ligada a
  uma coluna de um Data Source (**Data Source...**): o Stinger segue o Data Source até durante a transição.
- **Merge** casa o mesmo input dos dois lados (também dentro de layers) e o leva da posição antiga para a nova
  (tamanho, centro e giro); o que só existe de um lado dissolve. Desenho todo na thread de vídeo, com a geometria
  lida no começo da transição (`VideoProxy::snapshot`).
- **Testado** (Windows): `OBSMIX_SELFTEST_ONLY=transitions`, 7 PASS, com um novo: "stinger de titulo" (título verde
  de 1 s no Stinger 2: duração 1000 ms, cobre a tela no meio, termina na imagem nova). O Merge passa no teste dos
  efeitos próprios. **Não testado no app**: a janela do Stinger com um título de verdade e Data Source ligado.
