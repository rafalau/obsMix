# 40 — Scripts (JavaScript)

Sequências de ações escritas em **JavaScript**, com variáveis, `if`, laços e espera, usando as mesmas funções da API
(docs/15). **Settings > Scripting**: lista à esquerda, código à direita, **Start** / **Stop**, console embaixo.

```js
// Soma 500 no lance, mostra por 5 segundos e tira.
SetText("Lance", "VALOR", "+=500");
OverlayIn(1, "Lance");
Sleep(5000);
OverlayOut(1);
```

- O que se digita vale na hora (não depende do OK) e é salvo com o projeto (Preset). Abrir outro projeto para os
  scripts que estiverem rodando.
- O nome é único; em verde na lista, o script está rodando. Um script rodando não começa de novo: o segundo
  `ScriptStart` responde "Script already running".
- **Erro**: o script para, a linha fica vermelha no editor e a mensagem sai em vermelho no console e no log. Uma
  função que falha (input que não existe) só avisa no console, com a linha, e devolve `false`: o script segue.

## Sugestões e Test (2026-12-07, pedido do usuário)

- **Sugestões enquanto digita** (`ScriptComplete.*`, `ScriptEditor.*`): a partir da segunda letra, depois de um ponto e
  dentro das aspas. Dentro das aspas vêm os nomes do projeto: `SetText("` mostra os títulos, o segundo campo mostra os
  textos daquele título, `API.Function("` as funções da API, `OverlayIn(1, "` os inputs. **Enter** ou **Tab** aceita,
  **Esc** fecha, **Ctrl+Espaço** pede. É próprio: os editores prontos desse tipo são feitos para navegador, e
  embutir um navegador só para isso pesaria no app.
- **Test**: roda o script sem fazer nada no obsMix e diz o primeiro erro com a linha (em vermelho no editor; todos
  no console). Além de erro de JavaScript, acha função, input, campo de título e script que não existem, e `+=` num
  campo sem número. `Sleep` não espera; um script que não termina é testado por 2 s.
  Limites: só vê o caminho que o script percorre (um `if` que não entrou não é testado), e como nada é feito, um
  `GetText` depois de `SetText` ainda lê o texto antigo. O valor de cada função (volume, tempo) não é conferido.

## Iniciar de fora

Atalho de teclado, MIDI, Stream Deck, Triggers do input e API, com as funções:

| Função | Value |
|---|---|
| `ScriptStart` | nome do script |
| `ScriptStop` | nome do script |
| `ScriptStopAll` | |
| `ScriptStartDynamic` | o próprio código (um por vez) |
| `ScriptStopDynamic` | |

`http://127.0.0.1:8088/api/?Function=ScriptStart&Value=Meu%20Script` (espaço no endereço é `%20`, não `+`).

Nos atalhos (Settings > Shortcuts) e nos Triggers, ao escolher `ScriptStart` ou `ScriptStop` o campo Value vira a
**lista dos scripts** do projeto (`ValueEdit`, em `FunctionPicker.*`). Um script renomeado ou apagado depois aparece
como "(not found)": é só escolher de novo. Visto na tela no editor de atalhos; nos Triggers, não.

## O que o script pode chamar

| | |
|---|---|
| `API.Function(nome, {Input, Value, Duration, SelectedName, SelectedIndex})` | qualquer função da API; ou na ordem: `API.Function("Fade", 2, "", 1000)`. Devolve `true`/`false` |
| `API.XML()` | o XML de estado, como texto |
| `SetText(input, campo, valor)`, `GetText(input, campo)` | texto do título; `null` se não existe |
| `OverlayIn(n, input)`, `OverlayOut(n)`; `Overlay.Find(n).In(input)` / `.Out()` / `.Off()` | overlays |
| `Input.Find(nome, número ou key)` (= `API.Input`), `Input.Preview`, `Input.Output` | um input, ou `null` |
| do input: `.Key .Number .Name .Type .State .Position .Duration` | lidos na hora; `State` é `"Running"` ou `"Paused"`; tempos em ms |
| do input: `.Text(campo)`, `.Text(campo, valor)`, `.Function(nome, valor, duração...)`, `.WaitForCompletion(ms)` | `WaitForCompletion` espera o vídeo parar |
| `Sleep(ms)` | espera |
| `console.log(...)` (= `Console.WriteLine`), `console.error(...)` | escreve no console (últimas 500 linhas) |

Não há acesso a arquivos, rede nem ao sistema.

## SetText com += e -=

`SetText` com Value `+=10` ou `-=10` muda o **número que está no campo**, na API, nos atalhos e nos scripts:
`http://127.0.0.1:8088/api/?Function=SetText&Input=Lance&SelectedName=VALOR&Value=+=10`.

O jeito de escrever fica: `R$ 1.500,00` += 500 → `R$ 2.000,00`; `R$ 900` += 500 → `R$ 1.400`; `1500` += 10 → `1510`;
`Lote 009` += 1 → `Lote 010`. Campo vazio conta como 0. Sem número no campo, a função responde erro e nada muda. Com
mais de um número no texto, muda o primeiro. `1.500` e `1,500` são lidos como mil e quinhentos (três dígitos depois
do separador); `2.5` e `2,50` como decimais.

## Por dentro

- Motor: **QuickJS-ng** 0.18.0 (MIT) em `app/third_party/quickjs`, sem o módulo de arquivos/sistema.
- `ScriptRun.*`: um script rodando, na **sua própria thread** (prioridade baixa). Cada chamada ao obsMix é feita na
  thread da interface, uma por vez, como um clique; o script espera a resposta, a interface nunca espera o script.
- Parar acorda o `Sleep` e interrompe laços sem fim, mesmo dentro de `try/catch`. Limites: 64 MB de memória, 1 MB de
  pilha; passando de 200 chamadas por segundo, cada uma espera 10 ms (um laço sem `Sleep` não toma a interface).
- `Scripts.*`: lista, início/fim, projeto (`ui.scripts`); `ScriptsPanel.*`: a página; `NumberText.*`: o `+=`.

## Testado (2026-12-07, Linux)

- Selftest `OBSMIX_SELFTEST_ONLY=scripts` (8 verificações; as duas últimas: sugestões e Test): formatos do `+=`, sequência com `Sleep`, linha do erro,
  três laços ao mesmo tempo parados na hora e sem quadro perdido, volta com o projeto.
- No app, numa cópia do projeto: `Value=+=10` pela API, `ScriptStart`, `ScriptStartDynamic` com overlay entrando e
  saindo, página Scripting com a linha do erro em vermelho, scripts de volta depois de fechar e abrir.
- **Não testado**: compilar e rodar no Windows; cliques de verdade na página (as sugestões e o Test foram vistos na tela com digitação simulada);
  iniciar por tecla, Stream Deck ou Trigger (usam a mesma função da API).
