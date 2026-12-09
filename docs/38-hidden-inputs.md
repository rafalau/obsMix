# 38 — Hidden Inputs

Para organizar: inputs que só servem de apoio (fundos, molduras, peças usadas como layer) saem dos inputs principais
e ficam numa aba própria.

- **Esconder**: botão direito no input > **Hide Input**, ou arrastar o input para a aba **Hidden Inputs** (à direita,
  na linha das abas de categoria). Ele some dos inputs principais e os de depois são renumerados, como se ele não
  existisse.
- **Numeração**: os escondidos são **H1, H2...** (na ordem em que estão na lista). O número aparece no tile, no
  Preview/Program, no mixer e em todas as listas de escolha (layers, Triggers, Shortcuts, MultiView...).
- **Continua disponível**: nos layers de outros inputs, nas escolhas de input e na API. A aba mostra quantos há:
  "Hidden Inputs (2)"; clicar nela de novo volta para TODAS.
- **Voltar**: na aba Hidden Inputs, botão direito > **Unhide Input**, ou arrastar para TODAS / uma categoria.
- **Salvo no preset** (`"hidden": true` na entrada).
- **API**: `Input=5` conta só os inputs principais; `Input=H1` acha um escondido; `Function=HideInput` /
  `ShowInput`. O XML de estado não lista os escondidos (controladores numeram os inputs que recebem);
  `<preview>`/`<active>` dão 0 quando o input lá é escondido. Quem conhece os escondidos pede `GET /api?Hidden=1`: o
  mesmo XML com eles também (`number="H1" hidden="True"`), e H1 em `<overlays>`/`<preview>`/`<active>`. É o que o
  obsMix Tittle Operator usa para escolher o GC e a List.

Por dentro: `Input::hidden`; `Engine::numberText` ("5" / "H2"), `shownNumberOf`, `inputByNumberText`, `setHidden`.
`Engine::numberOf` continua sendo a posição na lista inteira: é o que o projeto, o MultiView e as saídas guardam,
então esconder não muda nada salvo.

Testado (2026-12-07, cópia do projeto em sandbox): HideInput no input 3 → XML com 5 inputs numerados 1–5, aba
"Hidden Inputs (1)", Preview mostrando "H1" (PreviewInput Input=H1), ShowInput H1 → 6 inputs de novo.

`/api?Hidden=1` testado (2026-12-07, Linux, projeto real com 5 escondidos): `/api` igual ao de antes (5 inputs, 1–5);
com `Hidden=1`, os mesmos mais H1–H5. O obsMix Tittle Operator lista os escondidos nas escolhas de input. Não testado:
H em `<overlays>`/`<preview>`/`<active>` e uma List escondida. O `--selftest` não foi rodado.

## Adicionar na aba Hidden e trocar de aba mais leve (1.0 beta 4)

- **Adicionar com a aba Hidden aberta**: o que é adicionado (Add Input, arquivo arrastado do Explorer, Blank,
  Output) entra escondido (`putInShownCategory`). Antes ia para os inputs normais e parecia que nada tinha
  acontecido.
- **Trocar de aba**: cada miniatura que voltava a aparecer chamava `obs_display_update_color_space`, que espera a
  thread de vídeo. Com muitos inputs, isso somava uma travada.
  - Agora `ObsDisplay::resizeDisplay` não faz nada quando o tamanho é o mesmo; o ajuste de cor só acontece ao trocar
    de monitor (`QWindow::screenChanged`).
  - `applyFilter` muda só as miniaturas que mudam, esconde antes de mostrar e desenha tudo de uma vez
    (`setUpdatesEnabled`).
- Testado: compila. **Não testado no app** (publicado na beta 4 para o usuário testar pela atualização) e não
  medido.
