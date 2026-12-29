# Etapa 7 — Entrada List (playlist de arquivos)

A entrada **List** é uma única entrada com vários arquivos tocados em sequência.
(A **PlayList** da barra de baixo do programa de referência é outra coisa — uma sequência de *entradas* — e ainda não existe.)

## Como usar

- **Add Input ▴ → Lista (List)...**: escolhe vários arquivos (vídeo, áudio, imagem ou lista `.m3u`). A entrada é criada e o editor **List** abre no painel à direita.
- **Botão direito** na entrada (miniatura do bloco, Preview ou Output): no topo aparecem os itens da lista — clicar num pula para ele (continua tocando se estava tocando ou no ar). Depois vem **Edit Items**, que abre o editor.
- O editor fica no painel à direita das entradas, como aba ao lado do **Audio Mixer**: os botões **List** e **Audio Mixer** da barra de categorias trocam de aba (clicar na aba que já está aberta esconde o painel). O alfinete solta o painel numa janela própria e prende de volta.
- No editor (de cima para baixo):
  - **Seletor** com todas as entradas List ("6   List", "7   List 2"): escolhe qual está sendo editada. Sem nenhuma escolhida, abre a primeira.
  - Botões, depois a lista de itens (sem cabeçalho de colunas), depois os quatro botões de opção e o tempo restante.
  - **Auto Next** (ligado por padrão): ao terminar um item, toca o próximo. Desligado, a lista para no fim de cada item.
  - **Auto First**: ao ir para o Output, sempre começa do primeiro item.
  - **Loop**: no fim da lista volta ao começo (é o mesmo ⟲ do bloco).
  - **Interlaced**: guardado; o renderizador ainda não usa.
  - **Add** (ou arrastar arquivos do Explorer para o painel), **Edit** (renomeia só o nome mostrado, o arquivo não muda), **Remove** (precisa sobrar pelo menos um item ativo), **Shuffle**, **Export** (salva `.m3u`), **▲ ▼** para reordenar.
  - Caixa de seleção em cada item: desmarcado = pulado. Item atual em verde com ▶. **Duplo clique** toca o item.
  - Coluna **Duração** (lida do arquivo com FFmpeg, em segundo plano) e, embaixo, **Tempo restante da lista** (a partir da posição atual, só itens ativos).
- **⏮ ⏭** dos monitores vão para o item anterior/próximo. **Restart** recomeça só o item atual, do início ou do Mark In
  (até 2026-12-16 voltava ao primeiro da lista; para isso há o Auto First e o duplo clique).
- O nome mostra o item atual: "List - video2.mp4" (bloco, cabeçalho dos monitores).

## Troca de item: Cut, Fade ou Stinger (2026-12-15)

No painel da List, botão **Transition** ao lado de Interlaced (verde quando não é Cut): abre uma janela pequena
(`ListTransitionDialog.*`). Vale para Next/Previous, duplo clique, API e Auto Next; salvo no projeto
(`itemTransition`, `itemFadeMs`, `itemStingerPath`, `itemStingerPointMs`).

- **Cut**: como sempre foi.
- **Fade** (50 a 5000 ms): a última imagem do item antigo fica guardada e se dissolve no novo, que já está andando
  (a List tem um player só, então o antigo fica parado durante o Fade). `ListFader.*`; o proxy da List só aponta para
  ele enquanto o Fade roda, então as layers que mostram a List acompanham.
- **Stinger**: vídeo e ponto de corte próprios da List (a janela do docs/36; começa com o de um botão de transição,
  se houver). Desenhado acima de todas as layers e overlays (`Stinger.*`). O próximo vídeo é aberto enquanto o
  Stinger corre e entra no ponto de corte. Com Auto Next o Stinger começa antes, para o corte cair no fim do item.
  Só com a List no ar (Output, overlay ou layer); no Preview a troca é Cut, porque o Stinger cobre a saída toda.
  O vídeo é lido do disco ao tocar e sai **sem som** (o do botão de transição tem som).
- A mesma mídia de novo (Loop de um item) não usa transição; Auto First ao entrar no ar também não.

`EngineListTransition.cpp`; teste `OBSMIX_SELFTEST_ONLY=listtransition` (lê cada quadro do Program): Fade de 1000 ms
sem quadro preto; corte do Stinger a 1235-1268 ms (pedido 1200); com Auto Next o vídeo de 5000 ms ficou 4870-4940 ms.
Os três vídeos de `listmotion` precisam ser diferentes entre si. Não testado no Linux.

## Como funciona

- `Engine.cpp`: a lista é um `std::vector<ListItem>` (caminho, nome, ativo, duração). Vídeo e áudio tocam no `ffmpeg_source` da entrada; o fim chega pelo sinal `media_ended` e avança (se Auto Next). Imagens usam um `image_source` próprio e um temporizador (`imageSeconds`, padrão 10 s); a fonte "só vídeo" troca de alvo (`AudioEngine::setVideoProxyTarget`).
- `MediaProbe.cpp`: lê a duração com avformat, numa thread separada; o resultado volta para a thread da interface (`listChanged`).
- `ListPanel.cpp`: o editor; `MainWindow` coloca ele num `QStackedWidget` junto com o mixer.
- M3U: lê `#EXTINF` (nome) e caminhos relativos ao arquivo; Export grava `#EXTM3U`/`#EXTINF`.

## Testado (2026-11-11, `--demo`: img0.jpg → Alarm01.wav → img14.jpg, 3 s por imagem, Loop)

- Botão direito na miniatura: itens 1–3 com o atual marcado, Edit Items, depois o menu normal.
- Edit Items abre a aba List: Auto Next e Loop ligados, durações 00:00:03 / 00:00:05 / 00:00:03, tempo restante 00:00:11.
- Desmarcar Alarm01.wav deixa o item cinza; duplo clique em img14.jpg pula para ele; tempo restante passa a 00:00:03.

Correção (2026-11-11): o Loop não reiniciava quando a lista voltava para o **mesmo arquivo** (lista com um vídeo/áudio só, ou um único item ativo) — o player da libobs só reabre quando o arquivo muda. Agora `listGoTo` chama `obs_source_media_restart` nesse caso. Testado com "List 2" do `--demo` (só Alarm02.wav, Loop) no ar: o tempo volta a 0 a cada ~3,7 s, sempre tocando.

## Player de vídeo (2026-11-11, vale para List e Video)

Mudanças na libobs (branch `obsmix`, `patches/obs-studio-obsmix.patch`):

- **Abre pausado no 1º quadro** (`ffmpeg_source` com `start_paused`): ao adicionar um vídeo ou trocar de item com a lista parada, nenhum quadro é tocado e nada sai no som. Antes o arquivo tocava ~0,5 s e só depois pausava (o "micro play").
- **Seek preciso**: depois de pular para o keyframe anterior, o player decodifica e descarta até o ponto pedido. Antes começava no keyframe (vários segundos antes).
- Um quadro mostrado pausado (seek, arquivo aberto pausado) aparece na tela mesmo que o vídeo nunca tenha tocado (`async_active`).

No obsMix:

- Enquanto a barra de progresso está segurada, o vídeo fica pausado (os seeks só mostram imagem, sem picotar o som) e volta a tocar ao soltar.
- **Auto Next desligado + Loop**: o item atual repete quando termina.
- Restart num vídeo pausado volta ao começo e continua pausado.
- Auto First não reinicia o item duas vezes.

Testado com os vídeos de teste do usuário (List com 01 e 02, caminho com "Ã"): abre pausado em 0:00 com a imagem visível; seek pausado para 30000 ms → 30030 ms, para 47300 ms → 47313 ms; no ar toca; com Auto Next desligado e Loop ligado, no fim volta a 0:00 no mesmo item (3 execuções iguais). O som ao arrastar a barra não foi medido, só a lógica.

## Áudio sem estalo no transporte (2026-11-11)

Medido gravando a saída Master num arquivo e analisando a forma de onda (Play/Pause, clique e arraste na barra, Restart), com 3 vídeos de teste. Antes: 8 estalos e "gaguejos" (o som ia, cortava ~120 ms, voltava). Depois: nenhum.

- **Relógio do mixer** = relógio do mix da libobs (`obs_get_audio_render_ts`, patch `obsmix`). Antes ele seguia o tempo das entradas, que pula em pause/seek/restart: os blocos de saída ficavam desalinhados ou repetidos. As saídas (Master, Headphones, barramentos) recebem silêncio contínuo quando nada toca, para os dispositivos não esvaziarem.
- **Fades curtos por entrada** (8 ms): antes de pausar/buscar/reiniciar o som desce, a ação acontece ~25 ms depois (`Engine::withAudioFaded`), e o som volta com fade.
- **Espera estabilizar**: depois de seek, restart, play ou troca de item, a libobs ainda pula um bloco ou insere silêncio; a entrada só volta (com fade) depois de ~150 ms de áudio contínuo, contados a partir do salto de verdade. Também ganha fade todo retorno do som depois de silêncio digital (a libobs tapa buracos com zeros).
- **Barra de progresso**: um clique só abaixa o som e busca, sem pausar (o som volta ~0,3 s depois); arrastar pausa até soltar.

## Mark In / Mark Out (vídeo)

Como no programa de referência (guia p. 49): posicione a barra, **botão direito nela → Mark In / Mark Out** (e Limpar). Quadrado verde = In, vermelho = Out, faixa entre eles destacada.
- Toca de In até Out e **para em Out**; Play de novo recomeça em In; com **Loop** volta para In (com fade).
- Restart vai para In; o tempo restante conta até Out.
- Testado: marcas 10 s–14 s no vídeo 01: parou em 14,05 s; Play recomeçou em 10 s; com Loop voltou de 14 s para 10 s seguidamente; sem estalos.
- Também na **List**, por item: cada item guarda suas marcas. O item começa em In (o player abre/reinicia direto nesse ponto: `start_ms`, patch `obsmix`) e Out vale como o fim do item: com Auto Next vai para o próximo; sem Auto Next e com Loop volta para In; senão para. O tempo restante da lista desconta as marcas.
- Testado na List (vídeos 01 e 02, In 10 s / Out 14 s no item 1): começou em 10,0 s, em 14,0 s passou para o item 2; com Auto Next desligado e Loop, ficou 10,3 s → 13,8 s → 10,3 s seguidamente (2 execuções). Menu no botão direito da barra do Preview e do Output.
- Ainda não fica salvo entre sessões nem no M3U exportado.

Não testado na tela: Add/Edit/Remove/Shuffle/Export/▲▼ e arrastar arquivos para o painel (conferidos só pelo código).

## Fim sem Loop: fica pausado no último quadro (2026-11-12)

Bug relatado: "quando acaba o último vídeo e o Loop está desativado, deveria apenas pausar... mas ele remove o vídeo e
o input fica transparente".

- **Causa**: o player do OBS (`ffmpeg_source`) limpa a imagem quando o arquivo termina (`clear_on_media_end`, ligado
  por padrão). Desligar essa opção não serve: sem ela o player não pré-carrega o primeiro quadro e cada troca de item
  da List piscaria.
- **Correção (só no app)**: `Engine::stopPoint()` — quando nada mais vai tocar depois (último item da List sem Loop,
  ou um Video sem Loop), o obsMix pausa `EndGuardMs` (150 ms) antes do fim real, pelo mesmo caminho do Mark Out
  (`checkMarks`, com o fade do áudio). O player nunca chega ao fim e a imagem fica. Perde-se no máximo ~0,2 s do final.
- **Play depois disso** recomeça do início (ou do Mark In) com `restart`, não com seek: perto do fim o player já leu o
  arquivo até o fim, e seek + play terminava de novo na hora (achado no teste: estado "ended" com 33 ms).
- Vale também para uma entrada **Video** sem Loop (antes também ficava transparente no fim).
- **`--selftest`**: "fim da List sem Loop: pausa no último quadro", "fim do Video sem Loop: pausa no último quadro"
  (estado pausado, a 133 ms do fim, imagem com alfa 255 lida nos pixels) e "Play depois do fim recomeça".
- Não testado na tela (só pelo selftest, que lê a imagem da entrada).

## Fotos na List: tempo configurável e as mesmas regras do vídeo (2026-11-12)

Pedido: "quando identificar que é foto, passar por 10 s e pular para o próximo... a não ser que o Auto Next e o Loop
estejam desativados... depende dessas funcionalidades... bom ter onde configurar esse tempo, por padrão 10 s".

- **Image duration** no painel List (linha própria, embaixo de Auto Next / Auto First / Loop / Interlaced): 1 a 3600 s,
  padrão 10 s, por List, salvo no projeto (`imageSeconds`, `Engine::setListImageSeconds`). Mudar com uma foto no ar
  conta o tempo novo a partir dali; a coluna de duração e o tempo restante da lista acompanham.
- Ao fim do tempo, a foto **termina como um vídeo** e vale a regra da List (`listItemEnded`): com Auto Next vai ao
  próximo (com Loop, do último volta ao primeiro; sem Loop, no último para); sem Auto Next, com Loop fica na mesma foto;
  sem Auto Next e sem Loop fica nela e a List para (o Play volta a valer). Antes, sem Auto Next, a foto ficava sem
  "terminar".
- `--selftest`: "List: foto fica o tempo e vai ao próximo" (1 s, no Output) e "List: foto sem Auto Next nem Loop fica e
  para" (num overlay). Na tela (`--demo`): o campo aparece; 3 → 7 s mudou a duração das duas fotos e o tempo restante.

## Tempo da lista inteira embaixo do Preview / Output (2026-11-12)

Pedido: "no programa de referência, o tempo embaixo do Program se comporta diferente quando está com Auto Next: ele conta a playlist
toda... não precisa ter lá embaixo 'tempo restante da playlist', liberando mais espaço".

- Com **Auto Next ligado**, o tempo embaixo do Preview e do Output de uma List mostra a **lista inteira** (itens
  ativos): decorrido / total / restante (`Engine::listTimes`, que substituiu `listRemainingMs`). Sem Auto Next mostra o
  item, como antes. A barra de posição continua sendo a do item (o clique busca dentro dele).
- Saiu a linha "Tempo restante da lista" do painel List.
- `--selftest` "List: tempo da lista inteira" (foto de 1 s + vídeo de 53,3 s: total 54 319 ms, decorrido depois da
  foto). Na tela (`--demo`, List com foto 3 s + áudio 5 s + foto 3 s, Play no Preview): "00:00:05 / 00:00:11 /
  -00:00:06" no segundo item.
- Observação: nesse teste o contador mostrou 10 quadros perdidos no render depois de trazer a janela do obsMix de trás
  do programa de referência (minimizado para o teste); o mesmo número já tinha aparecido em outros momentos sem relação com a mudança —
  causa ainda não achada (ver docs/09).
- No programa de referência, a List "ANIMAIS" no Preview mostrou o tempo do item (00:00:06 / 00:00:52 / 00:00:46); não
  conferi lá o caso com Auto Next ligado (seria preciso mexer na configuração da List do usuário).

### Aviso de fim (tempo restante vermelho)

- O tempo restante embaixo do Preview/Output é amarelo. Sem **Loop** na entrada (fim de verdade: o fim de um vídeo, ou
  da List inteira com Auto Next), nos **últimos 10 s** ele fica **vermelho** e **pisca** enquanto toca (400 ms aceso,
  400 ms apagado); parado, fica vermelho fixo. Com Loop continua amarelo. (`timeText` em `MainWindow.cpp`; o refresh
  da interface já roda a cada 200 ms.)
- Na tela (`--demo`, Ring05.wav de 12 s sem Loop, Play no Preview): amarelo até -00:00:11, vermelho piscando de
  -00:00:08 a -00:00:05, vermelho fixo em -00:00:00 no fim; ligando o Loop, amarelo em -00:00:06. Não testado com uma
  List com Auto Next chegando ao fim (mesmo caminho de código, `ending = !in->looping`).

### Bug: a List disparava sozinha com Mark Out curto (corrigido em 2026-11-15)

- **Sintoma** (relatado pelo usuário, marcando Out em vários itens): a List passava por todos os itens seguintes em
  ~190 ms cada, até o fim.
- **Causa**, achada com o log novo `[obsMix List] ... ended (motivo) at T of D ms`:
  - Ao trocar de item, o `listIndex` muda na hora, mas por alguns instantes o player ainda informa o **tempo, a
    duração e o "fim" do arquivo anterior**. Exemplo do log: "item 7 ended (Mark Out) at 1201 of 70537 ms", sendo
    70537 a duração do item 6.
  - (1) O `checkMarks` comparava o Out do item novo com o tempo antigo: com Outs curtos, o item "terminava" na hora.
  - (2) Isso disparava duas vezes seguidas (15 ms) antes de a troca chegar ao player.
  - (3) O `media_ended` do arquivo substituído era lido como o fim do item novo ("item 9 ended (media ended) at 21 of
    65115 ms", a duração do item 8), e virava a cascata até o fim da lista.
- **Correção** (`Engine::listItemReady`):
  - A List guarda qual item o player recebeu (`listLoadedIndex`, -1 enquanto a troca está a caminho) e quando
    (`listLoadedAtMs`).
  - Mark Out e "fim de mídia" só contam depois de 300 ms e com a duração informada batendo com a do item
    (`durationMs`, ±1 s).
  - Um fim ignorado é registrado ("end of the previous file ignored").
- **Testado**:
  - `--selftest` "List: Mark Out curto não dispara a lista": item 1 Out 1,5 s, item 2 Out 0,8 s; 3 s depois está no
    item 3 tocando (68 verificações, todas PASS).
  - Na lista real do usuário (39 vídeos de ~1 min, Outs de 0,7–5 s), ele repetiu o que fazia e não disparou mais.
  - O log mostrou um "fim do arquivo anterior" sendo ignorado no momento em que antes começava a cascata.
- **Observação para medir**: nos testes, com saídas NDI e OMT ligadas, apareceram ~350 quadros atrasados (~2%).

## Itens no menu do botão direito com rolagem (2026-11-16)

- Antes, o botão direito numa List com muitos itens enchia a tela (um item por linha do menu). No Photos, acima de 30
  fotos elas iam para um submenu.
- Agora os itens da List e as fotos do Photos ficam numa **caixa com rolagem dentro do menu**:
  - no máximo 12 linhas visíveis;
  - o item atual destacado e centralizado;
  - itens desligados aparecem apagados e não respondem;
  - um clique pula para o item (a List continua tocando se estava tocando ou no ar);
  - o resto do menu (Edit Items, Input Settings...) fica sempre visível embaixo.
- Testado na tela com uma List de 22 fotos (solta do Explorer): 12 linhas visíveis com barra de rolagem; o clique no
  item 10 pulou para ele, e ao reabrir o menu a lista já veio rolada com ele no meio.
- Não testado na tela: o menu de uma entrada Photos (usa o mesmo código).

## Troca de vídeo sem tela preta e com o som na hora (2026-11-18)

Reclamação do usuário: "quando troca de vídeo entre um e outro dá uma tela preta"; o som demora a
entrar (a locução começa cortada). Era a proteção contra estalos: o canal ficava mudo 150 ms
depois de cada troca, mais o fade.

**Causa:**
- A List tem um player só. Na troca, ele fechava o arquivo, abria o próximo e só mostrava algo
  quando o primeiro quadro era decodificado. Entre um e outro, a imagem ficava preta.
- O som do arquivo novo chegava com uma linha de tempo diferente da do antigo. Se a diferença
  ficava abaixo de 2 s, a libobs encaixava o áudio no lugar errado (atrasado, ou cortando um
  pedaço), e daí vinham os estalos. A espera de 150 ms escondia isso.

**Como ficou** (patch 0008 do OBS, `EngineList.cpp`, `AudioEngine::releaseInputAt`):
- **Próximo arquivo aberto antes:** o player abre o próximo item da List, na ordem do Auto Next /
  Loop, parado no primeiro quadro e mudo (`next_file`, `next_start_ms`; `setNextListFile`).
  Imagens não: o StillImage já decodifica a próxima antes.
- **Troca sem buraco:** quando a List vai para esse item, o player passa para o arquivo já aberto
  e não limpa a imagem. O último quadro fica até o primeiro do novo. Um item que termina também
  segura o último quadro (`clear_on_media_end` desligado).
- **Instante combinado:** o obsMix escolhe o instante em que o novo começa (agora + 45 ms;
  `next_play_at`). O player aplica a troca no próximo quadro de vídeo e marca som e imagem do
  arquivo novo a partir desse instante, pelo relógio (`media_playback_play_at`).
- **O mixer abre no ponto certo:** o som antigo esmaece em 25 ms. O canal fica mudo até o instante
  combinado + 45 ms (a libobs junta o resto do som antigo ao novo com um trecho de silêncio) e
  abre com o fade de 8 ms. Nada do arquivo antigo toca depois da troca.

**Medido** (selftest novo "List troca de vídeo sem tela preta, som na hora, sem estalos":
vídeos do usuário, Next duas vezes no ar, imagem a cada 16 ms e Master gravado):

| | Antes | Agora |
|---|---|---|
| quadros pretos na troca | 8–11 por teste (~150 ms) | 0 (em 13 rodadas; uma rodada isolada teve 59, não repetiu) |
| silêncio na troca | 270–520 ms | 100–140 ms |
| estalos | às vezes | 0 |

**Não testado:**
- a List do usuário no projeto real, ao vivo;
- troca automática no fim de um item (Auto Next): o caminho é o mesmo, mas o teste usa Next;
- itens com Mark In, e velocidade diferente de 100 % (o próximo é reaberto na velocidade nova).

## Som ao ir ao ar (Video e List) e buffer de áudio da libobs (2026-11-19)

Reclamação: ao cortar um vídeo ou uma List para o ar, o som começa mudo e só depois entra.

**Medido** (selftest novo "Video/List vai ao ar com o som na hora": vídeo parado no primeiro
quadro, Cut, tempo até o som aparecer no Master, no relógio do mixer):

| | Antes | Agora |
|---|---|---|
| ir ao ar (Video e List) | 182–204 ms | **42–86 ms**, sem estalos (14 rodadas) |
| troca de item na List | 100–140 ms | 98–130 ms, sem estalos (8 rodadas) |

- **Ir ao ar:** a espera de estabilização ao dar Play depois de uma pausa caiu de 150 ms
  (`SeekSettleMs`, que continua para seek e restart) para 30 ms (`UnpauseSettleMs`). Sem
  estalos nas medições.
- **Tentado e retirado:** dar Play "num instante combinado" (`play_at` no player, linha de tempo
  pelo relógio). Começava em ~40 ms, mas misturava as linhas de tempo da libobs: depois de um seek
  ou restart no mesmo vídeo, a libobs via o áudio "atrasado" e aumentava o buffer de áudio até
  ~960 ms (medido no selftest: 960 ms em 7 rodadas seguidas). Não entra.
- **Troca da List com instante combinado:** só quando o buffer de áudio da libobs está pequeno
  (< 80 ms; `Engine::timedStartsOk`). Com buffer grande, o player troca para o arquivo já aberto
  (sem tela preta) com a linha de tempo normal, e o som volta com a estabilização antiga.
- **Abertura do canal:** testada na amostra exata, mas deu estalos ocasionais na junção. Ficou
  por bloco, como já estava medido.

**Buffer de áudio da libobs** (`AudioEngine::bufferingNs`):
- Quando uma fonte entrega áudio com tempos errados, a libobs aumenta o buffer, e ele não volta a
  diminuir até reiniciar. Todo o som passa a sair atrasado em relação à imagem (monitor e fone).
- Nos logs do usuário (17/11) chegou a 853–960 ms, por causa do input "CAMERA 1" (NDI): o áudio
  pulava 115 ms a cada pacote, e cada pulo aumentava o buffer. **Pendente**, é o próximo passo:
  corrigir os tempos de áudio da entrada NDI.

**Ainda aberto:**
- 3 vezes em ~45 rodadas, o teste da List viu de 40 a 59 quadros pretos com o vídeo já tocando
  (não na troca). Não reproduzido de propósito; causa não achada.
- "seek exato" falha às vezes ("got 0"), desde 12/11. É antigo, não destas mudanças.

## Começo do som perdido ao tocar do início (vídeo mal intercalado) (2026-11-19)

Reclamação: "tocar o vídeo do início... o áudio entra com delay; se o vídeo estiver no
meio parece ok".

**Causa** (achada com log temporário no player):
- O som não chegava atrasado. O começo **sumia**: o que se ouvia aos 1,26 s já era o trecho de
  1,28 s do arquivo, em sincronia com a imagem.
- No seek com o vídeo pausado (abrir, Restart pausado, Mark In), o player (`seek_to` em
  `shared/media-playback/media.c`, código original do OBS) faz assim:
  1. lê pacotes até decodificar o primeiro quadro;
  2. **só depois** limpa o decodificador de áudio.

  O áudio lido no passo 1, que já era da posição nova, ia fora.
- O vídeo é mal intercalado: os primeiros 23 s de áudio estão todos antes do primeiro pacote
  de vídeo. Por isso o passo 1 lia 1,25 s de áudio, e esse 1,25 s se perdia. Num arquivo normal a
  perda é pequena.
- Do meio dava certo porque Play depois de uma pausa não faz seek.

**Correção:** patch 0009 do OBS, que limpa o áudio antes de preparar o quadro.

**Medido com esse vídeo** (tempo até o som no Master):

| | Antes | Agora |
|---|---|---|
| recém-aberto, Cut | 1346 ms | 52 ms |
| tocado, pausado no meio, Restart, Cut | 1262 ms | 46–66 ms |
| terminado, Cut ou Play | 192–214 ms | 214 ms (igual) |
| tocando, Restart | 256 ms | 256 ms (igual) |

- Os dois últimos casos são a espera de estabilização de 150 ms (`SeekSettleMs`) depois de
  restart ou seek tocando, posta contra estalos. Não foi mexida.
- Selftest: verificação nova "Video pausado e voltado ao inicio vai ao ar com o som na hora".
  - Com esse vídeo como vídeo 2: 96 PASS.
  - Com os vídeos de sempre: tudo PASS, menos o "seek exato" antigo e intermitente.
  - Numa rodada falharam "velocidade" e "video call"; passaram na seguinte.

## Som do vídeo anterior por cima do novo ao trocar na List (2026-11-19)

Reclamação: ao trocar o vídeo na playlist, um pouco do áudio do vídeo anterior toca por cima do novo.

**Causa:**
- No projeto do usuário, o buffer de áudio da libobs chega a ~0,9 s por causa da CAMERA 1 (NDI).
  Todo o som que o mixer recebe é de 0,9 s atrás.
- O mixer segurava o input pelo **relógio**: calava no clique e soltava ~0,65 s depois.
- Com o buffer grande, ele calava um trecho do vídeo antigo que ainda não tinha tocado e soltava
  antes de o resto do antigo, ainda no buffer, acabar.

Medido com o buffer fixo em 900 ms (A tocando, Next para B; posição na trilha conferida por
correlação):

| | O que tocou |
|---|---|
| Antes | A, ~0,45 s mudo, **A de novo ~0,4 s**, só então B |
| Agora | A até o ponto da troca, ~0,16 s mudo, B do começo |

**Correção** (`AudioEngine::holdInput`):
- O som volta **pela marca de tempo do áudio**: não antes do áudio carimbado `settleMs` depois da
  liberação. A espera de estabilização também passou a contar a partir desse carimbo.
- Na troca da List para **outro arquivo**, a parada também vai pela marca de tempo (`byStamp`): o
  antigo toca até a troca.
- Seek, arrastar, restart e "mesmo arquivo de novo" (Loop) continuam calando **na hora**.
  - Motivo: num seek a libobs descarta o áudio do input que estava no buffer.
  - Calando pela marca de tempo, esse corte vira estalo (medido: 2 estalos no teste de transporte
    com buffer de 900 ms).
- A espera por um salto nos tempos do áudio caiu de 0,5 s para 0,2 s: o áudio antigo já é calado
  pela marca de tempo.

**Testado:**

| Buffer | Selftest completo | Troca da List |
|---|---|---|
| normal | 100 PASS | 98–122 ms mudo |
| fixo em 900 ms (`obs_reset_audio2` com buffer fixo, só no teste) | 100 PASS | sem estalos |

- O buffer fixo serviu só para medir e não ficou no código.
- **Não testado:** no projeto do usuário, ao vivo.
- O buffer grande ainda atrasa todo o som em relação à imagem: isso só se resolve na origem (NDI,
  próximo passo).

## Estalo quando falta um bloco de áudio de uma entrada (2026-11-27, Linux)

"audio sem estalos" do selftest falhava em ~1 de cada 7 rodadas no Linux. Medido gravando o áudio do teste
(rodadas repetidas até pegar): **um bloco inteiro (1024 amostras, 21 ms) da entrada não chega** — 0,2–1,5 s depois
de play / restart / seek, nunca no meio de uma reprodução contínua — e o mixer ia do último valor (até ±0,48) a 0 numa
amostra. Esse degrau era o estalo; a volta já tinha fade.
- Três caminhos levavam ao degrau, todos tratados em `AudioEngine::render` com a mesma queda (`fallToSilence`): do
  último valor da entrada (depois do modo de canal e do ganho) até 0 em 1 ms (`TailSamples` = 48), no mesmo
  roteamento (mixes, retorno da Video Call, fones sem a entrada):
  1. nenhuma entrada com áudio no bloco (só o vídeo tocava): o atalho de "silêncio" agora deixa passar pela mistura
     quando alguém estava soando — **era este o caso medido**;
  2. a entrada sem áudio no bloco (pausa, fim) enquanto outras têm;
  3. o carimbo de tempo da entrada salta (o bloco vem, mas deslocado) ou a libobs preenche o bloco com zeros.
- Na thread de áudio: só números por entrada (`lastL/lastR/lastGain/tail`), sem alocar nem logar.
- Medido: 30 rodadas seguidas, 30 PASS; o bloco faltou 10 vezes e em todas o maior degrau ficou entre 0,005 e
  0,035 (antes 0,15–0,48).
- **Falta:** a causa do bloco que não chega (tempo do áudio do player na libobs logo depois de retomar, no Linux):
  ainda é um silêncio de 21 ms, sem estalo. No Windows não foi visto.

## List vazia ou com todos os itens desligados (2026-11-30)

- **Antes**: a janela da List não deixava tirar todos os itens nem desmarcar todos ("A lista precisa de pelo menos
  um item ativo").
- **Agora pode**: a List continua no projeto, **preta**, esperando itens.
  - Desmarcados, os itens são mantidos; ao marcar um de novo, ele volta.
  - Ao abrir o projeto, uma List com tudo desligado continua assim (antes religava tudo sozinha).
- **Como**: `Engine::showNoListItem`, que a List vazia também usa:
  - fecha o arquivo e o próximo aberto antes;
  - **limpa o último quadro** (`obs_source_output_video(nullptr)`): antes a List vazia ficava com a última imagem
    do vídeo;
  - o título e a caption mostram só o nome do input.
- **Selftest**: todos desligados → preto, com os 2 itens mantidos; um ligado → imagem; lista esvaziada → preto; um
  vídeo adicionado → imagem.

## Filtro digitável (2026-12-03, pedido no show)

- **Menu do botão direito**: acima dos itens, um campo "Type to filter" que já recebe o teclado quando o menu
  abre. Mostra só os itens cujo nome tem o texto (sem diferenciar maiúsculas), e Enter vai ao primeiro item que
  sobrou. O clique continua igual.
- **Janela da List**: campo "Filter" ao lado de "Image duration". Só esconde linhas: a ordem, os números e o
  duplo clique continuam valendo para a lista inteira.
- Testado no app (`--demo`): digitar "alarm" no menu deixou só "2. Alarm01.wav", e Enter levou a List até ele;
  "img1" na janela deixou só img14.jpg.

## Imagem parada na troca (2026-12-03, show)

- **No show**: às vezes a imagem da List parava na troca de vídeo, até ~1 s. Um caso no log: item escolhido fora da
  ordem numa List em Preview e levado ao ar logo depois, com Wipe. Ele foi aberto na hora, porque só o próximo da
  lista fica aberto antes, e o Wipe passou sobre a imagem parada.
- **Medido aqui, sem a carga do show**, no selftest `OBSMIX_SELFTEST_ONLY=listfreeze` (`SelfTestListFreeze.cpp`).
  A imagem é lida a cada 10 ms, e o teste mede o tempo mais longo sem mudança:
  - o vídeo recomeça em Loop: 32–60 ms;
  - item fora da ordem direto ao ar: 51–167 ms com Cut, Fade, Wipe e Slide, com os vídeos 1080p do usuário
    (Dropbox) e com os de teste.
  - Abrir um desses vídeos e decodificar o 1º quadro (FFmpeg): ~160 ms em software, ~260 ms com a placa de
    vídeo (D3D11VA).
- **Não reproduzido**: o 1 s do show. Provável causa: a carga daquele momento (3 convidados decodificados, retornos
  NVENC, chroma, transmissão). O limite do teste é 250 ms. Fica para a próxima: abrir antes também o item
  escolhido no Preview, e a transição esperar o 1º quadro do vídeo novo.

## Itens do menu do botão direito como na janela List (2026-12-04)

- Pedido: o menu do botão direito de uma List (no bloco, no Preview ou no Program) mais parecido com a janela List,
  com a setinha no vídeo que está tocando.
- Os itens agora são desenhados como na janela List (`MainWindowInputs.cpp`, `addItems`):
  - o item que está tocando fica em verde, em negrito e com a seta de play;
  - os itens desligados ficam cinza e não podem ser clicados;
  - a duração aparece à direita (numa imagem, os segundos da imagem);
  - sem a numeração "1." de antes.
- O filtro digitável, a rolagem depois de 12 itens e o Enter que escolhe o primeiro item continuam iguais. Photos e
  as entradas do Title usam a mesma lista, sem coluna de tempo.
- Testado: menu aberto no Preview com a List do projeto do usuário (gancho temporário, já removido), foto da janela
  do menu. Não testado: clique real num item e o filtro digitado.

## Next, Previous e pulo no ar sem tela preta nem vídeo parado (2026-12-10)

Pedido: "se avança o vídeo fica ok; se volta, pisca uma tela preta rápida; às vezes o vídeo inicia pausado por
alguns milissegundos. Soltou, tem que rodar. Avançou, voltou, não pode ter tela preta."

**Como o programa de referência faz** (lido no programa dele):
- cada item da List tem o seu próprio player; o próximo da lista fica aberto antes;
- um item que não estava aberto (voltar, pular) é aberto **enquanto o atual continua na tela e tocando**; a imagem
  troca só quando o player novo tem o 1º quadro pronto (até ~600 ms), e o player antigo é fechado depois disso;
- o vídeo novo já começa tocando (o antigo é silenciado), nunca passa por uma imagem vazia.

**O que acontecia no obsMix** (medido no Program, quadro a quadro, `OBSMIX_SELFTEST_ONLY=listmotion`):
- Next (item aberto antes): sem preto, ~100 ms;
- Previous e pulo (item não aberto antes): **1 a 3 quadros pretos** a cada troca. O player do OBS limpava a imagem
  ao abrir o arquivo novo, e só depois decodificava o 1º quadro. O som ficava 200–270 ms em silêncio.

**Correção**, igual à da referência:
- `EngineList.cpp` (`openListItemFirst`): no ar ou tocando, um item que não está aberto é aberto primeiro como o
  "próximo arquivo" do player, enquanto o atual continua. Quando o 1º quadro dele fica pronto, o player avisa
  (`next_file_ready`) e a troca acontece pelo caminho do Next, já sem preto e com o som na hora. Se não ficar pronto
  em 600 ms (`ListOpenWaitMs`), troca assim mesmo e registra no log.
- Player do OBS (patch "media source: never an empty frame between List items"): o sinal `next_file_ready`, e um
  arquivo novo de uma List (sem "limpar no fim") não limpa mais a imagem ao começar: a última imagem fica até o 1º
  quadro novo substituí-la.
- libobs (patch "libobs: a media source's new timeline starts on the system clock", `obs_source_resync_async_media`):
  a cada troca de arquivo, a libobs mantinha o próprio relógio da imagem, e cada troca deixava a imagem **um quadro
  mais atrasada**, para sempre (medido: 100 → 350 ms depois de 12 trocas). E o som do arquivo novo, chegando perto
  de onde o anterior terminou, era colado nele e corrigido depois com um salto (estalo em ~1 de cada 4 testes). Agora
  a imagem e o som do arquivo novo entram na hora deles. O relógio da imagem só é acertado no 1º quadro do arquivo
  novo: acertado antes, os quadros do arquivo anterior ainda na fila o puxavam de volta e a imagem nova esperava ~1 s
  (visto em 2 de 22 rodadas, corrigido).

**Medido** (3 vídeos de teste de 40 s, cada um com uma cor; 12 trocas por rodada: Next, Previous e pulos):
- antes: 15 quadros pretos por rodada, silêncio de até 272 ms;
- depois, em 10 rodadas seguidas: **0 quadros pretos**, imagem nova em 45–200 ms depois do comando, no máximo
  2 quadros iguais seguidos depois dela (o vídeo já entra andando), silêncio de até 122 ms (o fade curto), 0 estalos.
  Exceção ainda aberta: na **primeira** troca depois de dar Play na List, às vezes 3 quadros iguais (100 ms) em vez
  de 2 (3 de ~30 rodadas; aparecia também antes do acerto do relógio).
- Selftest completo: 193 PASS, 0 FAIL (2 SKIP: pasta de formatos e porta MIDI).
- Não testado: com os vídeos do usuário no Dropbox e com a carga de um show (chamadas, NVENC, chroma).

## O som de tudo ficava ~1 s atrasado durante o show (2026-12-16)

Reclamação: no meio do evento, a voz dos convidados da Video Call saía fora da imagem; com Delay de -800 a -920 ficava
"quase bom", e só reiniciar resolvia. Não era a chamada: era o buffer de áudio da libobs, que atrasa **todo** o som,
só aumenta e só volta ao normal reiniciando.

**O que os logs mostram** (o mesmo em vários dias):
1. no meio de um item, sem troca nenhuma, o player engasga por um instante e o som chega tarde: a libobs soma
   85 a 250 ms de buffer (a causa está na seção seguinte);
2. com o buffer acima de 80 ms, a List deixa de trocar com instante combinado (`timedStartsOk`), e o arquivo novo
   entra no relógio do próprio player;
3. o primeiro bloco de som dele era posto na linha de tempo nova sem acerto (patch 0025): horas no passado. O buffer
   ia ao máximo, 960 ms ("audio is lagging (over by 11906420 ms)").

**Correção** (patch 0028):
- `obs_source_set_audio_late_limit`: o som do player de arquivos (Video, List, Stinger) pode atrasar até 64 ms. Além
  disso, o trecho atrasado é descartado **só dele**; o resto continua na hora. Microfones, rede e chamada não têm
  limite. Um Delay negativo é somado ao limite, porque ele precisa do buffer para funcionar;
- o primeiro bloco de uma linha de tempo nova que não está no relógio do sistema é posto como primeiro bloco.
- `MaxTimedBufferingNs` passou de 80 para 110 ms, para o limite de 64 ms não desligar a troca combinada.

**Medido** (`OBSMIX_SELFTEST_ONLY=audiobuffer`; o teste trava a thread do player por 250 ms):

| | antes | depois |
|---|---|---|
| depois do engasgo | 173 ms | 1–3 ms |
| depois de cada troca da List | 961–964 ms | 1–3 ms |
| trocas com um Delay de -300 ms em outra entrada | 960–962 ms | 300–302 ms |

**Atenção:** Delay negativo numa entrada atrasa o som de todas as outras nesse tanto. Para acertar a chamada, usar 0.
Não testado: um show inteiro, com convidados de verdade.
Selftest completo: 205 checagens, 0 FAIL. `listfreeze` repetido na versão nova e na anterior, 25 vezes cada: 1 falha em cada
uma, por 1–2 ms acima do limite. Numa rodada à parte da versão nova a imagem ficou 2,5 s parada, junto com uma parada do
app inteiro (interface 1,1 s, 111 quadros de render perdidos); na anterior, uma vez 1,9 s no Loop. Ver a seção seguinte;
a parada do app inteiro não se repetiu e não foi explicada.

**Todos os inputs** (patch 0031, 2026-12-17): o limite vale para toda fonte com som, não só o player de arquivos.
Microfone, placa, NDI, SRT, câmera IP e chamada podem atrasar até 85 ms (4 blocos da mistura); além disso, só o trecho
atrasado daquele input é descartado e o bloco seguinte entra na hora dele. Uma fonte com o horário sempre atrasado (o
relógio do aparelho ou da rede fora) por mais de 1 s passa a ser posta quando o som chega, com o atraso somado
(log: "its sound always comes late, now placed N ms later"), e nunca fica muda. Fontes que não fazem buffer de som
ficam de fora. Teste: `audiobuffer` com uma entrada ao vivo de mentira que engasga 400 ms e depois fica sempre 400 ms
atrasada (buffer 65 ms, som 100 % do tempo); no completo, o NDI de volta confere o som 100 % do tempo na mistura.
Selftest completo: 224 checagens, 0 FAIL (a volta Output → NDI falhou com 0 quadros em 2 de 8 rodadas, sempre na
primeira depois de compilar, também antes desta mudança).

## Por que o player engasgava, e a imagem parada até ~1 s (2026-12-16)

**Engasgo: a leitura do disco.** O player lia, decodificava e entregava numa thread só, com um quadro de reserva. O log
novo "MP: frame N ms late (reading ..., decoding ...)" diz qual etapa segurou a thread. Com um projeto real tocando:
- PC tranquilo (7 min): nenhum quadro atrasado. Todos os núcleos ocupados (90 s): nenhum;
- disco ocupado: leituras de 45 a 275 ms, som e imagem até 2,9 s para trás. Nas outras etapas, 0 a 6 ms.

Que o engasgo do show foi leitura é uma dedução: aquele log ainda não tinha o medidor.

O programa de referência usa três threads (leitura, imagem, som), com pacotes em fila e até 1 s de som decodificado.

**Correção** (patch 0029, `media-playback/file-ahead.c`): uma thread por arquivo mantém os próximos 10 MB na memória
(~4 s a 20 Mb/s), em blocos de 512 KB. O player só espera o disco no começo e num pulo. Usa até 24 MB por arquivo aberto;
arquivos com menos de 4 MB ficam como antes. Mesmo teste de disco ocupado, 220 s: nenhum quadro atrasado.

**Imagem parada ao dar Play.** Play menos de ~2 s depois de abrir ou pausar: os quadros saíam com horário adiantado em
relação ao relógio da fonte na libobs, que segurava a imagem até chegar lá ou até a fila encher (30 quadros, ~1 s). Vinha
daí também a primeira troca lenta de vez em quando depois do Play (~1 s).

**Correção** (patch 0030): o primeiro quadro de uma linha de tempo nova aparece na hora, e o Play depois de uma pausa
conta como linha de tempo nova. Uma imagem segura por mais de 200 ms vai para o log ("the next picture is held").

| Maior imagem parada | antes | depois |
|---|---|---|
| Play 1 s depois de abrir | 1031 ms | 57–71 ms |
| item fora da ordem direto ao ar | 149–252 ms (raras vezes ~2,5 s) | 69–80 ms |

Selftest completo: 207 checagens, 0 FAIL; 40 formatos, 0 FAIL (antes do patch 0030); `listmotion` 12 vezes e `listfreeze`
15 vezes, 0 FAIL.
Não testado: Linux, disco de rede, disco USB, um show inteiro.

## List que acompanha a pasta (Sync with Folder, 2026-12-17)

Pedido: uma List feita de uma pasta recebe sozinha os vídeos que chegam nela; escolhendo vídeos soltos, não.

- **Liga sozinha** quando a List nasce de uma pasta: pasta arrastada para o obsMix, ou **Add Folder...** em Add
  Input > List (uma pasta só, sem arquivos soltos; a janela avisa embaixo). Com **Add** (arquivos) ou duas pastas, a
  List fica fixa.
- **Desligar/ligar**: botão direito na List > **Sync with Folder** (só aparece nas Lists feitas de pasta).
- `EngineListSync.cpp`: a pasta é lida a cada 3 s numa thread própria (pasta de rede também; nada de disco na thread
  da interface). Um arquivo novo entra **no fim**, em ordem de nome, só quando está **inteiro**: tamanho e hora iguais
  entre duas leituras, nenhum programa com ele aberto para escrita (cópia em andamento) e a duração legível. Só
  acrescentar no fim não mexe no que está na tela; se o próximo item mudou, o player abre o novo próximo antes.
- Apagado da pasta: sai da List (o item na tela fica até deixar de ser o atual). Tirado da List à mão: não volta.
  Pasta fora de alcance (rede caiu): nada muda.
- Projeto: `"folder"`, `"sync"`, `"syncSeen"` (nomes já tomados). Ao abrir, o que chegou com o obsMix fechado entra.
- O Wipe Deck acompanha (os vídeos da List aparecem lá).
- Teste: `OBSMIX_SELFTEST_ONLY=listsync` (também no completo): com a List no ar, cópia entra no fim e o vídeo segue;
  arquivo sendo escrito só entra inteiro; tirado à mão não volta; apagado sai; Sync desligado não recebe; o Wipe Deck
  mostra o novo.

## Muitos vídeos no ar: quadro que não aparece e vídeo visto pequeno (2026-12-22)

Vindo do obsMix do TriCaster (GTX 1060), onde um Wipe Deck de 8 vídeos 1080p59,94 num projeto 29,97 levava o render
a 31–33 ms e os players a atrasar: cada quadro decodificado na placa era copiado para a memória e subia de novo.

- **Patch 0032** (media-playback): o quadro que chega menos de um quadro do projeto depois do último mostrado é
  descartado logo depois de decodificado, antes da cópia. Num projeto de 30, um vídeo 60p copia 1 de cada 2; num de 60,
  todos. Nunca o áudio, o primeiro depois de um seek nem os quadros do seek. `OBSMIX_DECODE_ALL=1` desliga.
- **Patch 0033 + `EngineDecodeSize.cpp`**: o obsMix calcula o maior tamanho em que cada vídeo (Video, List, layers,
  Assets) aparece no que pode estar no ar (Program, Preview, overlays, Outputs de input), com zoom e crop, e diz ao
  player (`obsmix_set_max_size`, a cada troca e a cada 0,5 s; para diminuir espera 2 s). Abaixo de 90 % do canvas o
  quadro é reduzido **na GPU** (`scale_cuda`) antes da cópia. Fora do ar, tamanho original. No TriCaster: render
  31 → 20 ms, atrasos ~495 → ~2 por minuto.
- **Windows**: o FFmpeg daqui não tem `scale_cuda` (e o `scale_d3d11` dele falha ao criar a textura de saída nesta
  placa), então a redução não acontece: o log diz uma vez "this FFmpeg has no scale_cuda" (patch 0034) e o vídeo é
  copiado inteiro, como antes. O patch 0032 vale. No Linux com NVIDIA as duas valem.
- Medido aqui (RTX 5070 notebook), 8 vídeos 1080p59,94 no Wipe no ar, 20 s: render 3,4–4,2 ms, 0 de 600 quadros
  perdidos, CPU 4–7 %, igual com e sem o 0032: esta máquina não precisa; o ganho é em máquina fraca.
- Selftest "videos vistos pequenos: cada um decodificado no tamanho da janela" (`OBSMIX_SELFTEST_ONLY=decodesize`):
  os 8 recebem o tamanho da janela (464x272) e tocam; imprime render, quadros perdidos e CPU.
- Para ter a redução no Windows: um redutor próprio em CUDA (kernel PTX carregado pelo driver, sem o CUDA Toolkit
  na máquina do usuário) ou um Video Processor do D3D11. Não feito.

## Painel da List: busca em cima, Starts with, Always on Top (2026-12-29)

- A busca fica no alto do painel; **Starts with** procura só nomes que começam com o que foi digitado (salvo).
- **Always on Top**: o painel solto numa janela que fica acima das outras.
- O painel acompanha a List posta no Preview; escolher outra List no seletor **não** mexe no Preview.
- Duplo clique (ou Enter) num item continua sendo o que leva ao item; um clique só seleciona (nada vai ao ar por
  engano).
