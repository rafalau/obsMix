# 35 — Triggers (ações automáticas por input) e funções de bus

Pedido do usuário (2026-11-29): nas configurações do input, **Triggers** como no programa de referência. Quando o
input entra ou sai do PGM, ou o vídeo termina, uma função da API roda sozinha. O uso principal: cortou para o
apresentador → o **Bus B vai para o Master**.

## Como usar

- ⚙ do input → página **Triggers**. Botões Add / Edit / Remove; duplo clique também edita.
- Cada trigger tem:
  - **When**: o evento (lista abaixo);
  - **Function**: as mesmas funções da API e dos atalhos (docs/15, docs/27);
  - **Input**: "(this input)" por padrão, ou Preview, Output, ou outro input;
  - **Value**;
  - **Delay**: espera, em ms, antes de rodar.
- **Function**: uma busca. Digite palavras ("master bus", "overlay 2", "volume") e a lista mostra só as funções que
  têm todas elas no nome, no grupo ou na descrição ("What it does"); Enter escolhe a primeira.
- **Input** e **Value** só aparecem quando a função usa:
  - uma função de bus não tem Input;
  - o Value mostra o que digitar ("Bus: A..G", "Volume 0-100"...);
  - `ApiFunctions::usage`.
- O editor de Atalhos (docs/27) usa o mesmo seletor (`FunctionPicker`).
- **Test** roda a função na hora, para conferir.
- Os triggers ficam salvos no projeto e vão junto quando o input é clonado.

### Eventos (os mesmos nomes do programa de referência)

| Evento | Quando |
|---|---|
| OnTransitionIn | o input vai para o Output (Cut, transição, Quick Play, T-bar, CutDirect pela API...) |
| OnTransitionOut | o input sai do Output |
| OnCompletion | um Video chega ao fim (sem Loop); uma List termina o último item (sem Loop / Auto Next) |
| OnOverlay1In … OnOverlay4In | o input entra no Overlay 1–4 |
| OnOverlay1Out … OnOverlay4Out | o input sai do Overlay 1–4 |

Exemplo do usuário: no input do apresentador,
- `OnTransitionIn` → `BusXSendToMasterOn`, Value `B`;
- `OnTransitionOut` → `BusXSendToMasterOff`, Value `B`.

## Funções de bus novas na API (nomes do programa de referência)

O Value é o bus: `M` (Master), `A` … `G`.

- `BusXAudio` / `BusXAudioOn` / `BusXAudioOff`: liga/desliga o bus; com `M`, o Master.
- `BusXSendToMaster` / `BusXSendToMasterOn` / `BusXSendToMasterOff`: o bus vai ou não para o Master.
- `BusXSolo` / `BusXSoloOn` / `BusXSoloOff`.
- `BusAAudio` … `BusGAudio` (+ On / Off): o mesmo, sem Value.
- `SetBusAVolume` … `SetBusGVolume`: Value 0–100.
- `AudioBus` / `AudioBusOn` / `AudioBusOff`: o input (Input) no bus do Value. `M` é o Master, e dá para passar
  várias letras de uma vez ("AB").

## Como funciona

- `Engine::inputEvent(input, evento)`:
  - `finishSwap` emite o OnTransitionIn do novo e o OnTransitionOut do antigo;
  - `toggleOverlay` emite os OnOverlayNIn/Out;
  - o fim da List em `listItemEnded` e o do Video emitem o OnCompletion. Um Video sem Loop é pausado pelo
    `checkMarks` pouco antes do fim (ou no Mark Out), segurando a última imagem; o player nunca chega ao fim e o
    `media_ended` dele não vem. Por isso o `checkMarks` emite o OnCompletion junto com essa pausa (depois do fade
    do som). Antes, os triggers OnCompletion de um Video nunca rodavam.
  - Um `Restart` logo depois (o trigger "OnCompletion → Restart") volta ao início **pausado**, mesmo que a pausa
    ainda não tenha sido aplicada pela libobs. Se voltasse tocando, chegava ao fim de novo e disparava de novo.
- `InputTriggers` (`InputTriggers.cpp`) roda cada trigger do evento com `QTimer` (o atraso, ou 0):
  - **nunca dentro** do corte que o causou;
  - na thread da interface, por `ApiFunctions::run`, igual a um atalho;
  - fica no log: `[obsMix trigger]`.
- **Círculo**: triggers que disparam uns aos outros (A corta para B, B corta para A...) param depois de 30 execuções
  em 2 s, com um aviso no log.
- Página: `InputSettingsTriggers.cpp`. Salvos em `inputJson` / `inputFromJson` (`"triggers"`).

## Testado

- Selftest (`OBSMIX_SELFTEST_ONLY=triggers`, também no teste completo):
  - CutDirect para um input com OnTransitionIn → `BusXSendToMasterOn B`: o Bus B vai ao Master;
  - cortar para outro (OnTransitionOut → Off): sai;
  - OnOverlay1In → `SetBusBVolume 37` com Delay 400 ms: aos 150 ms ainda não mudou, aos 650 ms está em 37.
  - Video sem Loop no Overlay 2 com OnCompletion → `OverlayInput2` (ele mesmo) e `Restart`: no fim sai do Overlay e
    volta ao início (tempo 33 ms). Sem a correção: ficava no Overlay, e o Restart rodava várias vezes.
- `OverlayInputXOut` / `Off`: sem Input escolhido, o trigger tira **o que estiver** no Overlay; nesse caso a
  janela mostra "(whatever is on it)" no lugar de "(this input)". Para tirar só o próprio input, escolha-o na
  lista: se outro já tiver entrado no Overlay, ele fica (`Usage::anyInput`).
  Selftest: Out com outro input não tira nada; Off com o input tira na hora (a transição já não tem a fonte A).
- Os selects (When, Input) abrem colados no campo: `combobox-popup: 0` no tema, para todos os selects do app.
  Antes, com o estilo Fusion, a lista abria com o item escolhido em cima do campo. Com um input lá embaixo na lista
  (o 17º, por exemplo), ela abria muito acima.
- Não testado com o operador: OnCompletion de um vídeo real no ar.
