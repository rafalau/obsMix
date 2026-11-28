# 33 — Legenda nas entradas (Show Caption)

O nome da entrada numa caixa escura de cantos arredondados, centralizada embaixo da imagem dela.

## Como usar
- **Input Settings → General → Caption**: "Show Caption (the input's name at the bottom of the picture)".
- Ou **botão direito na entrada → Show Caption** (marcado quando ligada).
- Só aparece para entradas com imagem (não em Audio Input).
- O texto é o **nome da entrada** e acompanha quando ela é renomeada.
- **List**: o nome do **vídeo atual**, sem a extensão; troca junto com o item (fim do vídeo, clique no item,
  edição da lista).
- **Video** ainda com o nome do arquivo: o nome sem a extensão.
- **Só numa layer** (Input Settings → **Layers**, caixinha **Caption** ao lado do Edit): num layout (por exemplo
  um Blank com entradas nas layers), a legenda aparece embaixo da imagem daquela layer, com o nome da entrada que
  ela mostra (List: o vídeo atual; Asset: o nome sem extensão), e **não** na entrada principal. A letra acompanha
  o tamanho da layer e é 20 % menor que a da entrada (8 % da altura dela, entre 2,2 % e 4,2 % da altura da
  saída, vezes 0,8: 36 px na tela cheia, 35 px num quadrante, 19 px num PiP pequeno). Segue o Zoom/Pan/Crop da layer (a parte do quadro que a imagem ocupa);
  rotação e perspectiva não giram a legenda. Fica no topo da cena do layout, acima de todas as layers. Some com a
  layer desligada ou vazia. Salva no projeto (`"caption": true` na layer) e vai no Clone.
- Faz parte da imagem da entrada (cena dela): aparece igual na miniatura, Preview, Output, overlays, layers e
  MultiView. Fica salva no projeto e vai junto no Clone e no Change.

## Como é feito
| Arquivo | O quê |
|---|---|
| `CaptionSource.*` | fonte `obsmix_caption`: do tamanho da saída; uma thread própria desenha a caixa com QPainter (fonte 4,2 % da altura, Roboto/Arial Bold, branca; caixa 240/255 de opacidade; 5 % acima da borda de baixo; nome longo ganha "…" em 90 % da largura) e cria a textura; a thread de vídeo só a desenha |
| `EngineLayers.cpp` | `Engine::setLayerCaption` / `applyLayerCaption` (legenda de uma layer: `CaptionSource::setAnchor` com a caixa da layer e a imagem dela, para a proporção); `Engine::setCaption` (cria na primeira vez, depois só mostra/esconde, sempre no topo da cena da entrada; layers novas entram embaixo dela), `captionText`, `updateCaption` |
| `EngineList.cpp`, `EngineAdd.cpp`, `Engine.cpp` | a legenda acompanha o item da List, a troca de arquivo e o nome |
| `EngineProject.cpp` | `"caption": true` no projeto; Change/Clone levam |
| `InputSettingsDialog.cpp`, `MainWindowInputs.cpp` | a opção na tela |
| `SelfTestCaption.cpp` | verificações (`OBSMIX_SELFTEST_ONLY=caption`) |

- Mistura em luz linear (como o resto da saída): uma caixa translúcida fica bem mais clara do que o alfa dela
  sugere. Por isso 240/255 (parece ~200 num editor de imagem).

## Testado (Linux, Debian 13, 2026-11-28)
- `OBSMIX_SELFTEST_ONLY=caption`:
  - entrada branca com legenda: caixa escura no centro embaixo (21 751 pixels escuros), nada acima dela, some ao
    desligar;
  - List com os dois vídeos do teste: o nome do primeiro e, depois de ir ao item 2, o do segundo, ambos sem
    ".mp4" (um deles com acento); a cópia pelo projeto volta com a legenda.
  - layout branco com uma entrada no quadrante de cima à esquerda e Caption só na layer: caixa embaixo daquele
    quadrante (16 698 pixels escuros), nada no resto, nada na própria entrada; o Clone volta com ela.
- Imagens conferidas (render da cena em 1920×1080): a da entrada e a da layer no quadrante.
- Não testado: Windows; a caixinha Caption da página Layers e a opção clicada na tela de verdade (exercitada pelo motor); entrada que muda de tamanho
  de saída no meio (a fonte redesenha no novo tamanho, não verificado).
