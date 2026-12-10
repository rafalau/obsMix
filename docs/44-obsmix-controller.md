# 44 — obsMix Controller

Programa à parte (`obsmix-controller.exe`, ao lado do `obsmix.exe`) para montar uma página de controles do obsMix
com widgets e operar por ela, em outro computador da rede ou na mesma máquina. Não usa a libobs: fala com o obsMix só
pela API (docs/15).

Código: `app/controller/` (alvo em `app/controller/controller.cmake`, incluído no fim do `app/CMakeLists.txt`).
Usa do app: `Theme`, `Icons`, `PageDialog`, `Widgets`, `FlowLayout`, `NdiLoad`, `SrtLink`.

Ícone próprio (badge violeta com três faders, `app/controller/resources/`), para não confundir com o obsMix.
Nenhum retorno vem pronto: o operador adiciona os que quiser (Add Widget > Return); os campos começam vazios.

## Sincronismo (sempre igual ao obsMix)

- `Connection` lê `GET /api` (XML de estado) a cada 250 ms, sem empilhar pedidos; 3 falhas seguidas → OFFLINE em
  vermelho em cima, e volta sozinho.
- Ao conectar, lê `GET /api/functions` (novo no obsMix): as funções da API em grupos, com o que pedem (Input, Value) e o
  texto de ajuda. É dali que vem a lista de funções dos botões; nada fica escrito à mão no Controller.
- Toda lista de inputs (escolher input, widget Inputs, Video List) é refeita quando o estado muda: input ou vídeo
  adicionado/removido no obsMix aparece/some na hora. Input que sumiu continua escolhido, marcado
  "(not in obsMix now)", e volta a funcionar se aparecer de novo (referência pela chave, com o título como reserva).
- Depois de enviar uma função, o estado é lido de novo na hora.

## Widgets (Add Widget)

| Widget | O quê |
|---|---|
| Inputs | um botão por input do obsMix, com tally (vermelho no ar, verde no Preview), filtro; clique = Preview ou Cut |
| Video List | os vídeos de uma List: atual em verde, tempo/restante, Previous/Play/Next, Loop, Auto Next, filtro, duplo clique toca |
| Return (NDI / SRT / RTSP) | o retorno do obsMix (ou qualquer fonte) na tela, ver abaixo |
| Button | uma ou mais ações (função + input + valor + espera), acende com o tally de um input |
| Text | escreve num campo de título (Send ou enquanto digita) |
| Label | mostra o texto de um campo de título ou um texto fixo |
| Score | placar: +N / −N / Reset num campo |
| Timer | contagem regressiva, cronômetro ou relógio num campo; ações quando a contagem acaba |
| Text List | linhas (colunas por Tab ou `;`) enviadas aos campos de um título; Previous/Next, filtro, abre txt/csv |
| Volume | volume e Audio on/off do Master ou de um input |
| T-Bar | fader de transição (SetFader) |

Edit (cadeado em cima): arrastar move, o canto redimensiona (grade de 10), duplo clique abre as propriedades, botão
direito duplica/remove; Delete e Ctrl+D. A página salva sozinha (`last.obsmixctl` em AppData, `QSaveFile` em thread)
e também como arquivo `.obsmixctl` (JSON) por New/Open/Save/Save As.

## Retornos (NDI, SRT, RTSP)

`Receiver` recebe e decodifica numa thread própria, entrega no máximo 30 imagens por segundo já no tamanho do widget
(a interface só desenha) e reconecta sozinho quando o sinal cai (sem imagem por 3 s → conecta de novo, 1 s entre
tentativas). Reaproveita o que o obsMix já tem:

- **NDI**: o carregamento do runtime saiu do `Ndi.cpp` para `app/src/NdiLoad.cpp` (mesmo código nos dois programas,
  recepção por TCP no Windows); lista de fontes achadas na rede, atualizada sozinha; opção de qualidade menor
  (stream de prévia do NDI).
- **SRT**: `SrtLink` (o mesmo das entradas SRT e do obsMix Link), caller ou listener, latência, senha; o MPEG-TS vai ao
  FFmpeg por AVIO próprio, como no `RtspSource`.
- **RTSP**: FFmpeg com as opções de baixo atraso da fonte RTSP (`rtsp://IP:8554/output1`, docs/34).

O Controller não carrega a libobs: `app/controller/obs-shim/util/{base,platform}.h` dão `blog()` e `os_gettime_ns()`
ao código dividido. Assim ele também compila mesmo com o obsMix aberto (não copia as DLLs da libobs).

## Stream Deck

O Controller abre `http://127.0.0.1:8098/deck` (`DeckServer`): lista os widgets com o tally e as ações de cada um
(`/deck?press=<id>&action=<ação>`). O plugin do obsMix (docs/27) ganhou a ação **obsMix Controller**: na tecla se
escolhe o widget e o que ela faz; o título é o nome do widget e a cor segue o tally.

## Instalador

Vai junto no instalador do Windows (atalho "obsMix Controller" no menu Iniciar, regra no firewall para os retornos).
No Linux é instalado pelo `cmake --install` junto com o obsMix (não testado no Linux).

## Testado (2026-12-10, Windows)

- Página com todos os widgets: tally, textos de título lidos ao vivo, Video List com os vídeos.
- Sincronismo: AddInput/RemoveInput no obsMix aparecem/somem no widget Inputs na hora.
- Text List mandando linha aos campos de um título; Timer pelo `/deck`; plugin com um Stream Deck simulado.
- Retorno RTSP (servidor de teste) e SRT (FFmpeg como listener): imagem; o SRT volta sozinho quando o envio para e
  recomeça.
- **Não testado**: retorno NDI recebendo imagem (não havia fonte NDI na rede), Stream Deck de verdade, Linux.
