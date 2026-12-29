# Etapa 26 — Câmeras PTZ

Controle de câmeras PTZ (pan, tilt, zoom, foco) pelo obsMix, com posições salvas como entradas
(as "entradas virtuais" do programa de referência, guia p. 157–162). O usuário pediu "não precisa ser igual, só
intuitivo e funcionar" — o funcionamento segue o programa de referência, o visual é próprio.

A base OBS **não tem PTZ** (nem a libobs nem a interface; existe só o plugin de terceiros obs-ptz,
que é um painel da interface do OBS e não serve aqui). Tudo foi feito no app, sem mexer no OBS.

## Como usar

1. **Input Settings ⚙ > PTZ** de uma câmera (Camera, NDI, OMT, Stream/SRT).
2. **Protocol** e **Address** (IP da câmera). Numa entrada NDI o IP já vem preenchido (endereço do
   remetente NDI) com "VISCA over IP" escolhido, e a conexão é feita na hora. O **Status** diz se a
   câmera responde (verde = Connected; laranja = não responde: conferir IP/protocolo).
3. Mover:
   - setas (segurar = move, soltar = para), ● no meio = Home;
   - **arrastar a imagem** como um joystick (quanto mais longe, mais rápido) e **roda do mouse** = zoom;
   - Zoom + / −, Focus (Auto, ou + longe / − perto com Auto desligado);
   - velocidades: Pan/Tilt, Zoom, Focus e "To a saved position" (ida até uma posição salva).
4. **Create Input at this Position**: cria uma entrada nova (logo depois da câmera) com a posição
   atual e uma foto do enquadramento. Cada entrada salva aparece na lista com **Go** (leva a câmera
   lá sem mudar o Preview) e **Update** (guarda a posição atual nela).
5. Na operação: **pôr uma entrada de posição no Preview leva a câmera até lá**. Ela mostra a câmera
   ao vivo enquanto está no Preview / no ar; fora disso mostra a foto da posição (para o operador
   achar o enquadramento). Cortar direto para o Output (Quick Play, Cut da miniatura, API) também move.
6. **Tally light**: acende a luz da câmera (VISCA) enquanto ela está no ar por qualquer uma das
   suas entradas.
7. Botão direito numa câmera ou posição > **PTZ**: Create Input at this Position, Update de cada
   posição, e "PTZ Controls..." (abre a página PTZ).

Segurança ao vivo: **uma câmera no ar nunca se move por causa do Preview** — se outra posição da
mesma câmera for para o Preview enquanto ela está no Output, nada acontece (só ao cortar).

## Protocolos

| Protocolo | Porta | Câmeras |
|---|---|---|
| VISCA over IP (Sony) | UDP 52381 | Sony, PTZOptics, NewTek e a maioria das PTZ de rede |
| VISCA over UDP | UDP 1259 | VISCA puro por UDP (PTZOptics, iSmart...) |
| VISCA over TCP | TCP 5678 | PTZOptics e muitas PTZ chinesas |
| NDI | (a própria conexão NDI) | só em entrada NDI de câmera que oferece PTZ pelo NDI |

A câmera de teste (PTZ NDI 20x, 192.168.1.4) responde aos três VISCA; o programa de referência usa nela
"Sony VISCA over IP".

## Como funciona

- `Ptz.cpp/.hpp` — protocolo. `Ptz::Camera` vive na thread da interface e só enfileira; a rede
  (VISCA) roda numa **thread própria** ("obsmix-ptz", `QThread` do `PtzManager`) com `QUdpSocket` /
  `QTcpSocket`. Comandos de movimento: no máximo 1 a cada 40 ms por eixo (vence o mais novo); o
  **stop é mandado 2 vezes** (150 ms depois), porque UDP pode perder pacote e câmera que não recebe
  o stop continua girando. Consulta a cada 3 s (modo de foco) = verifica se a câmera continua lá.
  Posição salva = pan/tilt/zoom absolutos lidos da câmera (inquiries `81 09 06 12`, `81 09 04 47`,
  foco se manual) e enviados de volta com `81 01 06 02` + `81 01 04 47`. NDI não tem como ler a
  posição: usa um preset da câmera (10–99) por posição.
- NDI PTZ: os comandos são executados na **thread de recepção** da entrada NDI (`Ndi::runOnReceiver`),
  com o receptor dela; `recv_ptz_is_supported` diz se o remetente oferece PTZ.
- `PtzView.cpp` — fonte `obsmix_ptz_view` das entradas de posição (`InputType::Ptz`): desenha a
  câmera ao vivo ou a foto. A foto é tirada na GPU (texrender 640 px de largura no `video_tick`,
  para funcionar mesmo com a miniatura escondida), lida no quadro seguinte (stage surface, sem
  esperar a GPU) e codificada em JPEG numa thread. Fica nas configurações da fonte em base64
  (`ptz_snapshot`) e é decodificada numa thread ao abrir o projeto.
- `PtzManager.cpp` — liga câmeras às entradas (configuração em `obsmix_ptz` nas configurações da
  fonte: salva, clonada e reaberta junto com o projeto, sem código novo no projeto), cria/atualiza
  posições, segue Preview/Output (`stateChanged`) e o tally.
- `InputSettingsPtz.cpp` — a página: conexão numa linha no topo; imagem grande (arrastar = joystick)
  com as velocidades embaixo; painel de controles grandes à direita (setas de 64 px, Wide/Tele,
  Near/Far); faixa de cartões das posições salvas (foto, Go, Update) com o cartão verde "Save". As
  fotos dos cartões são imagens comuns (decodificadas numa thread): janelas nativas de vídeo ali
  estragavam a pintura da página. Cabe na janela padrão de Input Settings.
- API (`ApiFunctions.cpp`), com os nomes do programa de referência: `PTZMoveUp/Down/Left/Right/UpLeft/UpRight/
  DownLeft/DownRight` (Value = velocidade 0–1), `PTZMoveStop`, `PTZZoomIn/Out/Stop`,
  `PTZFocusNear/Far/Stop/Auto/Manual`, `PTZHome`, `PTZCreateVirtualInput`, `PTZUpdateVirtualInput`,
  `PTZMoveToVirtualInputPosition`. `AddInput` aceita `Value=NDI|nome da fonte`.

## Testado (2026-11-17)

- **Câmera real** (PTZ NDI 20x, via NDI + VISCA over IP), pelo app:
  - conectou sozinha ao abrir a página (IP vindo do NDI);
  - seta direita segurada 0,7 s: pan 0x01EA → 0x02CB e parou ao soltar;
  - arrastar a imagem moveu a câmera; criar 2 posições (entradas 9 e 10) com foto;
  - clicar na entrada 9 (Preview): câmera voltou **exatamente** ao pan 0x02CB em ~1 s;
  - menu do botão direito com o submenu PTZ; página compacta na janela padrão.
  - Ao final a câmera foi devolvida à posição original (o programa de referência de referência continua com ela).
- `--selftest`: 7 verificações novas de PTZ com uma câmera VISCA falsa local (conecta, move e para
  com stop repetido, posição + foto salvas, Preview leva à posição, câmera no ar não se mexe pelo
  Preview, salvo no projeto, foto volta ao reabrir) — **todas PASS**.
  - O selftest inteiro teve 2 falhas fora do PTZ ("audio sem estalos" e "velocidade: troca sem
    piscar"), que **também falham no executável anterior** com os mesmos vídeos (os de um evento
    Jump; o áudio deles passa de 0 dB, pico 1,89, e os "estalos" caem nos mesmos instantes nas duas
    versões). Os vídeos de teste usados antes não estavam mais disponíveis.

**Não testado**: VISCA over TCP/UDP-1259 e NDI PTZ dentro do app (a câmera respondeu aos três VISCA
no teste de rede, mas no app só o Sony foi usado); tally VISCA na luz da câmera (não olhado);
foco manual na câmera real; entrada de Camera (USB/placa) com PTZ por rede; a API PTZ pela rede (a
porta 8088 estava ocupada por um obsMix antigo travado que não pôde ser fechado).

## Próximos

- Joystick / controle de Xbox (o programa de referência tem um modelo de atalhos) — junto com os atalhos de teclado.
- Mais protocolos se aparecer câmera que precise (Panasonic CGI, Sony CGI, ONVIF).
- "Virtual PTZ" do programa de referência (zoom/pan digital numa entrada qualquer) — o Position já faz parte disso.

## PTZ pelo mouse no Preview / PGM (2026-11-22)

"Se a câmera PTZ estiver conectada, pronta para ser controlada... controlar ela pelo Preview ou PGM também, movendo
com o mouse e dando zoom pela rolagem" — "só se for a PTZ devidamente conectada; outro input não precisa".
- `MonitorPtz` (nos dois monitores): só quando a entrada mostrada controla uma câmera PTZ **conectada**
  (`Camera::State::Connected`); qualquer outra entrada: nada (sem cursor, arrasto e rolagem não fazem nada).
- Arrastar com o botão esquerdo = joystick: a distância do ponto onde apertou dá a velocidade (25 % da imagem =
  máxima, zona morta pequena), para cima na tela = tilt para cima; soltar para. Começa só depois de 6 px (um clique
  continua clique; o duplo clique do Preview continua fazendo a transição). Rolagem = zoom in/out, para 250 ms depois
  da última volta. Cursor de mover sobre uma PTZ pronta. A câmera em movimento é a que para, mesmo se o monitor
  trocar de entrada no meio. Conta como "movida à mão" (deixa de estar numa posição salva).
- Selftest "PTZ: mouse no monitor move (arrastar) e dá zoom (rolagem); entrada sem PTZ não faz nada", com eventos de
  mouse de verdade num monitor de teste e a câmera VISCA falsa: pan para a direita, parada, zoom in e parada do zoom
  chegaram; nenhum comando pela entrada sem PTZ. Selftest completo 111/111.
- Não testado: com a PTZ de verdade  — não movi a câmera do usuário.

## PTZ Picture: ajustes de imagem da câmera (2026-11-22)

"Talvez criar outra aba de ajuste... ajustar a imagem da PTZ como exposição, cor, imagem, ruído... algo universal para
qualquer PTZ que aceite conexão por IP."
- Input Settings > **PTZ Picture** (ao lado de PTZ): comandos de câmera do padrão VISCA ("CAM_", Sony / PTZOptics /
  Lumens...): **Exposure** (modo Auto / Manual / Shutter priority / Iris priority / Bright; obturador, íris,
  ganho, brilho, compensação on/off + nível, Backlight, WDR), **Colour** (balanço de branco Auto / Indoor / Outdoor /
  One push (+ botão "set white now") / ATW / Manual com Red e Blue; saturação, matiz), **Picture** (nitidez, redução
  de ruído 0–5, espelhar, inverter). Cada um é lido da câmera ao abrir ("Read from camera" lê de novo); o que a câmera
  não conhece fica desativado. Os que dependem do modo aparecem só nele (íris em Manual / Iris priority...). Mudou →
  vai na hora (réguas: 80 ms depois de parar). Ficam na câmera, não no projeto.
- Conexão: a da página PTZ quando ela é VISCA; câmera por **NDI** → a página abre uma conexão VISCA própria para o IP
  do NDI (VISCA over IP 52381 por padrão; protocolo, IP e porta editáveis + Connect).
- `PtzPicture.cpp` (tabela: comando, pergunta, faixa, leitura da resposta), `InputSettingsPtzPicture.cpp` (página),
  `Ptz::Camera::command / inquire`, `PtzManager::makeCamera`.
- Testado: selftest "PTZ: ajustes de imagem (VISCA) montados e lidos certo, e chegam à câmera" (bytes de comando,
  pergunta e resposta; erro = não conhecido; o comando chega à câmera falsa). Com a PTZ de rede de verdade, **só
  leitura**: conectou por VISCA over IP 192.168.1.4:52381 pelo IP do NDI e mostrou Auto, compensação 7, WB Auto,
  saturação 4, matiz 7, redução de ruído 1; WDR e nitidez não responderam (desativados). **Não testado**: mudar
  ajustes numa câmera de verdade (não mexi na câmera do usuário).

### PTZ numa aba só + foco (2026-11-22)
"Deixe tudo em PTZ... lá em cima fica o IP... embaixo abas PTZ Control e PTZ Picture"; "preciso do preview da imagem
para ajustar"; "coloque os ajustes de foco mais completos".
- Input Settings > **PTZ**: conexão (protocolo, IP, porta, estado, Reconnect) em cima; embaixo as abas **PTZ Control**
  (o que era a página PTZ) e **PTZ Picture**. Posição salva (entrada virtual) só tem PTZ Control.
- PTZ Picture: imagem da câmera à esquerda (16:9, do tamanho que couber) e os ajustes à direita com rolagem, em quatro
  grupos: Exposure, Colour, **Focus** (modo Auto/Manual — pelo mesmo caminho do "Auto" da aba Control, que acompanha;
  "One push: focus now" (81 01 04 18 01) e posição do foco (48, 4 nibbles) em Manual; sensibilidade (58) e modo do AF
  (57) em Auto), Picture. Câmera por NDI: a aba usa o IP lá de cima (ou o do NDI) por VISCA over IP, porta editável.
- Corrigido: pergunta VISCA sem resposta marcava a câmera inteira como "não responde" (e o texto comprido alargava a
  janela). Agora só se a câmera não falou nada nos últimos 3 s — uma pergunta ignorada é só um ajuste que ela não tem.
  O texto de estado nunca alarga a janela.
- Testado: selftest (bytes de foco 4 nibbles e One push AF incluídos) 111 PASS + a List intermitente; com a PTZ de rede
  só leitura: tamanho da janela igual nas duas abas (medido), foco Auto lido, AF sensitivity/mode desativados (a
  câmera não responde). Não testado: mudar foco/ajustes na câmera de verdade.
- Prévia maior ("tem como deixar o preview um pouco maior?"): a janela de uma entrada com PTZ abre maior (até
  1400×920, dentro da tela) e a coluna de ajustes tem largura fixa (410); a imagem fica com o resto — cerca do dobro.

### Embaixo do Preview / PGM: só o que serve ao input (2026-11-22)
"Inputs que não são play (câmeras...) não aparecer os comandos embaixo do preview e pgm; no caso da PTZ poderia
aparecer criar posição, acessar o controle etc."
- `MainWindowMonitorBar.cpp`: a área embaixo de cada monitor é uma pilha da mesma altura (a imagem não muda de
  tamanho): **mídia** (vídeo, áudio, List, Photos) → tempo + transporte como antes; **PTZ** (câmera com PTZ
  configurado ou uma posição) → estado da conexão, **Save Position** (nova entrada de posição), **Update Position**
  (numa posição: grava onde a câmera está), ~~PTZ Control~~ (tirado depois); **o resto** (câmera sem
  PTZ, cor, título...) → vazio. Aviso de resultado por Toast.
- Testado no `--demo` com a PTZ de rede (VISCA, só leitura): Preview com a câmera mostra "PTZ Connected" + Save
  Position + PTZ Control; áudio mostra o transporte; cor fica vazia; Program vazio fica vazio. Não testado: clicar
  Save/Update Position e PTZ Control pela barra (usam as mesmas funções do menu PTZ do input).
- **Zoom analógico** na barra PTZ, ao lado do estado ("igual ao NDI Monitor"): clicar, segurar e puxar — esquerda
  Wide, direita Tele; pouco = devagar, muito = rápido (velocidade cresce mais que o puxão: controle fino perto do
  meio; 16 degraus, a câmera só recebe quando o degrau muda); soltar volta ao meio e para. Funciona também no PGM
  (é comando manual, como arrastar no monitor). Não testado numa câmera de verdade (não mexi na do usuário).
- Botão PTZ Control tirado da barra ("não precisa"): ficam estado, zoom analógico, Save Position e Update Position.
  Conferido no projeto do usuário: posição "PTZ 2" no Preview mostra a barra; vídeo no PGM mostra o transporte.

## Posições numa lista da câmera, painel PTZ Positions (2026-11-22)
"Deixa Save Position e ao lado Manage... abre as posições salvas da PTZ e opção de atualizar... ao invés de criar
inputs, acho que fica confuso"; "checkbox para o usuário decidir se quer ativar o movimento caso esteja no ar";
"a janela vai ser junto com áudio e playlist, uma aba a mais, podendo soltar e prender, porém ela poderá ser fechada,
abrindo de novo em Manage".
- **Posições não são mais inputs.** Cada câmera guarda a sua lista em `obsmix_ptz_positions` (nas configurações da
  fonte, salva com o projeto): `{moveOnAir, list: [{id, name, position, picture (JPEG base64)}]}`.
  `PtzManager`: `positions / savePosition / updatePosition / renamePosition / removePosition / goToPosition /
  currentPosition / findPosition / moveOnAir / setMoveOnAir`. A foto é tirada por uma `obsmix_ptz_view` privada
  (criada no primeiro uso: no construtor a libobs ainda não iniciou — derrubava o app) e vira JPEG numa thread.
- **No ar:** clicar numa posição com a câmera no Program só move se "Move even when on air" estiver marcado (por
  câmera, salvo no projeto); senão aviso no painel.
- **Painel PTZ Positions** (`PtzPositions.cpp`): terceira página do painel de List / Audio Mixer, aba "PTZ" na
  barra só enquanto aberto; alfinete solta/prende como os outros; o X (ou fechar a janela solta) fecha e tira a
  aba; **Manage** (embaixo do Preview/PGM) ou "Positions..." (menu PTZ do input) abre de novo, na câmera certa;
  lembra se estava solto (`ptz/open`, `ptz/floating` no registro). Escolha da câmera, Save Current Position, cartões
  (foto + nome; clique = ir; moldura azul = onde a câmera foi mandada por último), Update / Rename / Delete.
- Barra embaixo do monitor: estado, zoom analógico, **Save Position**, **Manage Positions**. Aba PTZ Control: uma fileira dos
  mesmos cartões + Save Position (o Input Settings é modal, por isso sem Manage ali). Menu PTZ do input: Save
  Position, Positions..., "Go to <posição>".
- **Projetos antigos:** entradas de posição (`InputType::Ptz`) viram posições da câmera ao abrir ("Câmera - PTZ 1"
  → "PTZ 1", com posição e foto) e a entrada sai. Sem a câmera no projeto, ficam como estão.
- API: `PTZSavePosition` (Input = câmera), `PTZUpdatePosition` / `PTZMoveToPosition` (Value = nome ou número 1…);
  os nomes do programa de referência `PTZCreateVirtualInput`, `PTZUpdateVirtualInput`, `PTZMoveToVirtualInputPosition` fazem o mesmo.
- Testado: selftest 11 de PTZ PASS (salvar na lista com foto; clicar leva a câmera; no ar sem permissão não move; com
  permissão move; salvo no projeto; projeto antigo convertido e entrada removida; foto é a da câmera). No projeto
  do usuário com a PTZ: Manage abre o painel como aba; Save Current Position criou "Position 1" com foto e moldura
  azul (só leitura, a câmera não se mexeu); X fecha e a aba some; Manage reabre; alfinete solta numa janela; X da
  janela solta fecha e lembra que estava solto. Não testado: clicar numa posição com a câmera de verdade (moveria a
  câmera), Update/Rename/Delete pelo painel, API das posições.
- **Crash ao clicar numa posição (corrigido):** ir para a posição avisa o painel, que recriava os cartões dentro do
  próprio clique, e o código ainda lia o nome do cartão já apagado. Agora o nome é lido antes, o redesenho vem depois
  do clique (fila) e, quando só a moldura azul muda, os cartões não são recriados. Selftest "clicar na posição" agora
  clica num cartão de verdade (duas vezes seguidas).

## PTZ conectado sozinho ao adicionar NDI ou RTSP (2026-11-24, Linux)

Ao criar uma entrada **NDI** ou **RTSP** pelo Add Input, o PTZ já fica conectado, sem ir à página PTZ
(`PtzManager::autoConnect`, chamado só pelo Add Input — não pela API, selftest nem ao abrir projeto):

- **NDI**: **VISCA primeiro**, no IP do remetente (como abaixo); só se nenhum VISCA responder, o PTZ do próprio NDI
  (espera até 8 s a conexão dizer se o remetente oferece, `Ndi::ptzSupported`). Antes era o contrário; mudou em
  2026-12-29 a pedido do usuário: o movimento pelo NDI PTZ não fica bem calibrado. Entradas NDI que já estavam com
  NDI PTZ continuam assim (Input Settings > PTZ troca);
- **RTSP**: VISCA no IP da câmera, nesta ordem: VISCA over IP (Sony, UDP 52381), TCP 5678, UDP 1259. Cada
  tentativa é uma câmera própria na thread de PTZ (`makeCamera`); a primeira que responde (ou 3 s sem
  resposta → próxima) fica gravada como se o operador tivesse escolhido;
- nada respondeu: PTZ continua desligado, como antes. Se o operador mexer na página PTZ enquanto isso, a busca
  não sobrescreve. O log diz o que conectou (`[obsMix PTZ] '...': ... connected by itself`).

A PTZ NDI de teste responde aos três VISCA (conferido por fora do app); fica Sony 52381.

## Web Controller (2026-12-29)

Na barra da PTZ embaixo do Preview/PGM, ao lado de Save Position e Manage Positions: **Web Controller** abre a página
web da própria câmera no navegador do sistema (`PtzManager::webPage`: `http://` + o endereço do VISCA; NDI PTZ: o IP do
remetente; câmera pela ponte, a porta da página na ponte, `10000 + nº x 100 + 80`, docs/49). Só aparece quando há um
endereço. O ZOOM encolhe (190 → 110) para os três botões caberem, e o estado é curto: **● PTZ On** (verde)
ou **● PTZ Off** (laranja sem resposta, cinza desligada), no lugar de "PTZ Connected".

Testado no Linux: com a PTZ NDI de verdade, adicionada pela página NDI, conectou sozinha por VISCA over IP no IP dela;
o botão apareceu e os três couberam; "PTZ On" em verde; o endereço da página responde (a câmera pede login). Não testado: clicar e abrir
o navegador; Windows.
