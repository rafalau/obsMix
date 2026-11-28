# 32 — Entrada Raffle (sorteio)

Um sorteio dentro do obsMix, como um add-on igual ao Title: a **tela do sorteio** é uma entrada (vai para Preview,
Output, overlay e layer como qualquer outra) e o **controle** é uma janela à parte. Mesma função e mesma tela do app de
sorteio que já existia (Electron: página de controle + página do sorteio num navegador), reescrito em C++/Qt
sobre a libobs, sem navegador (no Linux o obsMix é compilado sem o browser do OBS).

## O que faz (igual ao app de sorteio)

- **Números** (intervalo From–to, "2 digits": 07) ou **Nomes** (um por linha, sempre em maiúsculas).
- **Don't repeat what was drawn**: número sorteado não sai de novo; nome sorteado sai da lista.
- **Draw**: 5 s embaralhando (troca rápida no começo, desacelera até o fim; o valor pulsa e fica levemente
  translúcido), para no vencedor e solta **confetes** (150 peças, 15 s, somem nos últimos 2,5 s).
- Em Números, os sorteados aparecem em **bolinhas** embaixo do resultado.
- **Reset**: limpa os sorteados e a tela volta para "--". Trocar de modo ou de intervalo também começa do zero.
- Tela: fundo claro em degradê (diagonal azul-claro/verde-água/azul) com brilho verde-água e azul; número a 26 % da
  largura; nome a 96 px (em 1920), quebrando linha. Fonte Roboto Black quando instalada, senão Arial/Liberation
  Sans/DejaVu Sans Black/Bold. Tudo escala com o formato de saída (desenhado para 1920 de largura).
- Fora do app original: não tem mais "Abrir sorteio" / endereço / navegador (a tela é a entrada).

## Estilo Wheel (roleta)

- Na janela, **Shuffle | Wheel**; no Wheel, o tempo de giro: **Spin 5 / 8 / 12 s**.
- A roda mostra as entradas que ainda podem sair (os nomes na ordem da lista; os números que faltam, do menor
  para o maior), até **360** (mais que isso: o Draw explica e pede Shuffle ou um intervalo menor).
- Fatias em 6 cores do tema (a última muda se fosse ficar ao lado de uma da mesma cor), nome / número ao longo do
  raio até a borda (nome longo diminui até 60 % e só depois ganha "…"), borda escura com pinos, centro branco,
  ponteiro escuro fixo no alto.
- **Draw**: gira (pelo menos tantas voltas quanto os segundos do giro) desacelerando (ease-out de 4ª potência) até
  parar com o ponteiro numa posição aleatória dentro da fatia sorteada; o nome aparece num **cartão** no centro
  (entra crescendo) e caem os **confetes**. Com "Don't repeat", a fatia do vencedor sai no próximo giro (a roda
  fica como girou até haver outra mudança).
- O vencedor é escolhido antes (como no Shuffle); a roda só calcula o ângulo que faz a fatia dele parar sob o
  ponteiro (`RaffleWheel::landingAngle`).
- Visual próprio, inspirado nas roletas de sorteio comuns (fatias, ponteiro, giro com tempo escolhido); sem som
  e sem chance diferente por entrada.

## Como usar

- **Add Input → Raffle** (ícone de bilhete): escolher Numbers ou Names → OK. A entrada é criada e a
  **janela Raffle** abre.
- A janela é compacta (360 px de largura, sem prévia): Numbers/Names; "From [ ] to [ ]" e "2 digits", ou a
  lista de nomes; "Don't repeat what was drawn"; uma linha com quantos faltam e os números já sorteados (o
  vencedor só entra quando a tela para nele); Draw e Reset. Trocar de modo ajusta a altura.
- A janela não é modal (pode ficar em outra tela). Reabrir: botão direito na entrada → **Raffle Window**, ou
  Input Settings → **Raffle Window**.
- Botão direito na entrada também tem **Draw** e **Reset Raffle**.
- API / atalhos / Stream Deck: **RaffleDraw** e **RaffleReset** com `Input=` (grupo "Raffle" na lista de funções).
  Durante os 5 s o Draw é recusado ("A draw is still running").

## Como é feito

| Arquivo | O quê |
|---|---|
| `Raffle.*` | configuração (`RaffleSettings`: modo, min/max, pad, noRepeat, histórico, nomes, resultado) e o sorteio (`Raffle::draw`, `QRandomGenerator::global`), sem vídeo |
| `RafflePictures.*`, `RaffleWheel.*` | desenhos (QPainter, sem libobs): fundo, valor, bolinhas; roda, ponteiro, cartão do vencedor e a conta do ângulo |
| `RaffleSource.*` | fonte `obsmix_raffle`: thread própria desenha fundo, valor e bolinhas com QPainter e cria as texturas; a thread de vídeo só desenha as texturas, pulsa o valor e os confetes (quads sólidos) na GPU |
| `EngineRaffle.cpp` | `addRaffleInput`, `raffle`, `setRaffle`, `raffleDraw`, `raffleReset`, sinal `raffleChanged` |
| `RaffleWindow.*` | janela de controle |
| `AddInputRaffle.cpp` | página Raffle do Add Input |
| `SelfTestRaffle.cpp` | verificações do `--selftest` |

- A configuração fica na setting `raffle` (JSON) da fonte: salva no projeto, volta ao abrir e é copiada no Clone,
  pelo caminho genérico das settings (nada especial em `projectJson`).
- O sorteio decide o vencedor na thread da interface (barato: até 1 000 000 de números) e manda para a fonte o
  vencedor e uma amostra de até 64 valores para o embaralhamento. O histórico novo só aparece na tela quando o
  embaralhamento termina.
- Cores: as texturas são sRGB pré-multiplicadas; o shader tira o alfa antes de converter para linear (senão
  as partes translúcidas, como as bolinhas, ficavam cinza). A opacidade do embaralhamento (82–100 % na página,
  misturada em sRGB) vira `1 - (1 - a)^2.2` aqui, onde a mistura é linear.
- Não tem desfoque (blur) no pulso do embaralhamento, que a página original tinha (sutil).

## Testado (Linux, Debian 13, 2026-11-28)

- `OBSMIX_SELFTEST_ONLY=raffle scripts/obsmix-run.sh --selftest <vídeo1> <vídeo2>` roda só estas verificações
  (o completo demora e rouba o foco):
  - sem repetir até acabar (1..10 dá 10 diferentes, o 11º é recusado), nome sorteado sai da lista;
  - a tela desenha fundo e valor, o Draw embaralha, recusa outro Draw durante, para no vencedor, **0 quadros
    perdidos** durante o sorteio; criar a entrada também 0 (medido com o app já aberto há 8 s; logo na abertura
    o app perde 1 quadro sozinho);
  - volta com o projeto (histórico, intervalo, resultado), Reset limpa;
  - roleta: em 2000 casos aleatórios (1 a 360 fatias) o ângulo final para na fatia sorteada; um giro de 5 s com
    8 nomes ainda gira aos 2,5 s, para no vencedor, o nome sai da lista, 0 quadros perdidos.
- Telas conferidas por imagem (render da fonte em 1920×1080): parada, embaralhando, vencedor com confetes,
  nome; janela Raffle (Numbers e Names) e página do Add Input.
- **Não testado**: Windows (compilação e tela), selftest completo, uso com o operador clicando na janela de
  verdade (os botões foram exercitados pelo motor, não por clique).
