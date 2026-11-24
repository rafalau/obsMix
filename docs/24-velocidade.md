# 24 — Velocidade de reprodução (Show/Hide PlayBack Speed)

## Como é no programa de referência (visto no programa de referência em 2026-11-15; guia p. 30)

- Botão direito num input **Video** ou **List** (de vídeos): **Show/Hide PlayBack Speed** (o primeiro item do menu).
- Aparece, à direita do tile, uma **barra vertical** com tracinhos e, embaixo, um botão com a velocidade (**100%**).
  - A barra é linear de 0 a 400 % (100 % fica a um quarto da altura, de baixo para cima).
  - O botão abre os presets **400%, 200%, 100%, 75%, 50%, 33%, 25%**.
- O guia: "Displays a dropdown box next to the input to control the speed of video playback in real time".

## Como ficou no obsMix

- **Menu do botão direito** de Video e List: **Show/Hide PlayBack Speed** no topo (`MainWindowInputs.cpp`).
- **Tile** (`InputTile.cpp`): a barra (1–400 %, tracinhos a cada 25 %) e o botão com os mesmos presets do programa de referência.
  - Arrastando, o botão mostra o valor e a velocidade muda **ao soltar**.
  - Roda do mouse/teclado aplicam 300 ms depois do último passo.
  - Isso é porque cada mudança reabre o arquivo (ver abaixo).
- **Motor** (`EngineSpeed.cpp`, `Engine::setSpeed`):
  - O áudio do input faz fade-out, a velocidade vai ao player (`speed_percent`) e, quando ele a recebe (sinal
    `update` da fonte), o áudio faz fade-in. É o mesmo fade de um seek.
  - Na List, a velocidade vale para a lista inteira (todos os itens).
  - Os tempos (posição, duração, Mark In/Out) continuam no tempo do arquivo.
- **Projeto**: `speed` e `showSpeed` por input. Clone e Change levam a velocidade junto.
- **OBS** (patch 0006, docs/08):
  - o limite do player passou de 200 % para 400 %;
  - **troca ao vivo, sem piscar**: o OBS original reabria o arquivo para mudar a velocidade, e a imagem piscava (o
    usuário notou; no programa de referência não pisca). Uma primeira versão reabria na mesma posição, mas ainda piscava. Agora
    `media_playback_set_speed()` entrega a velocidade à thread do player, que a aplica junto com um seek exato para
    a posição atual, sem fechar o arquivo, tocando ou pausado como estava. Os tempos já lidos são reescalados, então
    a posição informada não pula;
  - o "seek exato" do patch 0005 comparava o tempo dos quadros (escalado pela velocidade) com o alvo sem escala. A
    200 % o seek ia para o dobro da posição, e a 50 % parava no keyframe anterior. Agora o alvo também é escalado.
    Achado pelo selftest.
- O som acompanha a velocidade (fica mais agudo ou mais grave; o OBS não corrige o tom).

## Testado

- **`--selftest`** (73 verificações, todas PASS):
  - "velocidade: troca sem piscar (sem preto, sem voltar)": a imagem do vídeo foi capturada a cada ~33 ms durante 1 s
    de troca de 100 % para 200 %. O brilho médio ficou em 161,1–161,7 e o tempo nunca voltou. Com o player antigo
    (que reabria o arquivo), a mesma verificação **falhou**: o tempo voltou.
  - "velocidade: 200% continua de onde estava, tocando": de 11,01 s foi a 15,95 s em 2,5 s (a 100 % seriam ~13,5 s).
  - "velocidade: pausado continua pausado no mesmo quadro, salva no projeto": 16 049 ms → 16 049 ms, `speed_percent`
    50, e a cópia do JSON volta com 50 %.
- **Na tela** (`--demo`, input Ring05.wav, ainda com a primeira versão):
  - o menu mostra Show/Hide PlayBack Speed e a barra aparece ao lado do tile;
  - o preset 200% foi aplicado (barra e botão atualizaram);
  - arrastar até 35% aplicou uma vez só, ao soltar.
- **Não testado**:
  - a troca sem piscar vista na tela com vídeo de verdade (foi medida pelo selftest, na imagem da fonte);
  - estalo de áudio na troca (o fade é o mesmo do seek, mas não foi gravado);
  - quadros perdidos a 400 % com vídeo pesado.
