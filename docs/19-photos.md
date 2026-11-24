# 19 — Entrada Photos (slideshow de uma pasta)

Como o **Photos** do programa de referência: escolhe-se uma pasta e todas as imagens dela viram uma única entrada, mostrada uma
de cada vez, com um efeito entre elas.

## Como é no programa de referência (visto no programa de referência em 2026-11-13; guia p. 31, 61–62)

- **Add Input → Photos**: "Select an entire folder of photos to display as a SlideShow.", campo + Browse, lista de
  pastas recentes, Clear, "Disable Thumbnails".
- O título da entrada é "pasta - arquivo"; no Preview/Output, no lugar do tempo aparece **"1 / 2"** (foto / total),
  e os botões Restart, anterior, próxima e Play/Pause.
- Botão direito na imagem: **SlideShow Settings**, **Refresh Photos**, **Open Source Folder** (o guia também diz
  que lista as fotos para escolher).
- **SlideShow Settings** (janela não modal): **Transition** 0/2/5/10/20/30/60 s (digitável; 0 = só na mão),
  **Effect** (Fade, Zoom, Wipe, Slide, Fly, CrossZoom, FlyRotate, Cube, CubeZoom, VerticalWipe, VerticalSlide,
  Merge, WipeReverse, SlideReverse, VerticalWipeReverse, VerticalSlideReverse, BarnDoor, RollerDoor, AlphaFade,
  Cut), **Duration** 500/1000/2000 ms, **Add Black Borders**, e as miniaturas (clicar mostra a foto; a atual com
  borda verde). Padrão: 2 s, Fade, 500 ms, bordas pretas, Loop ligado.
- Input Settings → General de uma entrada Photos: "Automatically Play with Transition" **desligado**,
  "Automatically Pause after Transition" ligado.
- Funções da API: NextPicture, PreviousPicture, SelectIndex, SetPictureEffect, SetPictureEffectDuration,
  SetPictureTransition (para a nossa API, docs/15).

## Como ficou no obsMix

- **Add Input → Photos** (ícone próprio, duas fotos empilhadas): pasta + Browse, pastas recentes, Clear,
  "Disable Thumbnails". Também no menu ▴ do Add Input.
- **Motor** (`EnginePhotos.cpp`):
  - a fonte da entrada é uma **transição do OBS**;
  - cada foto é um `obsmix_still` já do tamanho da tela, decodificado numa thread de trabalho;
  - a próxima foto é decodificada antes da hora, então a troca não espera o disco nem trava a thread de vídeo;
  - se uma foto ainda está decodificando, a troca espera por ela (até 5 s);
  - a pasta é lida numa thread de trabalho.
- **Bordas** (o `obsmix_still` ganhou a opção `fit`): **Black borders** (como o "Add Black Borders"),
  **Transparent borders** (nosso) e **Fill (crop the edges)** (nosso).
- **Efeitos** (as transições do próprio OBS):
  - os que existem no programa de referência: Fade, Cut, Slide, Slide Reverse, Vertical Slide, Vertical Slide Reverse, Fly, Wipe,
    Wipe Reverse, Vertical Wipe, Vertical Wipe Reverse, Barn Door;
  - extras nossos: Fly Reverse, Iris, Clock, Blinds, Fade to Black;
  - **Ficaram de fora** (o OBS não tem): Zoom, CrossZoom, FlyRotate, Cube, CubeZoom, Merge, RollerDoor e AlphaFade.
- **Ordem** (nosso): Name (números em ordem numérica: img2 antes de img10), Date (modificação), Random
  (embaralha de novo no Refresh) ou **Custom**: **arrastar uma miniatura** na janela SlideShow muda a ordem e passa o
  Order para Custom. A foto na tela continua a mesma; a ordem fica salva no projeto (pelos nomes) e fotos novas
  da pasta entram no fim, por nome. As miniaturas são uma lista que quebra linha (não "icon mode", que deixa os
  itens soltos em vez de trocar de lugar), com um delegate que põe o nome embaixo.
- **Transporte**:
  - **Play/Pause**: com Play, cada foto fica `Transition` segundos depois de aparecer;
  - **anterior / próxima** e **Restart** (volta à primeira);
  - **Loop**: depois da última volta à primeira; sem Loop, para na última. **Pause Inputs** também para.
  - Como no programa de referência, **não começa a tocar sozinho** ao ir ao ar, e **para ao sair do ar**.
- **No Preview/Output**: "3 / 22" no lugar do tempo, e a barra de posição mostra onde a foto está na lista. O título
  da entrada é "pasta - foto".
- **Botão direito** (no tile ou no Preview/Output):
  - as fotos numeradas (clicar mostra a foto; com mais de 30, num submenu);
  - **SlideShow Settings**, **Refresh Photos**, **Open Source Folder**.
  - No Input Settings, o botão **SlideShow Settings**.
- **Janela SlideShow** (`PhotosWindow.*`, não modal, uma por entrada):
  - Transition / Effect / Duration;
  - Borders / Order / Show thumbnails, contagem e Refresh Photos;
  - miniaturas lidas numa thread de trabalho e mostradas conforme ficam prontas; com Show thumbnails desligado,
    só a lista de nomes;
  - clicar numa miniatura mostra a foto, e a atual fica com borda verde.
- **Projeto**: salva a pasta, as configurações, o Loop e a foto que estava na tela (pelo nome). Ao reabrir, volta
  nessa foto. Se a pasta sumiu, a entrada volta vazia (preta) e a pasta entra na lista de arquivos faltando.
  O Clone também leva tudo isso.

## Testado

- Arrastar (2026-11-13): na tela, img24 arrastada para antes da img0 ficou em 3º, o Order virou Custom e duas
  vezes Próxima no Preview mostrou "3 / 22" img24. `--selftest` "photos: ordem arrastada (Custom) e salva no
  projeto" (57 verificações, todas PASS).

- `--selftest` (56 verificações, todas PASS na 3ª rodada; nas duas primeiras falhou só a "audio sem estalos", a
  intermitente já conhecida, ver docs/09). As 4 do Photos passaram nas 3 rodadas:
  - lê a pasta (só imagens, por nome; um .txt fica de fora) e o título é "pasta - a.png";
  - Next mostra a 2ª, ir para a 3ª (quadrada) mostra azul com barras pretas;
  - tocando sem Loop para na última; com Loop volta à primeira;
  - volta do projeto (JSON) na mesma foto, com as mesmas configurações; 0 quadros perdidos durante tudo isso.
- **Na tela** (`--demo`, pasta com 22 JPGs):
  - Add Input → Photos → OK cria "8 photos - foto0.jpg", com o Loop ligado;
  - no Preview aparece "1 / 22" com barras pretas, e com Play passou para "2 / 22" sozinho;
  - o botão direito lista as 22 fotos e as três ações;
  - a janela SlideShow abre com as miniaturas e a atual marcada;
  - Effect Slide + clicar numa miniatura foi para a 10/22;
  - com Duration 2000, a captura no meio mostrou a foto nova entrando pela direita;
  - Borders → Fill tirou as barras.
- **Não testado**:
  - pasta em disco de rede e pasta com centenas de fotos grandes (as miniaturas demoram, mas em outra thread);
  - abrir um projeto com a pasta apagada (o código segue o caminho da List);
  - os efeitos um por um (só Fade e Slide foram vistos na tela);
  - Colour Adjust / Colour Key numa entrada Photos (os filtros ficam na transição).
