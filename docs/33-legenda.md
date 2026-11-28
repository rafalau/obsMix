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
- Faz parte da imagem da entrada (cena dela): aparece igual na miniatura, Preview, Output, overlays, layers e
  MultiView. Fica salva no projeto e vai junto no Clone e no Change.

## Como é feito
| Arquivo | O quê |
|---|---|
| `CaptionSource.*` | fonte `obsmix_caption`: do tamanho da saída; uma thread própria desenha a caixa com QPainter (fonte 4,2 % da altura, Roboto/Arial Bold, branca; caixa 240/255 de opacidade; 5 % acima da borda de baixo; nome longo ganha "…" em 90 % da largura) e cria a textura; a thread de vídeo só a desenha |
| `EngineLayers.cpp` | `Engine::setCaption` (cria na primeira vez, depois só mostra/esconde, sempre no topo da cena da entrada; layers novas entram embaixo dela), `captionText`, `updateCaption` |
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
- Imagem conferida (render da cena em 1920×1080).
- Não testado: Windows; a opção clicada na tela de verdade (exercitada pelo motor); entrada que muda de tamanho
  de saída no meio (a fonte redesenha no novo tamanho, não verificado).
