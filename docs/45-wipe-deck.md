# Etapa 45 — Wipe Deck (2026-12-16)

Pedido: puxar uma pasta ou vários vídeos, cada um vira uma janelinha; escolher dois ou mais e apertar Create; nasce um
input com esses vídeos lado a lado, sempre em loop, até 8. Depois dá para escolher outros sem desfazer o que já existe.

## Como usar

Botão **Wipe Deck** embaixo, ao lado de Assets.

1. **Add Videos...**, **Add Folder...** (com as subpastas, até 500 vídeos) ou arrastar do Explorer para a janela.
   As **Lists do projeto** também aparecem (etiqueta LIST; "Show the project's Lists" esconde).
2. Clicar nos vídeos na ordem em que devem aparecer: cada um mostra o seu número. Clicar de novo tira.
3. Embaixo aparecem os modelos para aquela quantidade. O último usado em cada quantidade volta escolhido.
4. Embaixo: **Background** (uma imagem ou vídeo na layer 0, sob as janelas; None = transparente), **Layer
   captions** (Show Caption em cada janela) e **Border** (preta, 55 % transparente, 10 px, para fora). Ficam
   guardados para o próximo.
5. **Create**: o input novo leva o nome dos vídeos ("A + B") e entra na aba aberta. A escolha é limpa para o próximo.

**Remove from Deck** tira da janela os vídeos escolhidos; os wipes já criados com eles continuam.

## Lists do projeto (2026-12-17)

Pedido: montar wipes com várias playlists gastava muita memória. Uma List escolhida entra no wipe **como ela é**:
a layer mostra o próprio input (`setLayerInput`), sem abrir outro player. Ela toca como toca no projeto (itens, Auto
Next, Loop), não em loop de Asset. Apagar o wipe não mexe na List.

## Por dentro

- `Engine::addWipe` (`EngineWipe.cpp`): input transparente com os vídeos nas layers 1 a 8; a layer 0 fica livre para um
  fundo. Tudo se ajusta depois em ⚙ > Layers e Position, como em qualquer input.
- Os vídeos são Assets (docs/17): **sem som**, em loop no ar; fora do ar pausam e voltam ao início. O mesmo vídeo em
  dois wipes abre uma vez só (e anda junto nos dois).
- `Asset::deck`: apagado o último input que mostra o vídeo, ele fecha sozinho.
- Miniaturas: `VideoFrames`, uma de cada vez, em thread própria; arquivo que não responde em 8 s fica "No picture".
- Projeto: `"wipeDeck": [{"path"}]` e `"deck": true` no asset. Missing Files também procura esses arquivos.

## Testes

`OBSMIX_SELFTEST_ONLY=wipe`: ordem do clique, um vídeo só é recusado, loop no ar, criar um de 8 com outro no ar, 8 janelas
com imagem, projeto salvo e reaberto, apagar fecha os vídeos, todos os layouts no lugar; uma List + um vídeo com
fundo, legendas e borda (a List é a layer, sem player novo, e fica depois de apagar o wipe).

Não testado: arrastar do Explorer, pasta de rede, 8 vídeos 4K ao mesmo tempo, Linux.
