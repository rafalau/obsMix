# Etapa 45 — Wipe Deck (2026-12-16)

Pedido: puxar uma pasta ou vários vídeos, cada um vira uma janelinha; escolher dois ou mais e apertar Create; nasce um
input com esses vídeos lado a lado, sempre em loop, até 8. Depois dá para escolher outros sem desfazer o que já existe.
Desde 2026-12-17 os vídeos vêm só das Lists do projeto (o deck de arquivos próprio, Add Videos/Add Folder/Remove from
Deck e arrastar arquivos para a janela saíram, a pedido): uma List feita de pasta acompanha a pasta (docs/07).

## Como usar

Botão **Wipe Deck** embaixo, ao lado de Assets.

1. Escolher uma List do projeto em **Videos from** (ao abrir já vem a List no ar, senão a do Preview, senão a
   primeira): as janelinhas são os vídeos dela. Dá para escolher vídeos de várias Lists no mesmo wipe (a escolha fica
   ao trocar). O vídeo ativo da List (etiqueta NOW, o que está
   na tela nela) já vem escolhido como 1 se nada estava escolhido. O campo **Type to filter** mostra só os vídeos com
   todas as palavras digitadas no nome (sem diferença de maiúsculas e acentos); as miniaturas deles são lidas primeiro.
   Ao lado, a visualização: **Large Icons**, **Small Icons** ou **List** (uma linha por vídeo, miniatura pequena); fica
   guardada. **Reset** limpa a escolha e o filtro; os wipes já
   criados ficam.
2. Clicar nos vídeos na ordem em que devem aparecer: cada um mostra o seu número. Clicar de novo tira.
3. Embaixo aparecem os modelos para aquela quantidade. O último usado em cada quantidade volta escolhido.
4. Embaixo: **Background** (um input ou um Asset que já estão no projeto, na layer 0, sob as janelas: nada novo
   é aberto, economiza memória; None = transparente), **Layer
   captions** (Show Caption em cada janela) e **Border** (preta, 65 % transparente, 5 px, para fora). Ficam
   guardados para o próximo.
5. **Create**: o input novo leva o nome dos vídeos ("A + B"), entra na aba aberta e a janela fecha.

## Edit Wipe (2026-12-17)

No menu do input (botão direito), só nos wipes: **Edit Wipe** abre a mesma janela com os vídeos dele já escolhidos,
na ordem, e o fundo, legendas e borda dele; em cima já vem a List de onde eles saíram (a que tem mais deles). Trocar, tirar ou incluir vídeos e **Apply** muda o mesmo input
(`Engine::updateWipe`). Com o mesmo número de vídeos e nenhum modelo clicado, cada janela fica onde está (ajustes
feitos à mão em Layers ficam); com outro número, ou um modelo clicado, as janelas vão para o modelo. O nome acompanha os
vídeos, se não foi trocado à mão. Os vídeos que saem e nenhum wipe mostra mais fecham.

## Vídeos das Lists do projeto (2026-12-17)

Pedido: montar wipes criando várias playlists gastava muita memória. Agora a List só serve de fonte: escolhida em
**Videos from**, a janela mostra os vídeos dela, que entram no wipe como Assets (sem som, em loop). Não é
preciso criar List nova para isso, e o wipe não depende da List depois de criado.

## Por dentro

- `Engine::addWipe` (`EngineWipe.cpp`): input transparente com os vídeos nas layers 1 a 8; a layer 0 fica livre para um
  fundo. Tudo se ajusta depois em ⚙ > Layers e Position, como em qualquer input.
- Os vídeos são Assets (docs/17): **sem som**, em loop no ar; fora do ar pausam e voltam ao início. O mesmo vídeo em
  dois wipes abre uma vez só (e anda junto nos dois).
- `Asset::deck`: apagado o último input que mostra o vídeo, ele fecha sozinho.
- Miniaturas: `VideoFrames`, uma de cada vez, em thread própria; arquivo que não responde em 8 s fica "No picture".
- Projeto: `"deck": true` no asset (um `"wipeDeck"` de projeto antigo é ignorado). Missing Files também procura esses arquivos.

## Testes

`OBSMIX_SELFTEST_ONLY=wipe`: os vídeos de uma List (o ativo já escolhido), ordem do clique, um vídeo só é recusado, loop no ar, criar um de 8 com outro no ar, 8 janelas
com imagem, projeto salvo e reaberto (sem deck próprio; apagar a List deixa os wipes), apagar fecha os vídeos, todos os layouts no lugar; um vídeo de uma List (o ativo, já escolhido; o filtro deixa 1 de 2) + um de
outra List com um Asset do projeto de fundo (fica ao apagar o wipe), legendas e borda; Reset limpa a escolha e o filtro; Edit Wipe troca e inclui vídeos no mesmo input, uma janela movida à mão fica.

Não testado: pasta de rede, 8 vídeos 4K ao mesmo tempo, Linux.
