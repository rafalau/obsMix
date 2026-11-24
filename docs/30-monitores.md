# 30 — Ferramentas dos monitores (Preview / PGM) e do Title Designer

Pedido do usuário (2026-11-22): reproduzir os ícones do cabeçalho do Preview/PGM do programa de referência (colorido, safe area,
engrenagem) e, no Title Designer, a safe area vertical, réguas e guias como no Photoshop. Referência: programa de referência User
Guide — Safe Areas p. 231 (+ p. 114: no streaming vertical, "use Safe Areas to enable the Square or Vertical
lines"), Waveform and Vectorscope Monitor p. 233–235.

## Safe Areas nos monitores (feito)

- Ícone "retângulo dentro de retângulo" no cabeçalho do **Preview e do PGM** (no programa de referência só no Preview; aqui nos dois,
  porque a Vertical é importante para o usuário no ar). Menu com **None** e opções que somam (várias ao mesmo
  tempo): **Safe Areas (EBU / SMPTE)** — action safe 93 %, title safe 90 % e cruz no centro, como na figura da
  p. 231; **80% / 90%**; **Grid 3 x 3**; **Grid 4 x 4**; **Square (1:1)** (linhas ciano); **Vertical (9:16)** —
  a faixa que fica no ar no streaming em pé (mesmo recorte do `PortraitSource`: altura inteira, centrada), bordas
  âmbar e laterais escurecidas. O ícone fica destacado quando há guia ligada. Lembrado por monitor
  (`monitor/preview/safeAreas`, `monitor/program/safeAreas`).
- `SafeAreas.cpp`: desenha dentro do callback do `ObsDisplay`, depois da imagem, em pixels do monitor (linhas de
  1 px nítidas em qualquer tamanho). **Nunca vai para a saída.** Cada linha/faixa é um sprite da libobs com o efeito
  Solid (nada de vertex buffer por quadro).
- Dois problemas achados no caminho:
  - o modo imediato da libobs (`gs_render_start/stop` com linhas) **derrubava o app** às vezes ao abrir; trocado
    por sprites;
  - o parâmetro de cor do efeito tem de ser posto **antes de cada desenho** (a segunda forma saía branca e
    opaca) — o mesmo do ticker (docs/14).
- Testado no `--demo`: todas as guias ligadas abriram 5 de 5 vezes; desenho conferido no Preview (Safe Areas +
  Vertical) e no PGM (grades + Square + Vertical); menu pelo teclado: None → 0, Vertical → 0x20 e a faixa aparece.

## Engrenagem do PGM (feito)

- No Preview a engrenagem abre o Input Settings (como antes). **No PGM** abre um menu (pedido do usuário: "no PGM,
  além de Input Settings, dá para trocar o output"): **Input Settings...** do input no ar e **Show in this window**
  → Output (padrão), Preview, MultiView ou qualquer input — as mesmas escolhas da seta do Fullscreen. Só a janela
  PGM muda; a saída continua a mesma. O título do monitor passa a dizer o que mostra ("MultiView", "Preview",
  "Input 5  nome"); com Output volta a nomear o input no ar. Lembrado (`monitor/program/view`, `.../input`).
- `MainWindowProgramView.cpp`.
- Testado no `--demo` (menu pelo teclado): MultiView aparece no PGM com o título "MultiView"; volta para Output
  ("3  Azul"); Input Settings abre o do input no ar.

## Title Designer: safe areas, réguas e guias (feito)

- **Safe area** virou menu com as mesmas opções dos monitores (EBU/SMPTE, 80/90 %, grades, **Square** e
  **Vertical 9:16** com laterais escurecidas e etiqueta embaixo); várias ao mesmo tempo; lembrado
  (`titleDesigner/safeAreas`; o antigo liga/desliga vira EBU). Os itens arrastados **grudam** nessas linhas.
- **Rulers** (Ctrl + R) em cima e à esquerda, em pixels do título, números que se ajustam ao zoom (1, 2, 5, 10, 20,
  50…), marca da posição do mouse nas duas réguas.
- **Guias como no Photoshop**: puxar da régua de cima (horizontal) ou da esquerda (vertical); arrastar para mover
  (mostra a posição; pixels inteiros, Shift solta); arrastar de volta para a régua apaga; os itens grudam nelas.
  Menu **Guides**: Show Guides (Ctrl + ;), Lock Guides, Clear Guides. Ficam **no título** (`"guides": {"x":[],"y":[]}`
  no `.obstitle`) e entram no desfazer.
- `TitleCanvasGuides.cpp` (o `TitleCanvas.cpp` passaria de 900 linhas).
- Testado no `--designer` com uma cópia de título de exemplo (configurações do Designer guardadas e devolvidas):
  réguas e safe areas na tela; puxei uma guia de cada régua; a horizontal arrastada de volta para a régua sumiu;
  salvo com `guides: {x: [358], y: []}`; o Headline arrastado para perto grudou em x = 358 exatos (e antes a borda
  direita grudou no fim da imagem). Não testado: Ctrl + R / Ctrl + ; pelo teclado, Lock e Clear pelo menu.

## Waveform Monitor / Vectorscope (feito)

- Ícone colorido (barras de cor) no cabeçalho do Preview e do PGM → menu **Waveform Monitor** com os modos do programa de referência
  (p. 233): None, Waveform RGB (+ Preview), Waveform Y (+ Preview), Parade RGB (+ Preview), Vectorscope
  (+ Preview), Vectorscope + Waveform Y (+ Preview). "+ Preview": imagem à esquerda, gráfico à direita; sem ele, o
  gráfico ocupa o monitor. Lembrado por monitor (`monitor/preview/scope`, `monitor/program/scope`).
- `Scopes.cpp` / `ScopeRenderer`: na thread de gráficos, a cada 3 quadros, o que o monitor mostra é desenhado
  pequeno (512 × 288) e copiado para a CPU **um ciclo depois** (nunca espera a GPU); uma **thread própria** faz o
  gráfico (contagem por coluna × nível BT.709 / Cb × Cr) com a escala (0–100 % a cada 25, círculo, eixos, linha de
  tom de pele, alvos 75 % e 100 % de R Mg B Cy G Yl); a thread de gráficos só envia a imagem pronta e desenha.
  A passagem entre as threads usa `try_lock` (a thread de gráficos nunca espera).
- Medido no `--demo` (quadros atrasados na saída, 25–30 s): sem gráfico 0,1 %; Waveform RGB + Preview no Preview e
  Vectorscope no PGM 0,1 % (duas vezes); Vectorscope + Waveform Y + Preview e Parade RGB + Preview 0; custo na
  thread de gráficos ≤ 0,56 ms (cópia) + 0,15 ms (desenho pequeno) + 0,24 ms (envio). Duas rodadas no começo deram
  24,6 % (durante capturas de tela PrintWindow) e 7,7 %, que não se repetiram — causa não achada; ficar de olho.
- Conferido na tela: forma de onda RGB de uma imagem; vectorscópio com uma cor vermelha (ponto perto do alvo R 75 %,
  a cor do demo é um vermelho escuro); troca de modo pelo menu. Selftest 114 PASS.
- Não testado: com uma câmera/vídeo real em movimento e com barras de cor de referência.
