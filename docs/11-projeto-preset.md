# Etapa 11 — Projeto: reabrir como estava + Preset (New, Open, Save, Save As, Last)

Pedido: "ao abrir... melhor ser reabrir com as últimas configurações e inputs".

## Como funciona para o operador

- **Abrir o obsMix reabre o último projeto**: as mesmas entradas com seus arquivos, câmeras, NDI, cores e páginas; os itens da List (nomes, ✓, Mark In/Out, item atual, Auto Next, Auto First, Loop); o Mark In/Out e o Loop dos vídeos; o mixer de cada entrada (fader, ganho, barramentos M/A–G, Auto, mono/estéreo, delay, EQ, compressor, gate); as transições 1–4 (tipo e duração); os nomes das categorias e a categoria de cada entrada; o Preview e o Output.
- **Nada começa a tocar sozinho**: a entrada que estava no Output volta ao ar, mas um vídeo fica pausado no quadro até alguém dar play.
- **Queda ou falta de energia**: o projeto é gravado sozinho ~2 s depois de qualquer mudança, então ao reabrir volta como estava.
- **Arquivo que sumiu**: a entrada volta mesmo assim, sem imagem, e a barra de status avisa por 30 s quais arquivos não foram achados (lista completa no tooltip).
- **Se o obsMix travar ao reabrir o projeto**, na próxima vez ele não tenta de novo: deixa o arquivo de lado (`last (falhou ao abrir <data>).obsmix`) e abre vazio, com aviso. Um arquivo corrompido tem o mesmo tratamento.
- **Preset** (barra de cima):
  - **New** fecha todas as entradas.
  - **Open** abre um `.obsmix`.
  - **Save** grava no preset em uso; sem preset em uso, pergunta onde gravar.
  - **Save As** grava em outro arquivo.
  - **Last** abre o último preset aberto ou salvo.
  - New, Open e Last pedem confirmação (Cancelar é o padrão) e avisam se o Output vai mudar durante gravação ou transmissão.
- `obsmix.exe --blank` abre vazio. A sessão continua sendo gravada como o novo "último projeto".
- `--selftest` e `--demo` não leem nem gravam o projeto.

## Onde fica

- Último projeto: `%APPDATA%\obsMix\obsMix\last.obsmix` (JSON legível).
- Preset em uso / último preset: registro `HKCU\Software\obsMix\obsMix\project` (`preset`, `lastPreset`). A marca `restoring` existe só enquanto o projeto está reabrindo.
- Configurações da máquina (dispositivos de áudio, barramentos, gravação, transmissão, IPs NDI) continuam no registro, como antes, e não vão no projeto.

## Código

- `EngineProject.cpp`:
  - `Engine::projectJson()` e `Engine::loadProject()`: formato `version: 1`. Cada entrada leva `type`, `name`, `category`, `loop`, `settings` (as configurações da fonte libobs, exceto `start_paused`/`start_ms`, que o motor define), marks, `audio`. A List leva `items`/`index`/opções.
  - `removeAllInputs()`.
- `ProjectStore.*`:
  - A cada 2 s monta o JSON na thread da interface (barato) e só grava se mudou.
  - A gravação roda numa thread de trabalho própria (`QThreadPool` de 1 thread, em ordem) com `QSaveFile`: grava num temporário e renomeia, então uma queda no meio nunca deixa o arquivo pela metade.
  - No fechamento grava e espera.
- `MainWindowPreset.cpp`: botões do Preset.
- `main.cpp`: cria o `ProjectStore` (exceto em selftest/demo), restaura e liga o autosave.

## Corrigido no caminho

- **Painel List podia derrubar o obsMix.** Ao remover a List mostrada, as linhas antigas continuavam no painel. Se em seguida aparecesse uma List nova, ainda vazia, `updateLive` lia itens que não existiam (crash encontrado no teste New → Last). Agora as linhas são limpas, e `updateLive` nunca passa do tamanho da lista.

## Testado (2026-11-11)

- **Projeto feito à mão**: 2 vídeos (um com Mark In/Out + Loop + fader 50% + barramento A; outro com arquivo inexistente), uma List com 4 itens (vídeo, item desmarcado, foto, vídeo com marks; item atual = foto), uma cor, uma foto, transição 2 = Slide 1500 ms, categorias nomeadas, Output = 1, Preview = 3.
  - Abriu tudo certo na tela, com o aviso do arquivo faltando.
  - O arquivo regravado pelo obsMix ficou igual ao original, campo a campo.
- **Save As → New → Last** pela tela: preset gravado; New esvaziou após a confirmação; Last trouxe tudo de volta. Drops 0/0/0.
- **Processo morto à força** (simulando queda): reabriu igual.
- **`--selftest`**: 10/10 PASS, e o `last.obsmix` não foi tocado.
- **Não esclarecido**: numa primeira rodada do teste apareceram 474 quadros perdidos na renderização, entre a abertura e o Save As. Repetindo a mesma sequência, deu 0. Pode ter sido a máquina ocupada (dump de crash/compilação) naquele momento, mas não foi comprovado. Se voltar a acontecer, o indicador Drops mostra.
- **Não testado**: projeto com câmera e NDI reais reabrindo (as configurações de dispositivo/fonte são as da libobs e vão no projeto), e arquivo em disco de rede.

## Arquivos que sumiram, List vazia e janela Open Preset (2026-11-12)

Pedido: "List deve ser possível adicionar em branco... se salvar o projeto e não encontrar os arquivos da List, ele
mantém o input e abre em branco com a opção para adicionar novos... outros inputs que não forem List, caso não estejam
mais no disco, não precisam abrir... veja como o programa de referência sinaliza quando não encontra um input".

- **Como o programa de referência faz** (visto no programa de referência Trial em 2026-11-12): ao abrir um preset aparece a janela **Open Preset** — nome
  do preset, "One or more files are missing, click Locate File for each item" em vermelho, a lista Type / Title / Path
  com uma caixa por entrada (as que faltam em vermelho), e Unselect All, Locate File, Open, Append, Cancel. Depois de
  aberto, a entrada que falta vira "Offline - nome". O usuário confirmou que uma List com os arquivos mudados abre vazia.
  - Cuidado: no programa de referência, o botão Open (e a API OpenPreset) fecha o preset atual antes dessa janela; Cancel deixa um
    projeto vazio. Aconteceu no teste e o preset foi reaberto do arquivo (que não tinha sido tocado).
- **obsMix**:
  - **List vazia**: Add Input → List com nenhum arquivo cria a List (preta); o painel List abre do lado do mixer para
    adicionar ("Empty List: Add files"). Tirar todos os itens também deixa a List vazia em vez de recusar.
  - **Ao abrir um projeto** (Open, Last, e a reabertura do `last.obsmix` ao iniciar): uma List volta sem os arquivos
    que sumiram (vazia se não sobrar nenhum); **qualquer outra entrada cujo arquivo sumiu não é aberta**. A barra de
    status diz "Not found (left out): ...". (Sequência de imagens, que virá depois, seguirá a regra da List.)
  - **Janela Open Preset** (`OpenPresetDialog.cpp`), como a do programa de referência, em Open e Last: Type / Title / Path, caixa por
    entrada, faltando em vermelho (List: "2 item(s), 1 missing"), a mensagem em vermelho, **Locate File** (escolhe o
    arquivo no lugar novo; os outros arquivos que faltam e estão na mesma pasta nova — entradas e itens de List — são
    corrigidos juntos), **Unselect All / Select All**, **Open** (substitui as entradas, com a confirmação de sempre),
    **Append** (acrescenta as entradas e os assets do arquivo depois das atuais; não muda Output, transições, data
    sources nem a janela), **Cancel**. Entrada desmarcada vai com `"skip": true` e não é criada (os números das outras
    continuam, para layers e Output baterem).
  - Video criado de projeto sem `restart_on_activate` (projeto antigo ou escrito à mão) começava a tocar sozinho ao
    abrir; agora o motor força `restart_on_activate=false` para Video e List.
- **Testes**: `--selftest` "List vazia: cria, recebe itens, volta a vazia" e "projeto com arquivos sumidos: List fica, o
  resto não abre" (Video sumido não abre, List pela metade fica com 1 item, List toda sumida fica vazia, entrada com
  skip não abre). Na tela (com o `last.obsmix` e o registro do usuário guardados e devolvidos): Open de um preset com
  6 entradas → janela com 5 em vermelho → Locate File na FOTO A (pasta "MOVIDO") corrigiu a FOTO A e a FOTO B → Open:
  SUMIU ficou de fora, FOTO A/B abriram, LISTA METADE com 1 item, LISTA SUMIDA vazia e preta, aviso na barra de status.
  Add Input → List sem arquivos → List preta + painel List aberto.
- **Não testado**: Append na tela; desmarcar uma entrada na tela (só pelo selftest, com `skip`); pasta de rede.

## Verificação do que é salvo (2026-11-17)

Pedido do usuário: "verifica se não falta nada para entrar no save".

**Faltava:** volume e mute do **Master** e dos **buses A–G**. Nada salvava, e ao reabrir tudo
voltava para 100 %.
- Agora vão no projeto, como no preset do programa de referência: `"mixer": {"masterFader", "masterMuted",
  "buses": [{"fader", "muted"}]}`.
- O Append de um preset não mexe no mixer atual.
- Testado no projeto do usuário: Master em 73 pela API → fechar e reabrir → 73; depois devolvido
  a 100.

**Conferido e já salvo:**

| Onde | O quê |
|---|---|
| Projeto | Inputs: tipo, nome, key, categoria, minimizado, loop, velocidade, Auto Play/Restart/Pause, Mark In/Out, posição, layers, Colour Adjust/Key, itens e opções da List, Photos, configuração da fonte (arquivo, URL, cor, título e valores/presets), áudio por input (fader, on, follow, rota, ganho, pad, delay, modo, EQ, compressor, gate, fone, visível) |
| Projeto | Preview, Program, transições 1–4, Data Sources, Assets, nomes das categorias, mixer (novo) |
| Registro | Formato de saída, Fullscreen 1/2 (monitor e fonte), Outputs 1–4 (fonte, NDI/OMT/SRT), MultiView, gravação, 3 canais de streaming, API, buses (ligado, nome, ao Master), dispositivos de saída de áudio, fone, Auto Mix, roteamento padrão, FTB com áudio, Video Call, painéis soltos (posição) |

**De propósito, não salvo**: o que está no ar nos Overlays, FTB ligado, solo,
T-bar, gravação ou streaming em andamento. A janela principal sempre abre maximizada.

Selftest 92/92 (85 + 7 de PTZ).

## Aviso ao salvar (2026-11-19)

"Quando salvar, tanto no obsMix quanto no Title, tem que aparecer algo dizendo salvando... pode ser rápido mas tem
que aparecer." Como a barra de status fica quieta (pedido do usuário), o aviso é um selo flutuante no topo da janela
(`Toast.cpp`): azul "Saving preset..." / "Saving title..." ao clicar, verde "Saved · arquivo" quando a gravação (em
thread) termina, vermelho "Not saved" se falhar (com a mensagem de erro); some sozinho (~1,6 s; erro 4 s). O
autosave não mostra nada.
Testado: Save do Title Designer (verde com o nome, sumiu em < 3 s) e do preset no obsMix (com um arquivo de teste;
configurações e `last.obsmix` do usuário guardados antes e devolvidos depois).

## Uma só cópia do obsMix (2026-11-21)

"Atualmente é possível abrir o programa, e abrir outro e outro... o ideal é travar a abertura apenas uma vez... tanto
ele como o app de título." (`SingleInstance.cpp`)
- A primeira cópia trava `%APPDATA%\obsMix\obsMix\running.lock` logo no início (antes da abertura) e abre um canal
  local (por usuário). Abrir de novo (ícone, "Abrir com", `--designer=`) entrega a linha de comando à cópia aberta e
  fecha na hora: a janela dela vem para a frente, `--designer[=arquivo]` abre o Title Designer nela, arquivos viram
  entradas. Se a aberta não responder em 30 s (ainda fechando), avisa e fecha.
- Depois de uma queda a trava antiga não atrapalha (o Qt vê que o processo dono não existe); ao fechar normalmente ela
  é apagada. `--demo` e `--selftest` ficam fora (modos de teste, rodam ao lado).
- Testado com um executável de teste (a cópia do usuário estava presa fechando e travava o `obsmix.exe`): A aberta; B
  fechou sozinha (1 cópia); C com `--designer=` fechou e a A abriu o Title Designer com o título; A derrubada à força
  e D abriu normalmente; trava existe com o app aberto e some ao fechar. `last.obsmix` e configurações do usuário
  guardados antes e devolvidos depois.
- (2026-11-22) O aviso esmaecia torto: "some primeiro na barra do meio e ainda continua sob o Preview e PGM por um
  instante". O Preview e o PGM são janelas nativas de vídeo; um widget esmaecendo por cima delas atualizava em
  ritmos diferentes. Agora o aviso é uma janelinha própria (sem borda, sem foco, transparente ao mouse) sobre a
  janela do obsMix, que esmaece inteira (`windowOpacity`). Medido (só o retângulo do aviso, conferindo que era ele
  no topo): esquerda, meio e direita somem no mesmo quadro.

## Arquivos que mudaram de lugar: Missing Files (2026-11-24)

Pedido: "se abrir e ver que tem arquivos offline... uma janela perguntando se quero localizar... eu aponto a pasta
e ele reconecta tudo".

- Antes de um projeto abrir (ao iniciar, no Open e no Last), se faltam arquivos, a janela **Missing Files** lista
  cada um (nome, onde estava, onde está agora). **Locate Folder...** procura na pasta escolhida e em todas as
  subpastas (as ocultas ficam de fora), numa thread separada (a tela não trava; o botão vira **Stop**). Para cada
  arquivo, fica o achado com o nome igual que mais combina com o caminho antigo (mais pastas iguais no fim).
- Religa: arquivo dos inputs (Video, Image, Title, Browser local), itens de List, pasta de Photos, Assets e Data
  Sources de arquivo (`MissingFiles.cpp`). Pode apontar outra pasta para os que faltarem; **Open without them**
  segue como antes (inputs sem arquivo ficam de fora).
- Ao iniciar, se ainda faltar algo, guarda antes uma cópia `last (arquivos faltando <data>).obsmix`: o salvamento
  automático gravaria o projeto sem esses inputs (foi o que aconteceu antes desta janela existir).
- Testado pelo usuário: pastas movidas de `D:` para a pasta de usuário; o projeto voltou com os 22 caminhos
  certos e nenhum faltando. Não testado: busca cancelada no meio, pasta enorme (limite: 3 milhões de itens).

### Vários apontamentos e mudança de pasta aprendida (2026-11-24)

Reclamação: "alguns arquivos estavam numa pasta e alguns em outra... só dá direito a fazer um e aí não veio
tudo". Visto no projeto: só a List VIDEOS voltou; títulos, vinhetas, EXTRAS e outros ficaram de fora (foi
apontada só a pasta dos vídeos, e a busca só olhava dentro dela).

- Cada arquivo achado mostra como a pasta mudou (as partes do caminho que não batem no começo:
  `D:/Dropbox/…` → `C:/Users/<você>/Dropbox/…`). Essa mudança é testada em **todos** os que faltam (um teste
  por arquivo, na thread de trabalho): apontar a pasta VIDEOS já traz as vizinhas (EXTRAS, vinhetas).
- A janela fica aberta: achados em verde, os que faltam em vermelho; o texto diz "Found X of Y - Z still
  missing"; Locate Folder pode ser usado quantas vezes for preciso (abre ao lado da última pasta escolhida);
  **Locate File** (ou duplo clique) aponta um arquivo só, e a mudança dele também vale para os outros.
  Durante a busca, contagem ao vivo e **Stop**.
- As mudanças ficam lembradas (`missing/moves`, as 30 últimas): o próximo projeto com as mesmas pastas
  antigas já abre a janela com tudo verde.
- Testado (gancho temporário, pastas de teste no lugar das reais): 6 arquivos em duas pastas que mudaram
  para lugares diferentes; 1º apontamento só na pasta VIDEOS → 4 de 6 (vídeos + EXTRAS + vinheta pela
  mudança aprendida); 2º apontamento na outra pasta → 6 de 6, Open, projeto com os 6 caminhos certos;
  reaberto sem apontar nada → 6 de 6 pelas mudanças lembradas. Não testado: Locate File (caixa de arquivo
  do Windows) e Stop no meio de uma pasta grande.

## Abertura sem janela branca: inputs carregados no splash (2026-12-06, pedido do usuário)

- **Antes:** o splash fechava e a janela aparecia antes de o projeto reabrir. A janela ficava branca uns 5 s e
  parecia erro.
  - Medido com um projeto de 22 inputs: mostrar a janela pela primeira vez levou 2,6 s, porque cria as janelas de
    vídeo.
  - Depois, 1,2 s para criar os inputs e 1,4 s até o primeiro desenho.
- **Agora:**
  - o splash continua aberto enquanto os inputs são criados, com "Loading inputs N of M: nome" para cada um
    (`Engine::loadProgress`, chamado em `loadProject`);
  - a barra: motor até 80 %, janela 81 %, inputs de 82 a 98 %, "Opening the window..." 99 %;
  - a janela só aparece com tudo dentro, e o splash fecha 200 ms depois, quando ela já se desenhou;
  - se aparecer a janela de arquivos faltando, o splash se esconde enquanto ela está aberta, senão ficaria por
    cima dela.
- **Testado:**
  - com o projeto de 22 inputs, fotos do splash a cada ~0,3 s mostram cada input sendo carregado;
  - a janela principal só fica visível no fim, e a primeira foto dela já está completa;
  - `--demo` e `--selftest` abrem normalmente.
- **Não testado:** a janela de arquivos faltando durante a abertura.
