# 48 — Plugin Leilão de Gado

Plugin (docs/47) para quem faz o GC de leilão de gado: cadastro dos leilões e lotes, e a operação com o lance.
Código em `app/plugins/gado/`; instalador: `.\scripts\plugin-installer.ps1 -Name gado`.

## Cadastro (botão Leilões...)

- Leilão: nome, local e **telefones para lances** (como no Title Operator): cada um com descrição (maiúscula,
  ex. LANCES 1) e número com máscara (`00 0000-0000` / `00 0.0000-0000`); Novo telefone, Subir, Descer, Remover.
- Lotes: número do lote, animais / quantidade, peso (kg). Adicionar / remover à mão ou **Importar Excel / CSV**:
  com cabeçalho acha as colunas pelo nome (lote; animais / quantidade / qtd / descrição; peso / kg), sem cabeçalho
  usa as colunas 1, 2, 3. Peso aceita `1.250`, `980,5`, `1250.5`. Leitura numa thread.
- Salvo em `%APPDATA%\obsMix\obsMix\plugins\obsmix-plugin-gado\gado.json` (gravado numa thread logo depois da
  mudança; ao fechar o obsMix, na hora). Não vai no projeto.

## Operação (aba Leilão, ao lado de List / Audio Mixer; solta em janela pelo pino)

- Escolhe o leilão e o lote (lista ou digitar o número + Enter; aí o cursor vai para o lance).
- Campos: LOTE, ANIMAIS, PESO, PESO @, R$ KG, R$ @, LANCE ATUAL.
  - **@ = peso / 30**; **R$ KG = lance / peso**; **R$ @ = lance / @**.
  - Ao contrário: digitar o **PESO @** muda o peso (× 30); digitar **R$ KG** ou **R$ @** muda o **lance**
    (R$ KG × peso, R$ @ × @). Lote, animais e peso editados aqui ficam salvos no lote.
- Lance: digita e Enter; botões +5 +10 +20 +50 +100 −10 −20 e Zerar. **Trocar de lote zera o lance**
  (como no Title Operator).
- Números no formato brasileiro (`12.000,00`).

## Saída para o GC (JSON, o GC puxa)

Os endereços ficam em **Configurações...** do plugin, com Copiar.

- **Operação**: `http://IP:8088/api/plugin/gado`, uma lista com um objeto, como o `operacao.json` do Title
  Operator: `LEILAO`, `LOCAL`, `LOTE`, `ANIMAIS`, `PESO`, `PESO_ARROBA`, `LANCE`, `RS_KG`, `RS_ARROBA`,
  `PROXIMO` (lote seguinte) e os telefones nos três modos:
  - inline: `TELEFONES_LINHA` (números separados por `   |   `);
  - um em cima do outro: `TELEFONES_QUEBRA_LINHA` (um por linha);
  - cada um: `TELEFONE_1_DESCRICAO`, `TELEFONE_1_NUMERO`, `TELEFONE_2_...`.
- **Telefones (um a um)**: `http://IP:8088/api/plugin/gado-telefones`, tabela `[{"DESCRICAO", "NUMERO"}]` (só os
  que têm descrição), como o `telefones.json` do Title Operator: o GC passa linha a linha.

## Gravação de cada lote (2026-12-17)

- **Configurações...** (no painel, ou Settings > Plugins > Settings...): pasta de gravação, input do GC, e a
  qualidade da gravação: **Output 1–4**, tamanho (o do output, 1920x1080, 1280x720, 854x480; escala na GPU com
  encoder de hardware), bitrate do vídeo e do áudio. Salvo no `gado.json`.
- Escolhida a pasta, entra no projeto uma **List dessa pasta com Sync with Folder** (`Host::folderList`; um projeto
  novo ganha a List no próximo ENTRAR GC).
- **ENTRAR GC**: `OverlayInput1In` com o input do GC e começa a gravar (botão vermelho **TIRAR GC**, `REC mm:ss`).
- **TIRAR GC**: `OverlayInput1Out`, para a gravação e renomeia para `LOTE-ANIMAIS-PESO.mp4` (o lote escolhido na
  hora de tirar; nome repetido ganha ` (2)`). A gravação é feita em `<pasta>/.recording/` e só passa para a pasta
  com o nome final, então o Sync da List só vê o vídeo pronto, que entra no fim da List sozinho.
- **DESCARTAR** (botão vermelho, com confirmação): tira o GC (`OverlayInput1Out`), interrompe a gravação e apaga o arquivo;
  nada vai para a pasta. O botão volta a ENTRAR GC.
- A gravação é um **clipe** do motor (`Engine::startClip` / `stopClip`, `EngineClip.cpp`): encoders e arquivo
  próprios, ao lado do botão Gravar do obsMix (dá para gravar o programa inteiro e os lotes ao mesmo tempo).
  Selftest: `clipe: grava ao lado da gravacao, em 1280x720...` (`OBSMIX_SELFTEST_ONLY=output`).
- Fechar o obsMix no meio de uma gravação de lote deixa o arquivo em `.recording/` (não é renomeado).

Testado no app: ENTRAR GC pôs o LOWERTHIRD no Overlay 1 do PGM e criou a List `gravacoes`; Descartar tirou o GC,
interrompeu e apagou (pasta vazia); TIRAR GC salvou `22-1 BEZERRA-114.mp4` (1280x720, H.264 + AAC, 6,3 s), que entrou na
List. Não testado: Output 2–4 numa gravação de lote no app (o selftest grava o Output 1), disco de rede.

## Testado (2026-12-17, Windows, no app)

Lote 22 (450 kg) → 15 @; lance 12.000 → R$ KG 26,67, R$ @ 800; +100 → 12.100; PESO @ 20 → 600 kg; R$ KG 30 →
lance 18.000; trocar para o lote 23 → lance 0,00; digitar 24 + Enter escolhe o lote; importar CSV com cabeçalho
(`Lote;Animais;Peso`, `1.250`, `980,5`); telefones: descrição em maiúscula, máscara `11 9.8765-4321`, Subir, os
dois JSONs. Não testado: Excel (.xlsx) real do usuário, um GC lendo os JSONs, a janela solta, o instalador.

## Falta

- Ajustes de detalhe que o usuário vai passar.

## Atalhos (2026-12-18)

**Configurações... > Atalhos** (separados dos do obsMix, docs/47): ENTRAR GC / TIRAR GC (a mesma tecla), DESCARTAR
(a primeira vez pergunta, apertar de novo confirma), **Lance com o valor que se quiser** (cada tecla com o seu: 10, 35,
-20...), Zerar o lance, Próximo lote e Lote anterior. No Stream Deck a tecla do GC mostra ENTRAR GC ou TIRAR GC em
vermelho, e a de descartar mostra CONFIRMA? enquanto pergunta.

Testado no app, com as teclas do Stream Deck simuladas por `/api/streamdeck`: todas as funções, F9 com o cursor no campo
do lance, gravar e descartar, tecla repetida recusada, lista lida ao reabrir. Não testado: um Stream Deck e um
controlador MIDI de verdade.

## Novidades (2026-12-29, de um colaborador)

- **Lote**: a caixa mostra LOTE | ANIMAIS | PESO em colunas; completa pelo começo do número; `|` no fim pede o
  número exato. Importa também TXT (`lote|animais|peso`). Tab passa pelos campos na ordem da operação.
- **Show R$ on the GC**: o lance no JSON com ou sem "R$ ".
- **GC de nomes** (NOME | PROFISSÃO): lista própria (Names..., importa TXT/CSV/Excel), JSON `gado-nomes` (o
  escolhido) e `gado-nomes-lista`.
- **GC da mesa operadora**: telefones (a linha inteira) e descrição, cada um com lista (Phones..., Descriptions...),
  JSON `gado-mesa-telefones(-lista)` e `gado-mesa-descricao(-lista)`. O GC lê esses JSON por um Data Source (o
  plugin não escreve em nenhum input pelo nome).
- **GC actions** (Settings): funções da API rodadas por ENTER GC e por TAKE GC OUT, além do GC e da gravação
  (ex.: Cut para a câmera); vazias por padrão.
- **Gravação do PGM sem overlays**: botão RECORD PGM WITHOUT OVERLAYS / STOP CLEAN RECORDING; o arquivo leva o
  número do lote atual no fim da gravação (sem lote: "no lot" + data e hora).
- Atalhos de cada passo de lance (`step<N>`), **Always on Top** do painel, larguras das colunas da tabela salvas.
- Precisa do obsMix com a interface de plugin 3 (docs/47): o plugin instalado antes não carrega até ser instalado
  de novo.
