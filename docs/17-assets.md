# Etapa 17 — Assets (vídeos e imagens só para as layers)

Pedido (2026-11-12): "embaixo tire MultiCorder e PlayList... adicione Assets... no programa de referência, para criar composições por
layers precisa ter input adicionado... com assets eu quero a opção de poder adicionar vídeos e imagens e eles ficarem
disponíveis para usar como layers sem a necessidade de adicioná-los como input... se for vídeo, ao ir para o ar precisa
dar play e ficar em loop." E depois: "é só vídeo e imagem... inclusive com suporte a transparência... sem som".

Decisões do usuário: **sem áudio**; **fora do ar o vídeo pausa e volta ao início**.

Isto **não existe no programa de referência**: lá uma layer só pode mostrar outra entrada.

## Como ficou

- **Barra de baixo**: saíram MultiCorder e PlayList (não existiam no obsMix, só os botões). Entrou **Assets**.
- **Janela Assets** (`AssetsWindow.cpp`, não modal, uma só), em árvore como as *bins* do Premiere
  (pedido de 2026-11-12: "play e pause... renomear... criar pastas para organizar... se adicionar uma pasta já vem
  direto como pasta com os arquivos que tiver dentro"):
  - **Add Files...** (vários arquivos) e **Add Folder...**: a pasta do disco entra como pasta, com as subpastas e os
    vídeos/imagens de dentro; pastas sem nada utilizável e outros arquivos ficam de fora. A pasta é lida numa thread de
    trabalho (pasta grande ou de rede não trava a janela), limite de 2000 arquivos por vez. Arrastar arquivos e pastas
    do Explorer também funciona (sobre uma pasta da árvore, entram nela).
  - Os itens novos vão para a pasta selecionada (ou a pasta do asset selecionado).
  - **New Folder** (já abre para digitar o nome), **Rename** (também F2 ou duplo clique; vale para pastas e assets),
    **Remove** (também Delete; vários; pastas levam tudo o que têm dentro; se algo estiver em uso, pergunta e diz em
    quais entradas — essas layers ficam vazias).
  - **Arrastar** assets e pastas para dentro de outra pasta (ou para fora, entre itens). Uma pasta não entra nela mesma.
  - Ordem por nome, com números em ordem natural ("logo 2" antes de "logo 10"); pastas primeiro.
  - À direita, a prévia do selecionado (do tamanho do arquivo, com a proporção do projeto em volta), o caminho, o tipo,
    "File not found" se sumiu, e em quais entradas é usado.
  - **Play / Pause** com tempo (00:03 / 00:53) para ver um vídeo. A prévia tem **um player só dela**: tocar ou pausar
    aqui nunca mexe no asset que está no ar. Ele é criado ao escolher o vídeo e fechado ao trocar ou fechar a janela.
  - Enter ao terminar de digitar um nome não aperta nenhum botão da janela.
  - Tipos: vídeos (mp4, mov, mkv, webm, avi, wmv, flv, ts/mts/m2ts, mxf, mpg, ogv, GIF animado) e imagens
    (png, jpg, bmp, tga, webp, tif).
- **Input Settings → Layers**: a lista de cada layer mostra None, as entradas e, depois de um separador,
  **"Asset: Pasta / Subpasta / nome"**, na ordem da árvore. Position, crop, borda, layouts etc. valem igual para um asset.
- **Um asset não é entrada**: não aparece na grade, não ganha canal no mixer, não tem som.
- **Transparência**: PNG/TGA/WebP com alfa e vídeos com alfa (WebM VP8/VP9 com alfa, MOV ProRes 4444/QuickTime
  Animation, que o player do OBS já trata) ficam transparentes na layer.
- **No ar**: quando a composição (a entrada que tem o asset numa layer ligada) vai para o Output ou para um overlay, o
  vídeo toca, **em loop**. Quando sai do ar (e nenhuma outra composição no ar mostra o mesmo asset), ele **pausa e volta
  ao início**: na próxima vez começa do começo. Ligar/desligar a layer no ar também toca/pausa.
- **Projeto**: `"assetFolders": [{"name", "parent": n}]` (pais antes dos filhos) e
  `"assets": [{"path", "name" (se renomeado), "folder": n}]`; a layer guarda `"asset": N` (posição na lista "assets"). Arquivo que
  sumiu continua na lista (sem imagem) e é avisado ao abrir, como as entradas. **New/Open** do preset limpam os assets.
  Clone de entrada copia as layers com assets.

## Por dentro

- `Engine.hpp`: `struct Asset {id, path, name, video, source}`; `Layer::assetId` (ou `inputId`, nunca os dois).
- `EngineAssets.cpp`: `addAsset` (vídeo → `ffmpeg_source` com `looping`, `start_paused`; imagem → `obsmix_still`,
  que decodifica fora da thread de vídeo), `removeAsset`, `isAssetOnAir`, `playAsset`, `assetMaybeIdle`
  (pausa + `set_time(0)`), JSON.
  - Sem som: o asset não está em nenhum canal de saída nem no mixer; ainda assim fica mudo e sem mixers.
  - Play/pause direto na libobs (não precisa do fade do `withAudioFaded`, porque não tem áudio).
- `EngineLayers.cpp`: `setLayerAsset`, `layerAsset`, `layerSourceName`; `setLayerTarget` é o pedaço comum com
  `setLayerInput`. O proxy da layer aponta direto para a fonte do asset. `layersGoingOnAir` / `layersMaybeIdle`
  tratam os assets; apagar a entrada da composição também pausa os assets dela.
- `ObsDisplay::setFitSource` para a prévia de um arquivo de qualquer tamanho.

## Testes

- **`--selftest`** (29 verificações; 7 de assets):
  - "assets: não viram entradas" (só a Blank entra na lista de entradas);
  - "assets: imagem com transparência na layer" (PNG metade azul, metade transparente, lido nos pixels);
  - "assets: vídeo toca no ar"; "assets: vídeo em loop no ar" (salta para 0,7 s do fim e confere que voltou ao começo
    tocando); "assets: fora do ar pausa e volta ao início";
  - "assets: projeto guarda e remover tira da layer";
  - "assets: pastas, renomear e remover pasta" (pasta dentro de pasta, nome novo e pasta no JSON; remover a pasta tira
    o asset e a layer).
- **Na tela, pastas** (`--demo`): Add Folder de uma pasta de teste (Logos com 3 PNG, Videos/Animais com 1 vídeo, uma
  pasta vazia e um .txt): entrou como LEILAO › Logos (logo 2, logo 10, logo-alpha) e Videos › Animais (vídeo); a pasta
  vazia e o .txt ficaram de fora. Play na prévia: tocou (00:03 / 00:53); Pause: o tempo parou. F2 → "Joia"; New Folder
  → "Fundos" dentro de Animais; arrastar logo-alpha para Fundos: foi. Lista das layers: "Asset: LEILAO / Videos /
  Animais / Joia". Achados e corrigidos no teste: a prévia de vídeo ficava preta (o player do OBS só abre quando "vai ao
  ar", a menos que `restart_on_activate` seja falso; e o desenho pulava a fonte sem tamanho, que é justamente o que
  carrega o primeiro quadro); Enter ao nomear a pasta abria o Add Files (botão padrão).
- **Na tela** (`--demo`): Assets → Add de um PNG com transparência (círculo laranja) e de um vídeo; na entrada
  Vermelho, layer 0 = vídeo, layer 1 = PNG; prévia certa (vídeo parado fora do ar); Cut para o Output: vídeo tocando
  com o círculo por cima; mixer sem canal novo. Quadros perdidos: 0/0/0 em cada passo e depois de 24 s no ar.
  - Na primeira rodada apareceram 10 perdidos no render, sem saber em que passo; a repetição medindo passo a passo
    deu 0 em todos. Causa não achada (pode ter sido a primeira abertura da janela de arquivos ou as capturas de tela).
- **Não testado**: arrastar uma pasta do Explorer (só pelo botão Add Folder); pasta com mais de 2000 arquivos; vídeo com alfa (WebM/ProRes) — só PNG; GIF animado; arrastar arquivos do Explorer para a janela
  (a simulação de mouse não faz arraste OLE, ver docs/05); asset em overlay; reabrir um arquivo de projeto com assets
  (o JSON é conferido no selftest, falta abrir o arquivo); arquivo em disco de rede.

## Reload e Change File (2026-11-29)

- **Reload** (botão na barra ou botão direito no asset): os assets selecionados leem o arquivo de novo. Serve para
  uma imagem ou um vídeo atualizado no disco com o mesmo nome.
- **Change File...**: o asset passa a mostrar outro arquivo.
- **Nos dois casos o asset continua o mesmo**, então as layers que o mostram mantêm posição, recorte, caption e
  tudo mais.
  - `Engine::reloadAsset` cria um player novo e aponta para ele o proxy de cada layer (`setLayerTarget`).
  - Se o asset estiver no ar, volta a tocar.
  - O nome acompanha o arquivo novo, a não ser que o operador tenha renomeado o asset.
- **Botão direito** num asset: Reload, Change File..., Rename, Remove. Numa pasta: Rename, Remove.
- **Selftest** (`OBSMIX_SELFTEST_ONLY=assets`): uma imagem vermelha numa layer; o arquivo sobrescrito com azul +
  Reload deixa a layer azul; Change File para uma verde deixa a layer verde, com o mesmo asset na layer.
