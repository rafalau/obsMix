# 25 — Video Call (convidados remotos)

Chamadas de vídeo com convidados remotos, feitas do zero. O plano completo está na memória do projeto
("Video Call plan"):
- página do convidado própria;
- servidor de sinalização + TURN no droplet do usuário;
- recepção nativa, sem navegador dentro do obsMix;
- controle total do convidado;
- sem ganho automático.

## Etapas

1. **Prova de conceito: receber 1 convidado nativamente e medir CPU e atraso** — feita (2026-11-15).
2. **Retorno para o convidado** (Output + áudio mix-minus) — feito (2026-11-15, ver abaixo).
3. **Controles remotos** (microfone, câmera, trocar câmera/microfone, qualidade, AGC/ruído/eco, tally, chat, travar,
   desligar) — feito (2026-11-15).
4. Vários convidados e o Call Manager.
5. **Servidor no droplet** — no ar desde 2026-11-15 em **https://call.example.com** (ver abaixo).

## Como funciona (etapa 1)

### Servidor (`server/`, Node.js, MIT `ws`)
- `npm install` e depois `node server.js`. Variáveis: `PORT` (padrão 8090) e `HOST`.
- Serve a página do convidado em `/call/<sala>` e o script/estilo dela em `/static/`.
- Repassa a sinalização. A mídia **não passa** pelo servidor.
- **Convidado**: usa WebSocket em `/ws`.
- **obsMix**: usa HTTP comum.
  - Recebe as mensagens da sala por Server-Sent Events em `GET /host/events?room=&key=`.
  - Envia por `POST /host/send`, uma requisição por vez, para manter a ordem da oferta e dos candidatos.
  - Motivo: a libdatachannel do OBS vem sem WebSocket, e o Qt das dependências não tem o módulo QtWebSockets.
    HTTP funciona igual atrás de HTTPS/nginx.
- **Sala**: o primeiro obsMix que a abre com uma chave é o dono dela. Outro obsMix com outra chave recebe 403.
- Até 16 convidados por sala. As salas ficam só na memória.

### Página do convidado (`server/public/guest.*`)
- O convidado digita o nome, entra, e a câmera e o microfone são pedidos. O vídeo é 1280x720 a 30 fps.
- Áudio: **autoGainControl desligado**, cancelamento de eco e supressão de ruído ligados.
- **O obsMix faz a oferta**, só com H.264 e Opus, e a página responde com as faixas dela, com no máximo 4 Mbps.
- A página responde como servidor DTLS (`a=setup:passive`). A mbedTLS do OBS só faz o papel de cliente: com a página
  ativa, o handshake falhava com "SSL - The requested feature is not available".
- **`?test=1`** (modo teste): não pede câmera nem microfone. Manda uma imagem com o relógio (`Date.now()`) codificado
  em 32 blocos no topo, mais um tom de 440 Hz, e entra sozinha. Serve para medir o atraso.
- Por enquanto, a interface está só em inglês.

### obsMix (`VideoCall.*`, `AddInputCall.cpp`)
- Entrada **Video Call** (`obsmix_call`, tipo `call` no projeto).
  - Configurações: `call_server`, `call_room` (10 caracteres, sem caracteres parecidos) e `call_key` (24).
  - No Add Input, a página "Video Call" pede nome e servidor. O servidor fica lembrado em `call/server`.
  - No botão direito: **Copy Guest Link**. O link também aparece em Input Settings.
- **Threads, por entrada**:
  - **Controle**: uma `QThread` com laço de eventos próprio. Faz toda a lógica: o servidor, convidados entrando e
    saindo, oferta/resposta/candidatos e pedidos de keyframe. As conexões só são criadas e fechadas aqui.
  - **libdatachannel**: as threads dela rodam o WebRTC. Os callbacks só enfileiram.
  - **Decodificação**: o FFmpeg decodifica H.264 (por software, com threads de fatia, sem atraso de quadro) e Opus,
    e entrega com `obs_source_output_video/_audio`.
  - A interface, a thread de vídeo e a de áudio da libobs não fazem nada disso.
- **Tempo**: o tempo do RTP vira o relógio do obsMix, ancorado na chegada do primeiro pacote. Ele é reancorado se os
  dois se afastarem mais de 300 ms.
- **Uma pessoa por entrada**: se entrar outra, ela espera e assume quando a primeira sair.
- **Queda**:
  - o convidado sai: a entrada fica preta e mostra "Waiting for a guest";
  - a conexão cai: nova oferta em 2 s;
  - o servidor cai: reconecta a cada 2 s, e ele é dado como caído depois de 45 s sem dados (há keep-alive a cada
    15 s);
  - nada disso afeta o resto do obsMix.
- **Erros da libdatachannel** vão para o log (`[obsMix Call] webrtc: ...`).

## Testado (etapa 1)
- **Na tela** (`--demo`, servidor local, Chrome headless em `?test=1`):
  - Add Input → Video Call → OK, e a entrada 8 mostra "Waiting for a guest";
  - Copy Guest Link copiou `http://localhost:8090/call/<sala>`;
  - o convidado entrou e o tile mostrou a imagem de teste ("obsMix call test 453");
  - CPU do obsMix: 8% (5–6% sem a chamada).
- **`--selftest`** (75 verificações, todas PASS na segunda rodada):
  - "video call: convidado chega (imagem e som), atraso medido": 269 quadros de vídeo e 448 de áudio em 8 s,
    **atraso de 74–102 ms** (relógio da imagem contra o relógio do PC, mediana de 10 leituras), 0 quadros perdidos;
  - "video call: convidado sai, entrada espera o próximo".
  - Essas verificações rodam só quando há Node.js, `server/node_modules` e Chrome ou Edge. O servidor sobe na porta
    8097 e o Chrome usa um perfil temporário próprio. Só a árvore de processos que o teste abriu é fechada.
  - Na primeira rodada, "seek exato" falhou uma vez: o vídeo ainda não tinha aberto aos 2 s. Isso não tem relação
    com a chamada (é a primeira verificação, antes de tudo), e a rodada seguinte passou. Fica anotado como
    intermitente.
- **Não testado**:
  - convidado de verdade, com câmera, celular ou outra rede (precisa do servidor com HTTPS, porque o navegador só
    libera a câmera em HTTPS ou localhost);
  - rede ruim / perda de pacotes (ainda não há NACK do lado do obsMix; com perda, ele pede keyframe);
  - decodificação por hardware (por enquanto é por software);
  - sincronia fina entre áudio e vídeo (cada um é ancorado na própria chegada; falta o RTCP SR).

## Servidor em produção e TURN (2026-11-15)

- **Projeto de deploy no WSL** (`~/Projetos/Backend/obsmix-call`, git próprio):
  - `docker-compose.yml` com dois serviços:
    - `call`: Node, em `127.0.0.1:3010`;
    - `turn`: coturn 4.6.3, com rede do host.
  - Scripts: `sync.sh` (copia `server/` deste repositório) e `deploy.sh` (rsync + `docker compose up`).
  - O README explica a parte que precisa de sudo (nginx e ufw).
- **No droplet**:
  - A pasta `~/obsmix-call` tem um `.env` com o `TURN_SECRET`, gerado lá e guardado só lá.
  - O nginx tem o site `call.example.com`, com o certificado de origem do Cloudflare (o mesmo dos outros
    subdomínios), buffering desligado e timeouts longos.
  - O Cloudflare fica com o proxy ligado para o HTTPS. O TURN é direto no IP (`<IP do servidor>:3478`), porque UDP não
    passa pelo proxy.
- **TURN com senha temporária** (padrão "REST API" do coturn):
  - O servidor gera, por sala, usuário `<expira>:<sala>` e senha `base64(HMAC-SHA1(segredo, usuário))`, válidos por
    12 h.
  - Elas vão para o obsMix (`hosting`) e para cada convidado (`welcome`). Sem link de uma sala aberta, ninguém usa o
    TURN.
  - O obsMix usa TURN só por UDP, que é o que a libjuice fala. O navegador também usa por TCP.
  - O coturn nunca repassa para endereços internos (127/8, 10/8, 172.16/12, 192.168/16, 100.64/10, 169.254/16), então
    os serviços do servidor ficam inalcançáveis por ele.
  - Limites: 8 sessões por usuário, 64 no total e 12 Mbps por sessão.
- **Página**: `?relay=1` obriga o convidado a passar pelo TURN (para testar o repasse).
- **Cuidados do deploy**:
  - O SSH do servidor tem `ufw limit`: muitas conexões seguidas fazem o servidor recusar o IP por alguns minutos.
    Por isso, o `deploy.sh` usa uma conexão só (ControlMaster).
  - O coturn 4.6 não aceita mais `--no-loopback-peers`; o loopback já é recusado por padrão.
- **Testado**:
  - O obsMix (Add Input → servidor `https://call.example.com`) conectou, recebeu os dois servidores ICE (STUN e
    TURN), e o convidado de teste entrou com imagem.
  - Os containers usam ~14 MB de memória cada, com CPU ~0%.
- **Não testado ainda**:
  - o repasse pelo TURN (precisa das portas 3478 e 49160–49200/UDP liberadas no ufw);
  - um convidado de verdade, com celular ou de outra rede.
- **Localmente no WSL**: o Windows não deixa o .NET e o Qt chegarem às portas repassadas do WSL, e bloqueia UDP para o
  WSL. Por isso, o TURN só pode ser testado no servidor.

## Retorno, controle do convidado e Call Manager (etapas 2 e 3, 2026-11-15)

### Como é no programa de referência (visto no programa de referência; guia p. 177–182)
- **Botão direito no Call**: Open Call Manager, Disconnect, Video Source, Audio Source, Return Video Bandwidth
  (To Guest) e Advanced Settings.
  - Return Video Bandwidth: Mobile 240p 300, Low 360p 500, Default 720p 1200, Medium 720p 800, High 720p 2000,
    High1080 1080p 4000 kbps.
  - Advanced Settings: Remote Guest Video Bandwidth e Allow only direct peer to peer connections.
- **Retorno**: Output 1–4 ou None. O áudio é Master, Headphones ou Bus A–G, sempre com **Auto Mix Minus** (o convidado
  nunca ouve a si mesmo).
- **Em que canal o áudio do convidado entra**: são os botões M/A/B... do mixer, como em qualquer entrada (já existiam).
- **"Sala verde"**: um barramento com **Enable** ligado funciona sem dispositivo de saída (Settings → Audio Outputs:
  Output Device "None"). Os convidados no mesmo barramento (sem o M), com esse barramento como retorno, se ouvem e
  não vão ao ar. No obsMix é igual: a coluna se chamava "On" e agora chama "Enable", com uma dica na
  página. Verificação no selftest: o convidado e um vídeo só no Bus A, retorno Bus A. O Master ficou em silêncio
  (-100 dB), o convidado ouviu o vídeo (-40 dB) e não ouviu a própria voz (-55 dB). O Bus A volta ao que era depois.

### Como ficou no obsMix
- **Menu do botão direito** (`MainWindowCall.cpp`): igual ao do programa de referência, com Copy Guest Link a mais. Desconectar avisa a
  página ("O estúdio encerrou a chamada") e derruba a conexão.
- **Call Manager** (`CallManager.*`), uma janela para as chamadas:
  - qual chamada; o estado; estatísticas de vídeo/áudio recebidos ("1280x720 220 kbps 30 fps", "48000 Hz 42 kbps");
  - **controle do convidado**:
    - microfone e câmera (os botões mostram o estado real que a página informa);
    - câmera e microfone entre os dispositivos do convidado;
    - tamanho (360p–1080p), fps e banda do vídeo (Auto ou 300–4000 kbps);
    - ganho automático (desligado por padrão), redução de ruído e cancelamento de eco;
    - **travar os controles do convidado**;
    - **a própria imagem do convidado** na página dele: botão "Own Picture On/Off" ao lado de Microphone e Camera,
      e o canto logo abaixo. Na página, é um botão redondo na barra (ícone de tela com uma telinha no canto), ao lado
      de microfone e câmera; tocar na telinha troca o canto. Os dois somem quando o operador trava os controles;
    - a página pede 16:9 ao celular (`aspectRatio` + `resizeMode: crop-and-scale`) e insiste se a câmera abrir em
      4:3 (celulares entregam 4:3, o formato do sensor). O obsMix registra no log o tamanho que chega
      ("guest picture WxH");
  - retorno: Output, áudio, qualidade e "só P2P";
  - chat.
  - Tudo vira configuração da entrada: vale na hora, fica salvo no projeto e é reenviado quando o convidado
    reconecta.
- **Vídeo de retorno** (`CallReturn.*`, `EngineCall.cpp`):
  - um encoder do próprio OBS por Output e qualidade, compartilhado por todos os convidados:
    - NVENC na placa, com a escala também na placa (`gpu_scale_type`); x264 se não houver NVENC;
    - baseline, sem B-frames, keyframe a cada 1 s, SPS/PPS em cada keyframe (`repeat_headers`);
  - os pacotes vão a uma "output" de pacotes codificados, que só os entrega à libdatachannel;
  - o Output escolhido fica renderizado enquanto alguém assiste (`OutputRuntime::callUsers`), mesmo sem NDI/SRT;
  - existe só enquanto há convidado conectado; quando o Output muda de fonte ou de formato, o encoder sai antes do
    vídeo dele.
- **Áudio de retorno** (`AudioTap.hpp`, `AudioEngine::addTap/renderTaps`):
  - no render do mixer, cada torneira guarda o que a entrada do convidado somou e entrega a mix escolhida **menos**
    isso, com os mesmos ganhos que a mix recebeu: fader do barramento, envio ao Master, fader do Master e FTB;
  - Headphones segue o fone do operador (solo para talkback; Mute in Headphones);
  - o buffer circular é feito antes (sem alocação nem trava na thread de áudio);
  - a thread de retorno da chamada lê a cada 10 ms, codifica Opus (libopus, 96 kbps, 20 ms) e envia;
  - exige o mixer em 48 kHz (é o padrão; em 44,1 kHz o retorno fica sem áudio e avisa no log).
- **WebRTC** (`VideoCall*.cpp`):
  - a oferta tem 4 mídias (vídeo/áudio do convidado com mids `video`/`audio`; retorno `rvideo`/`raudio`) e um data
    channel `control`;
  - o retorno usa os packetizers da libdatachannel com SR e NACK.
  - O arquivo foi dividido em `VideoCall.cpp` (controle e API), `VideoCallMedia.cpp` (decodificação e retorno) e
    `VideoCallInternal.hpp`.
- **Página do convidado**:
  - o PGM grande com som, a própria câmera pequena e espelhada;
  - botões de microfone, câmera, dispositivos e chat, e sair; os controles somem quando o operador trava;
  - borda vermelha no ar e verde no preview (tally);
  - português ou inglês, conforme o navegador;
  - as trocas de dispositivo, tamanho e processamento trocam a faixa na chamada, sem reconectar.
- **Tally**: vai sozinho, como no NDI/OMT (`Engine::updateTally`).
- **Log**: a sala aberta registra o link do convidado (para suporte).

### Testado
- **`--selftest`** (77 verificações; todas PASS na rodada final):
  - "retorno (Output 1 720p e áudio sem a própria voz) e tally":
    - a página de teste recebeu 1280x720 e o áudio de retorno;
    - um vídeo com som tocava no Master e chegou ao convidado (-39 dB);
    - o tom de 440 Hz do convidado estava no Master (-2 dB) e não no retorno (-56 dB, abaixo da música);
    - a borda de tally ficou "program";
  - "operador desliga o microfone do convidado": a página informou o microfone desligado e a câmera ligada;
  - o atraso é medido antes de ligar o retorno, e o retorno é ligado com a chamada em andamento.
    - O convidado de teste é um Chrome sem placa de vídeo: com o retorno, ele cai para ~18 fps e o atraso medido sobe
      (555 ms). É o lado do teste, não o obsMix.
  - Numa rodada, "convidado sai" falhou uma vez (a entrada ainda "connected" 2,8 s depois de fechar o Chrome). À mão,
    o servidor vê a saída em 0,3 s, e a rodada seguinte passou. Agora o log registra o resultado do fechamento do
    Chrome de teste, para investigar se repetir.
- **Na tela** (`--demo`, servidor local, convidado de teste):
  - o menu do botão direito ficou igual ao do programa de referência;
  - o Call Manager mostrou o convidado conectado, as estatísticas e os dispositivos da página;
  - "Microphone Off" desligou o microfone dele (o áudio caiu para 1 kbps, e o botão ficou vermelho com o estado real);
  - o chat enviou.
- **Produção**: a página nova está no servidor (`deploy.sh`).
- **Não testado**:
  - com o usuário pelo celular (o próximo teste);
  - o vídeo de retorno no Safari do iPhone;
  - Headphones/solo no retorno, ouvido de verdade;
  - vários convidados ao mesmo tempo (cada entrada é um convidado; o encoder é compartilhado).

## Ajustes depois do primeiro teste externo (2026-11-15)

- **Demora para conectar.** No log, a primeira tentativa do convidado externo ficou 63 s em "connecting" até cair, e a
  segunda conectou em 0,7 s. Causa provável: candidatos ICE fora de ordem.
  - Na página, os candidatos do obsMix chegavam enquanto a oferta ainda era aplicada e eram descartados.
  - Os candidatos da página podiam sair antes da resposta, e o obsMix os recusava.
  - Correções:
    - a página processa as mensagens em ordem e guarda os candidatos que chegam cedo;
    - a página manda os próprios candidatos só depois da resposta;
    - o obsMix guarda os candidatos que chegam antes da resposta;
    - o obsMix oferece de novo se não conectar em 12 s (antes, o ICE levava ~60 s para desistir).
- **No lugar da imagem do estúdio**, enquanto ela não chega, aparece o status ("Conectando ao estúdio...",
  "Conectado - aguardando a imagem do estúdio...") com um indicador girando.
- **Câmera desligada** (pelo convidado ou pelo estúdio): "Câmera desabilitada" dentro da própria imagem dele.
- **Add Input → Video Call**: já escolhe o "Return Feed (To Guest)" (Video Source, Video Bandwidth, Audio Source, só
  P2P). A última escolha fica lembrada.
- **Auto (follow) desligado por padrão** nos inputs novos (Settings → Audio → Automatically Mix Audio, agora
  desligado por padrão; o usuário pediu).
- O convidado do teste externo estava com o celular em pé: a imagem chegou 720x1280 (retrato), como esperado.
- Testado: `--selftest` com 78 verificações, todas PASS; a página do Add Input na tela.
- Não testado: a conexão externa com a correção dos candidatos (precisa de outro teste com o celular fora da rede); o
  aviso "Câmera desabilitada" na tela.

## Servidor próprio e chave de acesso (2026-11-19)

O obsMix é open source: cada operador roda o seu servidor de chamadas (o `server/` é o modelo; instalação
passo a passo em `server/README.md` e `server/deploy/`, com `setup.sh`). Para ninguém usar o servidor de outro:
- `ACCESS_KEY` no servidor: só um obsMix que mande a mesma chave (cabeçalho `X-Access-Key`) abre salas
  (`/host/events`, `/host/send` → 401 sem ela). Sem `ACCESS_KEY` o servidor avisa ao iniciar que está
  aberto.
- O convidado só entra em sala que um obsMix abriu (`room closed` → a página espera e tenta de novo a
  cada 3 s); assim ninguém tira credencial TURN sem um obsMix autorizado.
- No obsMix: Add Input > Video Call > **Access Key** (guardada; entradas antigas sem chave usam a última
  digitada). Chave errada: o estado da entrada diz "Call server: wrong access key".
- Selftest: o servidor do teste roda com `ACCESS_KEY`; uma entrada com chave errada tem que ser recusada.
- ~~O servidor já instalado ainda é a versão antiga, sem chave.~~ **Atualizado em 2026-11-23**: `sync.sh` +
  `deploy.sh` (commit `67c493e` do projeto de deploy no WSL). O `deploy.sh` agora cria um `ACCESS_KEY` aleatório no
  `.env` do servidor quando não há (mostra uma vez; fica só no servidor e no obsMix), como já fazia com o
  `TURN_SECRET`; `.env.example` documenta. A mesma chave foi gravada no obsMix do usuário (`call/accessKey`).
- Testado em produção (`https://call.example.com`): sem chave e com chave errada `/host/events` → 401; com a
  chave certa passa (403 "room taken" só porque o teste não mandou o código da sala); um obsMix (`--demo`) com a
  chave salva abriu sala de verdade ("room open", link do convidado, 2 servidores ICE) e a página do convidado
  abriu (200). Não testado: um convidado de verdade entrando nessa sala.

## Tela cheia no convidado e o que ele escolhe fica (2026-11-28)
- **Tela cheia** na página do convidado: botão redondo na barra (ícone de quatro cantos; vira "sair" quando está
  cheia), ao lado de sair da chamada; duplo clique na imagem do estúdio também. Não some quando o operador trava os
  controles. No iPhone o Safari não põe a página inteira em tela cheia: lá o botão não aparece.
- **O que o convidado muda fica**: antes, o obsMix mandava a configuração inteira a cada mudança (e ao reconectar),
  com o microfone/câmera/dispositivo que estavam nas settings, e desfazia o mudo que o convidado tinha posto.
  Agora:
  - um valor que muda entre dois relatórios da página (mic, cam, micId, camId, selfView, selfCorner) foi mudado
    nela; o primeiro relatório de cada conexão é o padrão da página, não conta;
  - a mudança vai para as settings da entrada (`Engine::keepGuestChanges`, no timer de 0,5 s das chamadas) e fica
    salva no projeto, até o operador ou o convidado mudar de novo;
  - até as settings terem o valor, uma configuração enviada no meio do caminho leva o do convidado
    (`guestPending`): a libobs aplica as settings de uma fonte de vídeo um quadro depois, e foi exatamente isso que
    desfazia o mudo no teste;
  - dispositivo guardado que não existe (outro aparelho): a página abre o padrão em vez de ficar sem câmera/microfone.
- Testado: `OBSMIX_SELFTEST_ONLY=call` (7 PASS), com uma verificação nova: a página de teste se põe no mudo (pedido
  pelo chat, só com `?test=1`), o mudo vai para as settings e continua depois de o operador mudar o frame rate; o
  operador ainda liga o microfone e esconde a própria imagem do convidado.
- Não testado: a tela cheia num navegador de verdade (o teste usa Chrome sem tela), com convidado real; a página
  nova ainda não foi para o servidor de produção (`deploy.sh`).

## Sincronia voz e imagem (lip sync, 2026-11-28)
- O usuário notou a imagem do convidado um pouco atrasada em relação à voz.
- Causa: cada fluxo (áudio e vídeo) tinha o seu relógio ancorado na chegada do primeiro pacote dele. O que o
  navegador do convidado leva a mais para capturar e codificar a imagem ficava embutido.
- Agora (`VideoCallMedia.cpp`, `LipSync`):
  - os RTCP Sender Reports do convidado (cada fluxo: este tempo RTP é este instante NTP no relógio dele) são lidos
    por um handler no fim da cadeia da libdatachannel (`SenderReportWatch`, que vê os pacotes primeiro e não muda
    nada);
  - para cada fluxo, a média de quanto o nosso timestamp está depois da captura;
  - o fluxo adiantado é segurado pela diferença (até 500 ms). Só muda quando a diferença passa de 15 ms (cada
    mudança é um pequeno salto). O log registra: "lip sync: picture +N ms against the voice; voice held N ms".
- Ajuste fino à mão: **Audio Settings** da entrada → **Delay** (ms), que atrasa a voz.
- Testado: `OBSMIX_SELFTEST_ONLY=call` (7 PASS); os relatórios chegam dos dois fluxos e a conta fecha: com o
  convidado de teste (imagem gerada no navegador, sem câmera) a imagem ficou 7 ms adiantada, abaixo do limite,
  sem correção.
- Não testado: com câmera de verdade (é onde a diferença aparece); quanto a correção melhora o que o usuário vê.

## Reset e imagem parada (2026-11-29)

Problema do usuário: a imagem de um convidado parava do lado do obsMix, com o som continuando; na página do
convidado a câmera seguia normal.

- **Reset** no menu do input da chamada (o mesmo Reset das câmeras): `VideoCall::reconnect` derruba a conexão
  com o convidado e oferece de novo. O convidado continua na sala; imagem e som voltam em 1–2 s.
- **Imagem parada**: o `updateStats` (1×/s) olha se chega som e não chega imagem, com a câmera do convidado
  ligada.
  - Depois de 2 s assim, pede um quadro-chave (PLI).
  - Depois de 6 s, depende da opção:
    - **ligada** ("Reconnect by itself when the picture stops", no Call Manager e no menu Advanced Settings da
      chamada; `call_auto_reconnect`): reconecta sozinho;
    - **desligada** (padrão desde 2026-11-29): o título do input diz **"PICTURE STOPPED: Reset"**, o Call Manager
      mostra o mesmo, e o operador decide. Se a imagem voltar sozinha, o aviso some.
  - Motivo do padrão desligado: depois do show, a imagem de um convidado parou duas vezes em 2 minutos, e as
    reconexões seguidas deixaram o convidado perdido.
- **Causa provável**, achada no log do show de 2026-11-29: nas três vezes, a imagem parou logo depois de uma
  troca de item de uma List de vídeos (18:39:09 / 18:47:29 / 18:48:38).
  - Não houve erro da libdatachannel no log; uma exceção no depacketizer travaria o vídeo, mas apareceria como
    "webrtc: Exception".
  - Explicação mais provável:
    1. o pico de carga da troca perde pacotes UDP (buffer de recepção do Linux: 212 KB);
    2. a estimativa de banda do navegador do convidado despenca e ele **pausa o vídeo só para nós** (a prévia dele
       continua);
    3. o obsMix nunca mandava REMB (`goog-remb` negociado, `requestBitrate` nunca chamado), e o RR só sai quando
       chega um SR do vídeo, que o vídeo pausado não manda;
    4. sem retorno, o navegador não volta.
- **Correção**: REMB a cada segundo, com o teto da página do convidado (`kbps`, ou 4 Mbps no automático). Logo
  depois, a imagem de um convidado subiu de 640x360 para 1280x720 em 3,6 s, contra ~10 s antes.
- **Rede de segurança**: a reconexão automática de 6 s, que funcionou às 18:48:48: a imagem voltou em 2 s.
- **Não testado**: não reproduzimos a pausa. Se acontecer de novo, procurar no log
  `picture stopped (sound still coming)`.

## Fluidez, atraso e retorno no celular (2026-11-29, testes com um convidado real no 4G)

- **Teste**: o convidado no Preview e duas Lists de vídeo no Program.
  - Primeiro, cortes a cada 8 s; depois, trocas de item a cada 2 s, alternando as duas Lists (mais de 700 trocas).
  - Um vigia lia os contadores de quadros do XML a cada segundo, junto com os processos da máquina.
- **Sincronia de lábios tirada**:
  - nos momentos de oscilação da rede ela reajustava dezenas de vezes por segundo, empurrando o horário dos quadros
    para frente e para trás;
  - a libobs descarta quadros cujo horário volta: a imagem ficava "atrasada e travada";
  - agora cada fluxo sai no seu próprio relógio, sem ajustes.
- **Relógio novo** (`Clock::map`):
  - segue o ritmo do remetente, posicionado no atraso do pacote **mais rápido** até então, mais 30 ms de folga;
  - sobe 1 ms por segundo se o caminho ficar mais lento e desce no máximo 5 ms por pacote;
  - só recomeça depois de 2 s de diferença (antes eram 300 ms, e o horário saltava em qualquer rajada).
  - Atraso medido no selftest local: 79–108 ms.
- **Retorno travando no celular a cada troca de vídeo**:
  - a troca gera um quadro enorme, e a rajada se perde no 4G;
  - agora a NVENC usa um buffer de taxa de 200 ms do bitrate (`vbvBufferSize`; no x264, `vbv-bufsize`), então
    nenhum quadro sai muito maior que os outros;
  - e o envio é espaçado (`rtc::PacingHandler`, 12 Mbps em fatias de 5 ms).
  - No teste seguinte o convidado não viu mais a travada.
- **Quadros perdidos que não eram do obsMix**: um empacotamento de outro app na mesma máquina (compressão xz usando
  todos os núcleos) fez o obsMix perder 13–26 quadros por segundo enquanto rodava. **Nada pesado na máquina do
  show durante a transmissão.**
- **Ainda não reproduzido**: a imagem que congela de vez. Ela fica registrada no log, segundo a segundo, com
  pacotes que chegam, erros do decodificador e pedidos de quadro-chave.

## Imagem que congela de vez e volta sozinha (2026-12-03, show)

- **No show**: a imagem de um convidado (notebook, Chrome, webcam USB, fundo verde) parou 6 vezes. Ficou no ar entre
  ~1 e ~56 min a cada vez. O som seguiu, e a imagem também continuava chegando (~30 quadros/s), mas o decodificador
  recusava **todos** os quadros; os pedidos de quadro-chave (mais de 1.000 no show) não resolviam. Só o Reset (nova
  conexão) trazia a imagem de volta, por pouco tempo. Outros dois convidados, com a mesma webcam e o mesmo
  servidor, não pararam nenhuma vez.
- **Causa provável achada em 2026-12-07** (ver "Quadro vazio", abaixo). As suspeitas da época:
  - o navegador do convidado troca de codificador (o do chip de vídeo → outro) e passa a mandar algo que não
    decodificamos;
  - pacotes de enchimento (padding, bit P do RTP) que o navegador manda para sondar a rede quando a imagem pede
    poucos bits (fundo liso) chegando ao H.264.

  Teste local com o convidado de teste num fundo verde parado (`?test=1&flat=1` na página) por 90 s: nenhum
  padding, nenhum erro. A rede do convidado não se reproduz aqui.
- **Agora (`RtpGuard`, primeiro da cadeia do vídeo)**:
  - tira o padding: pacote só de enchimento é descartado; o enchimento no fim de um pacote é cortado;
  - descarta o que não é o tipo de payload do vídeo;
  - conta pacotes, perdidos (buracos na sequência), com padding, outro tipo e quebrados.
- **Recuperação sem reconectar** (o convidado não vê nada: a conexão, o retorno e o som continuam):
  1. 2 s parado: pede quadro-chave (como antes);
  2. 3 s: abre o decodificador da imagem de novo (só o da imagem; o relógio continua);
  3. 5 s, e depois a cada 15 s: pede à página do convidado que reinicie a imagem que envia (`restartVideo`: a
     codificação fica desligada 300 ms e volta). Assim o navegador recomeça do zero.
  4. Reset e a reconexão automática continuam como antes.
- **No log**: os 5 primeiros quadros recusados de cada parada (erro do FFmpeg e tipos de NAL: `7 8 5` = quadro-chave
  com SPS/PPS; só `1` = quadros comuns) e, a cada 5 min, os números de RTP do convidado. Com isso, na próxima vez
  dá para saber se chegam quadros-chave e se a rede perde pacotes.
- **Selftest**: "imagem parada volta sozinha sem reconectar". A imagem do convidado de teste é jogada fora até a
  página ser chamada. Ela volta sem conexão nova: ~7 s, decodificador aberto 1 vez, página chamada 1 vez.
- **Não testado**: com o convidado real. O teste não prova que reiniciar o envio na página resolve o caso do show;
  ele só prova que o obsMix chega a pedir e que a imagem segue depois do pedido.

## Quadro vazio: a imagem congelava, o som seguia (2026-12-07)

- **Causa**: quando a rede perde o começo de um quadro, o montador de H.264 da libdatachannel descarta o resto e entrega
  um quadro de 0 bytes. O FFmpeg entende um pacote vazio como "fim do vídeo" e recusa tudo depois dele ("End of file"),
  inclusive quadros-chave. A imagem só voltava quando o decodificador era reaberto (3 s parado).
- **Como se viu**: numa chamada real com ~0,8 % de perda, 25 paradas em 6 min; em cada uma, pacotes recebidos − erros −
  quadros decodificados subia exatamente 1. Repetido fora do app: um pacote vazio e os 91 seguintes recusados.
- **Correção** (`Call::decodeLoop`): quadro vazio não vai ao decodificador e pede um quadro-chave; se ainda assim o
  decodificador responder "End of file", é reaberto na hora. O log de 5 em 5 min mostra quantos vieram vazios (`empty`).
- **Selftest**: "quadro vazio (pacote perdido) nao para a imagem" (`OBSMIX_SELFTEST_ONLY=call`).

## Som do convidado sem estalos e sem encher o buffer (2026-12-03, depois do show)

- **Antes do show (c571a8b)**: o som de um convidado com rede ruim chegava atrasado, recebia horário no passado,
  e a libobs aumentava o buffer de áudio de todo o obsMix (chegou a 960 ms, com "audio is lagging"). A correção
  daquela hora fazia o atraso pular para frente a cada pacote atrasado e cair 5 ms por pacote: o buffer ficou em
  42 ms no show, mas o convidado com a rede mais instável **estalava**.
- **Por quê**: a libobs mantém o som de uma fonte contínuo enquanto o horário novo está a menos de 70 ms do
  esperado. Acima disso, ela pula: com um buraco ou com uma sobreposição, e os dois soam como estalo. O atraso subindo
  e descendo o tempo todo passava dos 70 ms várias vezes.
- **Modelo** (Python, fora do repositório): rede com jitter + rajadas de atraso, e a regra de 70 ms da libobs.
  Em 10 min:

  | | rede média | rede muito instável |
  |---|---|---|
  | antes do show: atrasados (buffer cresce) | 285 | 1.497 |
  | no show: estalos | 141 | 655 |
  | agora: silêncios postos | ~60 | ~120–250 |

  O atraso médio ficou parecido com o do show (~130 ms na rede média).
- **Agora (`AudioTimeline`)**:
  - o som sai como uma sequência contínua de amostras: a libobs nunca vê pulo nem horário no passado;
  - o atraso alvo é o de 95 % dos pacotes dos últimos 5 s + 30 ms;
  - um pacote mais atrasado que isso: põe silêncio uma vez, com 30 ms de folga;
  - atraso sobrando (depois de uma rajada): só sai de blocos quietos (abaixo de -45 dB), encurtados;
  - pacote perdido: silêncio do tamanho dele, e o resto fica no lugar.
  - A imagem continua no `Clock` de antes.
- **No log**, a cada 5 min: silêncios postos, blocos encurtados e ms perdidos de som do convidado.
- **Selftest**: "som do convidado contínuo com rede instável (modelo, 10 min)": 0 quebras, 0 horários antes de
  chegar, 65 silêncios, atraso 130 ms. Chamada local: 0 silêncios, atraso da imagem 83 ms.
- **Não testado**: com o convidado real da rede ruim; a sincronia de lábios com ele.

### O buffer ainda enchia quando a rede segurava o som (2026-12-07)

- **No show**: a rede do convidado segurou o som e o buffer de áudio de todo o obsMix foi a 960 ms (+746 ms de uma vez),
  até fechar o app.
- **Causa**: para um pacote atrasado, o `AudioTimeline` mandava silêncio desde o fim do som anterior, isto é, com horário
  já passado (800 ms de espera = silêncio 770 ms no passado). O selftest só conferia o horário do som, não o do silêncio.
- **Correção**: o que já passou não é mandado (o intervalo já ficou mudo); o som recomeça 30 ms à frente, e nunca a menos
  de 75 ms do fim do anterior, porque a libobs fecha intervalos menores que 70 ms puxando o som para trás.
- **Testado** com a libobs de verdade e o convidado de teste, som segurado a cada 5 s (gancho temporário): antes,
  800 ms dava +746 ms, igual ao show; agora nada, nem com 800 nem com 120 ms. O modelo do selftest ganhou a espera de
  800 ms e confere também o silêncio.
- **Falta**: sincronia de lábios. Som e imagem do convidado têm relógios separados; depois de uma espera o som fica mais
  atrasado que a imagem até haver blocos quietos para encurtar. O retorno tem bitrate fixo: não baixa sozinho quando a
  rede do convidado não aguenta (no show, 1080p a 4000 kbps, travava para ele).

## Câmera do convidado ajustada daqui (2026-12-06)

Call Manager > **Guest Camera**: os controles da webcam do convidado, ajustados no obsMix, sem acesso remoto ao
computador dele. Tem branco (Auto ou temperatura fixa em K), exposição (Auto ou tempo fixo), nível de exposição,
foco (Auto ou distância), brilho, contraste, saturação, nitidez e zoom. Só aparece o que a câmera e o navegador do
convidado oferecem. **Back to Automatic** volta tudo ao automático.

- A página do convidado informa o que a câmera aceita (`camCaps`) e os valores atuais (`camNow`) no `state`. O
  obsMix manda o que quer em `config.camera`, guardado na configuração `call_camera` da entrada e, portanto, no
  projeto. A página aplica na hora, de novo quando a câmera reabre (troca de câmera, tamanho, fps) e na próxima
  chamada com o mesmo link.
- É a Image Capture do Chrome/Edge (`applyConstraints`): funciona no computador do convidado com Chrome ou Edge.
  Safari e Firefox quase não oferecem esses controles, e o painel mostra que não há nada para ajustar.
- Medido aqui com a webcam do notebook (Chrome, Linux): ela ofereceu branco 2800–6500 K, exposição, brilho,
  contraste, saturação e nitidez, sem foco. Branco manual em 2800 K funcionou e depois voltou ao automático.
- A página nova precisa ir para o servidor de chamadas (deploy do `server/`); com a página antiga o painel só diz
  que não há controles.
- Câmera trocada (pelo convidado ou pelo operador): a página lê os controles da câmera nova e reaplica os ajustes
  logo ao abrir e de novo depois de 0,4, 1,2 e 3 s (`cameraSettle`). Antes ela só lia na abertura, e com a câmera
  trocada o painel não mudava até recarregar a página.
- **Desmarcar Auto** manda só o modo manual: a câmera congela onde o automático estava, a página lê esse valor
  (`setTimeout(sendState, 600)`) e o controle do obsMix começa dali. **Marcar Auto** esquece o valor fixo antigo.
  Medido na C920 (Chrome, Linux): no automático o driver estava em 4424 K e 50 ms de exposição, e o Chrome ainda dizia
  o último valor manual (2800 K). Ao desmarcar, a câmera ficou em 4424 K / 50 ms e o Chrome passou a dizer isso.

## Ajustes da página do convidado (2026-12-06)

- **Noise suppression** vem desligado (`call_ns` padrão false, e a página também começa sem ele). Ele pode comer a voz;
  o operador liga no Call Manager quando precisa.
- Os painéis Configurações e Chat têm um botão **✕ Fechar** no alto (antes era preciso tocar de novo no mesmo ícone).
- **Mensagem nova** do estúdio com o chat fechado: número vermelho no botão do chat, a mensagem numa faixa azul acima da
  barra por 8 s (um toque abre o chat), vibração curta no celular e o número no título da aba. Sem som: a caixa de som
  do convidado levaria o aviso para o microfone dele, e daí para o ar.
- Link de uma sala que o obsMix não abriu (input apagado, link antigo): a página diz "O estúdio não abriu esta
  chamada. Se demorar, peça o link de novo ao estúdio." e continua tentando. Antes dizia "Aguardando o estúdio..."
  para sempre.
- Botões ✕ Fechar da página do convidado em vermelho.
- **Mensagem do convidado no obsMix**: aviso azul na janela principal, "Nome (Input): texto", por 10 s (a conversa
  inteira continua no Call Manager). `VideoCall::guestMessages` conta as mensagens; a janela confere no timer dela.
- **Placeholder da chamada**: input de Video Call sem convidado conectado mostra, nos tiles e no Preview (nunca no ar),
  a imagem "WAITING FOR GUEST" (câmera, verde-azulado) em vez de preto (`Placeholder::Kind::Call`). Some quando o
  convidado conecta; confere a cada ciclo do timer da janela.

## Imagem e som do convidado num relógio só (lip sync, 2026-12-07)

O som do convidado perdia a sincronia com a imagem quando a internet dele oscilava. Cada fluxo tinha o seu
relógio: o atraso do som crescia nas paradas da rede, e a imagem não acompanhava. O programa de referência usa um
relógio só para os dois, e agora o obsMix faz igual (`VideoCallMedia.cpp`):

- **Quem manda é o som** (`AudioTimeline`). Cada imagem decodificada espera, numa fila da thread de decodificação, até
  a hora em que toca o som do mesmo instante (`AudioTimeline::playout`). A fonte passou a ser *unbuffered*: a libobs
  mostra cada imagem assim que ela é entregue.
- **Qual som é "do mesmo instante"** vem dos RTCP Sender Reports do convidado (`StreamMap`: tempo RTP do vídeo →
  tempo RTP do áudio). A correspondência só muda se os relatórios a moverem mais de 20 ms.
- **Imagem atrasada**: o atraso de que as imagens precisam (95 % dos últimos 5 s, mais 15 ms; `PictureNeed`) vai
  para o som. Ele ganha um pouco de silêncio **só em blocos quietos** e não é encurtado abaixo disso. Uma imagem
  espera no máximo 600 ms.
- **Sem som** (microfone tirado, nada há 1 s) ou antes dos relatórios: a imagem segue o próprio relógio, como antes.
- **Convidado sai**: as imagens que esperavam são descartadas antes de a entrada ficar preta (a própria thread de
  decodificação limpa a entrada).
- **Log** (a cada 5 min): imagens mostradas com o seu som e atrasadas, silêncio posto para a imagem, atraso de que a
  imagem precisa.

**Selftest**:

- A página de teste do convidado, quando recebe `selftest:pulse` no chat, troca o tom por um bipe de 200 ms no
  início de cada segundo do relógio dela; `selftest:tone` volta ao tom contínuo.
- O obsMix mede quando cada bipe chega à entrada (callback de áudio da fonte) e compara com o atraso da imagem, lido
  do relógio desenhado nela.
- Rede instável simulada na chegada (`VideoCall::testNetwork`): atraso variável de até cerca de 80 ms e paradas de
  150 a 350 ms a cada 3 a 7 s.
- Em sincronia, a medida dá cerca de +30 ms: o instantâneo e a captura do canvas somam cerca de meio quadro cada.

| | Rede boa | Rede instável |
|---|---|---|
| Antes | imagem +25 ms | imagem −40 ms (adiantada; o som tinha atrasado) |
| Agora | +34 ms | +43 ms (0 imagens atrasadas) |

**Não testado**: com convidado real em internet ruim e câmera de verdade.

**Próximas etapas** (vindas do programa de referência):

- NACK (pedir de volta o pacote perdido) e nunca decodificar imagem quebrada;
- FEC do Opus e reconstrução do som perdido, com teto de 200 ms no buffer do som;
- bitrate do convidado guiado pela perda (REMB): feito em 2026-12-08, abaixo.

## Internet ruim: reenvio, nunca imagem quebrada, qualidade que segue a rede (2026-12-08)

Teste com um celular: 1,7 % de pacotes perdidos em 5 min, imagem pixelando e congelando, e nenhum quadro-chave
pedido. O depacketizador da biblioteca entrega a imagem mesmo com pedaço faltando, e o obsMix dizia sempre ao
convidado que podia mandar 4 Mbps.

- **Reenvio** (`PacketOrder`, `VideoCallRtp.*`): os pacotes de vídeo são postos em ordem, e o que falta é pedido de
  novo na hora (NACK), até 6 vezes. Espera de 120 a 400 ms, conforme o tempo que o reenvio leva.
- **Só imagem inteira**: se o pacote não vem, o obsMix pede um quadro-chave e segura a última imagem boa até ele chegar.
- **Qualidade** (`RateControl`, a cada segundo, por REMB): começa em 1500 kbps. Desce com perda acima de 3 % ou mais
  de 150 ms de pacotes se acumulando no caminho; sobe 8 % por segundo depois de 4 s calmos. Mínimo de 300 kbps (600 se
  só há um pouco de perda, sem acúmulo) e, no máximo, o "Guest video bandwidth" (4000 no Auto).
- **Atraso**: o som espera a imagem por no máximo 300 ms (antes 600). Acima disso a imagem chega depois do som.
- **Call Manager** (`CallStatsPanel.*`, medidas em `VideoCallStats.cpp`): estado da conexão (Good / Unsteady / Bad),
  rota (Direct / Via server), imagem e som recebidos, retorno enviado e quanto dele o convidado perde, quanto o convidado
  pode mandar, pacotes que faltaram / perdidos de vez, ida e volta / acúmulo, e gráfico dos últimos 2 min.
- **Log**: cada segundo ruim tem uma linha `bad connection` (no máximo 30 seguidas).
- **Corrigido**: a thread do decoder podia perder o aviso de reiniciar ou fechar e ficar parada.

Testado: `--selftest` completo, 179 PASS. Modelos: 3 % de perda e um caminho de 800 e depois 3000 kbps. Com navegador
de verdade: 5 % dos pacotes tirados na chegada e devolvidos 60 ms depois (a criptografia recusa a segunda cópia real), com
o navegador confirmando que reenviou. **Não testado**: convidado real em rede ruim, e o painel com convidado ligado.

Falta: a página do convidado perceber sozinha que a ligação com o servidor morreu e entrar de novo; recuperar som
perdido (Opus FEC).
