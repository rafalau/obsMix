# 32 — Entrada Raffle (sorteio)

Um sorteio dentro do obsMix, como um add-on igual ao Title: a **tela do sorteio** é uma entrada (vai para Preview,
Output, overlay e layer como qualquer outra) e o **controle** é uma janela à parte. Mesma função e mesma tela do app de
sorteio que já existia (Electron: página de controle + página do sorteio num navegador), reescrito em C++/Qt
sobre a libobs, sem navegador (no Linux o obsMix é compilado sem o browser do OBS).

## O que faz (igual ao app de sorteio)

- **Números** (intervalo Início–Fim, "Show with two digits": 07) ou **Nomes** (um por linha, sempre em maiúsculas).
- **Don't repeat what was drawn**: número sorteado não sai de novo; nome sorteado sai da lista.
- **Draw**: 5 s embaralhando (troca rápida no começo, desacelera até o fim; o valor pulsa e fica levemente
  translúcido), para no vencedor e solta **confetes** (150 peças, 15 s, somem nos últimos 2,5 s).
- Em Números, os sorteados aparecem em **bolinhas** embaixo do resultado.
- **Reset**: limpa os sorteados e a tela volta para "--". Trocar de modo ou de intervalo também começa do zero.
- Tela: fundo claro em degradê (diagonal azul-claro/verde-água/azul) com brilho verde-água e azul; número a 26 % da
  largura; nome a 96 px (em 1920), quebrando linha. Fonte Roboto Black quando instalada, senão Arial/Liberation
  Sans/DejaVu Sans Black/Bold. Tudo escala com o formato de saída (desenhado para 1920 de largura).
- Fora do app original: não tem mais "Abrir sorteio" / endereço / navegador (a tela é a entrada).

## Como usar

- **Add Input → Raffle** (ícone de bilhete): escolher Numbers ou Names → OK. A entrada é criada e a
  **janela Raffle** abre.
- A janela tem duas colunas: à esquerda o intervalo (Start/End, duas casas) ou a lista de nomes, e "Don't repeat";
  à direita o que está **no ar** em tamanho grande, o resumo (intervalo e quantos faltam / quantos nomes), os
  números já sorteados (o vencedor só entra quando a tela para nele), e **Draw** / **Reset**.
- A janela não é modal (pode ficar em outra tela). Reabrir: botão direito na entrada → **Raffle Window**, ou
  Input Settings → **Raffle Window**.
- Botão direito na entrada também tem **Draw** e **Reset Raffle**.
- API / atalhos / Stream Deck: **RaffleDraw** e **RaffleReset** com `Input=` (grupo "Raffle" na lista de funções).
  Durante os 5 s o Draw é recusado ("A draw is still running").

## Como é feito

| Arquivo | O quê |
|---|---|
| `Raffle.*` | configuração (`RaffleSettings`: modo, min/max, pad, noRepeat, histórico, nomes, resultado) e o sorteio (`Raffle::draw`, `QRandomGenerator::global`), sem vídeo |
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
  - volta com o projeto (histórico, intervalo, resultado), Reset limpa.
- Telas conferidas por imagem (render da fonte em 1920×1080): parada, embaralhando, vencedor com confetes,
  nome; janela Raffle (Numbers e Names) e página do Add Input.
- **Não testado**: Windows (compilação e tela), selftest completo, uso com o operador clicando na janela de
  verdade (os botões foram exercitados pelo motor, não por clique).
