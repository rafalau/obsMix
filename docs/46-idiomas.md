# 46 — Idiomas: inglês e português (Brasil)

Pedido do usuário (2026-12-17): o programa em duas línguas, inglês (a de hoje) e português do Brasil, escolhida nas
configurações; traduzir tudo o que importa, menos os termos de corte que são universais (Cut, Fade, Wipe...).

## Como funciona

- **Settings > Display > Idioma / Language**: English ou Português (Brasil). Fica em `HKCU\Software\obsMix\obsMix`
  (`language` = `en` / `pt-BR`) e vale **na próxima vez que o obsMix abrir** (as janelas são montadas uma vez). O
  obsMix Controller lê a mesma escolha.
- O inglês é a base: os textos do código, sempre com `tr()`. O português vem de `app/resources/i18n/pt-BR.json`
  (texto em inglês → tradução), embutido no programa pelo `obsmix.qrc`.
- Tradutor próprio (`Language.cpp`: um `QTranslator` que procura o texto inglês nesse JSON). Não usa `lupdate` /
  `lrelease` (o Qt das dependências do OBS não traz as ferramentas de tradução), funciona igual no Linux. O contexto do
  `tr()` não conta: o mesmo texto em inglês tem a mesma tradução em todo lugar.
- Texto sem tradução aparece em inglês. Ficam em inglês de propósito: Cut, Fade, Wipe, Slide, Swipe, Stinger, FTB,
  Quick Play, Preview, Program, Output, Overlay, T-Bar, Master, Bus, Loop, Auto Next, Preset, Assets, Wipe Deck,
  Hidden Inputs, Audio Mixer, Stream, External, On / Off (como estado e nos botões; nas frases corridas fica "ligado"), nomes de protocolos (NDI, SRT, RTSP, OMT, PTZ...). "Input" fica
  "input", como o operador fala; "List" vira "Lista" (pedido de 2026-12-17).
- `--selftest` sempre em inglês (o teste acha botões pelo texto).
- Textos antigos que estavam em português no código (67) passaram para o inglês nesta etapa (a regra de 2026-11-11).

## Texto novo

Todo texto novo da interface em inglês com `tr()`, e a tradução no `pt-BR.json`. Para conferir:

```
python scripts/i18n-check.py
```

Lista os textos sem tradução (os termos acima aparecem nela de propósito), as traduções que o código não usa mais e
as que perderam um `%1` / `%n` (essas dão erro: a mensagem sairia quebrada).

Texto montado fora do `tr()` (`QStringLiteral`) não é traduzido; na barra de status, "Render Time" e "GPU Mem" passaram
para `tr()`.

## Testado

- Português escolhido: janela principal, barra de status, Settings, Add Input e o título do Controller em português;
  Cut / Fade / Wipe em inglês. "Add Input" virou "Adicionar" (o texto longo não cabia no botão).
- `i18n-check.py`: nenhuma tradução com `%1` / `%n` diferente.
- Selftest `wipe` com o português escolhido: 9/9 (roda em inglês).

## Não testado

- Cada janela e cada mensagem de erro em português (só as acima foram vistas na tela): algum texto pode não caber
  num botão estreito. Linux.
