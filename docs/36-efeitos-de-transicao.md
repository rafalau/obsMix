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
- **API**: `Function=<efeito>` para todos (Fade, Merge, Zoom, CrossZoom, Fly, FlyRotate, Cube, CubeZoom, Iris,
  Clock, VerticalSlide...), com `Duration` em ms. Se algum botão tem o efeito, usa esse botão; senão o efeito roda
  sozinho (1 s sem Duration). `Stinger1`..`Stinger4`: os botões que são Stinger, na ordem.

## Testado

- No app (projeto do usuário, pela API, fotos no meio de cada transição): Cube Zoom, Zoom, Cross Zoom, Fly,
  Fly Rotate, Merge, Cube, Iris, Clock, Spiral, Vertical Slide — todos desenharam certo.
- Stinger no botão 4 com um vídeo de teste de 2 s (gancho temporário, removido; o `last.obsmix` do usuário foi
  guardado e devolvido): o vídeo cobriu a tela e o Program trocou.
- `--selftest` completo no Linux: 153 PASS, 1 FAIL já conhecido (quadros perdidos enviando SRT/NDI/RTSP, docs/09); numa rodada anterior o estalo da troca de List acusou 1 vez e passou na seguinte. `OBSMIX_SELFTEST_ONLY=transitions` (`SelfTestTransitions.cpp`), 3 PASS: os 7 shaders compilam, no
  meio a imagem não é só a antiga nem só a nova, terminam na nova inteira; Stinger lê a duração do vídeo e corta.

## Não testado

- Som do vídeo do Stinger: o OBS mistura o áudio da transição fora do mixer do obsMix; pode sair sem passar pelo
  fader do Master ou ir para os buses. Conferir antes de usar Stinger com som.
- A janela do Stinger e o menu clicados de verdade; T-Bar com os efeitos novos; Windows (shader só visto no Linux/GL).
- Os efeitos de Photos (SlideShow) continuam com a lista própria (docs/19).
