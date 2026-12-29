# 20 — SRT (entrada e saída) e saída NDI

## Como é no programa de referência (visto no programa de referência em 2026-11-13; guia p. 57–59, 163–167, 33–34)

- **Add Input → Stream / SRT**:
  - Stream Type: RTSP (UDP/TCP), Transport Stream (UDP/TCP/TCP Pull), VLC, **SRT (Caller / Listener / Rendezvous)**.
  - Campos do SRT: Hostname, Port, Latency (ms), Decoder Delay, Stream ID, Passphrase, Key Length, Audio Track e
    Use Hardware Decoder, mais uma lista das conexões recentes.
- **Settings → Outputs / NDI / OMT / SRT**:
  - Fullscreen 1/2, e os Outputs 1–4, cada um com Source e os botões **NDI / OMT / SRT** On/Off mais uma engrenagem.
  - O Output 1 é o "Record / Stream / External".
  - A engrenagem abre o **Output Settings**:
    - Audio Channels, 20 dB Boost, Alpha Channel e Resolution;
    - OMT Quality;
    - **SRT Settings**: Enable SRT, Type (Caller/Listener/Rendezvous), IPv6, Hostname, Port, Latency (padrão 200),
      Passphrase, Key Length (32), Quality (H264 de 1,5 a 10 Mbps, HEVC de 500 kbps a 8 Mbps), Use Hardware
      Encoder e Use Low Power Encoder.
  - Com o SRT ligado, aparece um botão laranja **"SRT"** na barra de cima.
- **NDI de saída**: o Output 1 (Program) vai com o áudio Master, como fonte "MÁQUINA (programa de referência - Output 1)".

## Como ficou no obsMix

- **Entrada SRT** (`AddInputStream.cpp`, `EngineNetwork.cpp`):
  - Add Input → **Stream / SRT** (ícone de antena): Caller, Listener e Rendezvous.
  - Campos: Hostname (desligado no Listener), Port, Latency, Passphrase (10 a 79 caracteres), Key Length,
    Stream ID e Use Hardware Decoder, mais a lista de conexões recentes (clicar preenche, duplo clique adiciona).
  - Quem recebe é o media source do OBS (FFmpeg com libsrt), sem buffer extra (`buffering_mb` 1) e religando
    2 s depois que a conexão cai.
  - Enquanto não chega imagem, o título da entrada diz "waiting for the stream".
  - Um Listener esperando conexão é interrompido na hora ao ser fechado: o media source tem interrupção.
  - É salva no projeto (configurações em `obsmix_srt`), e o Input Settings mostra "SRT Caller host:porta".
- **Settings → Outputs / NDI / SRT** (`SettingsOutputs.cpp`):
  - Só existe o **Output 1** (Program + Master), com NDI On/Off, SRT On/Off e a engrenagem (Output Settings com as
    SRT Settings: Enable, Type, Hostname, Port, Latency, Passphrase, Key Length, Stream ID, Quality H264 e Hardware
    Encoder).
  - Fica salvo no QSettings (`netOutputs`) e volta ligado ao abrir o app.
  - O indicador **"SRT"** aparece na barra de cima, ao lado do Pause Inputs (no meio ele apertava o Fullscreen):
    laranja enquanto espera ou conecta, verde quando há alguém conectado. O tooltip diz o que está fazendo, e o clique
    abre essa página.
- **Saída SRT nossa** (`SrtSender.cpp`, `SrtOutput.cpp`):
  - **A saída SRT do OBS (`ffmpeg_mpegts_muxer`) não serve.** Quando uma tentativa de conexão falha, ela chama
    `srt_cleanup()` duas vezes e solta um epoll que não é dela. A libsrt é uma só no programa, então isso
    **derrubava as entradas SRT** a cada tentativa (medido: o input do programa de referência caía a cada ~3 s, com "All sockets
    removed from epoll").
  - Por isso a `obsmix_srt_output` é uma saída codificada nossa: usa os encoders do OBS (NVENC H.264, ou x264
    zerolatency, mais AAC), faz MPEG-TS e manda pelo SRT do **FFmpeg**, o mesmo que as entradas usam.
  - Conectar (ou esperar como Listener) roda numa thread própria e é interrompido na hora no stop.
  - Os pacotes são escritos por outra thread; se a rede não acompanha, mais de 600 pacotes na fila são descartados
    e contados nos Drops.
  - A `SrtOutput` cuida dela numa thread própria: liga, religa 2 s depois de cair (Caller chama de novo, Listener
    escuta de novo) e reconfigura.
  - Keyframe a cada 1 s e headers repetidos, para quem entra no meio.
  - Com a saída NDI e o formato de vídeo: ao trocar o formato, as duas param e voltam sozinhas.
- **Saída NDI** (`NdiOutput.cpp`):
  - Fonte **"obsMix - Output 1"**: o Program em NV12, sem conversão, e o Master (mix 0).
  - As funções de retorno do libobs só copiam para buffers já alocados: vídeo com "o mais novo ganha", áudio num
    anel de 64 blocos, sem alocar na thread de áudio.
  - Uma thread própria entrega ao NDI, que comprime ali mesmo.
  - Timecode "synthesize": com o horário do libobs, o NDI quase não entregava o áudio (1 bloco em 4 s).
  - Usa o runtime NDI já carregado pela entrada NDI (`NdiRuntime.hpp`).
- **Fora (por enquanto)**:
  - os Outputs 2–4 e o OMT;
  - HEVC na saída (só H.264);
  - IPv6 e Low Power Encoder;
  - Decoder Delay e Audio Track da entrada;
  - os outros tipos do Stream (RTSP, Transport Stream), que o media source também abriria.

## Testado

- **Na tela**:
  - Add Input → Stream / SRT → Caller 127.0.0.1:9001 recebeu o Program que o programa de referência estava mandando por SRT (Listener
    9001), com imagem e áudio no mixer.
  - O aviso de Hostname vazio aparece, e a conexão recente adicionou o input com duplo clique.
  - Settings → Outputs / NDI / SRT: NDI e SRT On, engrenagem → Listener 9002. O indicador SRT ficou laranja,
    esperando conexão.
  - **Saída Caller para uma porta sem ninguém** (7 falhas em 25 s) com a entrada SRT do programa de referência aberta: **a entrada não
    caiu nenhuma vez**. Com a saída SRT do OBS, ela caía a cada ~3 s.
  - O Fullscreen voltou à largura inteira, com o SRT ao lado do Pause Inputs.
- **`--selftest`** (63 verificações, todas PASS):
  - a saída SRT (Listener 9911) chega a uma entrada SRT Caller do próprio app em 1920x1080, e continua conectada
    8 s depois;
  - a saída NDI chega a uma entrada NDI do próprio app (cerca de 120 quadros de vídeo e 188 blocos de áudio);
  - nenhum quadro perdido durante isso;
  - desligar a saída levou 16 ms; fechar um input Listener esperando conexão levou 2 ms;
  - no fim, as configurações de saída voltam ao que eram.
- **Não testado**:
  - mandar o nosso SRT para o programa de referência (não mexi no preset dele);
  - SRT pela internet, com Passphrase ou Rendezvous;
  - saída NDI vista em outro programa;
  - uso de CPU e GPU com SRT e NDI ligados ao mesmo tempo que gravação e transmissão (NVENC: GeForce tem limite de
    sessões).
- Observação: nas rodadas do selftest de hoje, a "audio sem estalos" falhou em várias (é intermitente, roda antes e
  com as saídas desligadas). Continua pendente (docs/09).

## Várias SRT ao mesmo tempo: conexão própria (`SrtLink`, 2026-11-24, Linux)

- **Problema** (relatado com duas entradas Caller em portas diferentes): uma SRT que não conecta (Caller sem ninguém
  ouvindo do outro lado) **derrubava as outras SRT** a cada tentativa (~3 s): "EID:N no sockets to check, this would
  deadlock" / "All sockets removed from epoll" na entrada que estava funcionando.
- **Causa**: o próprio SRT do **FFmpeg** (7.1, `libsrt.c`) com a libsrt 1.5.4 — reproduzido fora do obsMix com um
  programa de teste: duas conexões pelo FFmpeg no mesmo processo, a que falha esvazia o epoll da outra. Com a libsrt
  usada direto, sem epoll, a boa recebeu 523 KB enquanto a outra falhou 4 vezes. (Não é o `srt_cleanup`: um
  `srt_startup` a mais não resolve.)
- **Solução**: `SrtLink` (`SrtLink.cpp/.hpp`) — a libsrt direto, sem epoll: conectar consulta o estado do socket
  (não bloqueante), ler/mandar esperam com timeout curto (100 / 200 ms), então parar é imediato. A libsrt é a mesma
  cópia que o FFmpeg já carregou (procurada em tempo de execução: `dlopen` + `dlsym`, nunca uma segunda cópia);
  `srt_startup` uma vez e nunca `srt_cleanup`; log da libsrt só para erro crítico (ela escrevia cada timeout).
  - **Entrada SRT** = fonte nossa `obsmix_srt_input` (`SrtInput.hpp`, no `RtspSource.cpp`): o FFmpeg só separa o
    MPEG-TS (I/O próprio) e decodifica como a câmera RTSP — thread própria, NVDEC, quadros no tempo do stream (fluido),
    reconecta sozinha. Projetos antigos abrem com ela (mesmas configurações `obsmix_srt`). Reset reconecta.
  - **Saída SRT** (`SrtSender`): no Linux também pelo `SrtLink` (mensagens de 1316 bytes = 7 pacotes TS); senão, a URL
    pelo FFmpeg como antes.
  - Windows/Mac: continuam no FFmpeg (o `SrtLink` é só Linux por enquanto).
- **Selftest**: "SRT: entrada continua conectada (outra SRT falhando ao lado)" — uma segunda entrada chama uma porta
  vazia enquanto a primeira recebe; tem que chegar ≥ 200 quadros em 8 s (deu 237–238).

## SRT próprio também no Windows (2026-11-24)

- O `SrtLink` (libsrt direto, sem o SRT do FFmpeg) e a entrada `obsmix_srt_input` valem agora no Windows também
  (`OBSMIX_OWN_SRT` em `SrtLink.hpp`): usa o `srt.dll` do obs-deps, o mesmo que o FFmpeg carrega.
- Testado no Windows: selftest 119 PASS. Entrada SRT conectada e decodificada na placa (D3D11VA); com outra
  SRT chamando uma porta vazia ao lado, a primeira continuou recebendo (244 quadros em 8 s); saída SRT ok.
- Não testado no Windows: SRT com senha (passphrase) e modo Rendezvous.

## Som da saída SRT: Master ou um bus (2026-12-08)

Settings > Outputs > ⚙ da saída > SRT Settings > **Audio Source**: Master ou um dos buses A a G que estão ligados no
mixer. Cada uma das 4 saídas tem a sua escolha. NDI, OMT e RTSP continuam com o Master.

- O bus vai com o volume e o mudo dele. Se for desligado depois, o SRT segue com imagem e sem som, e o campo mostra
  "(off: no sound)".
- Um som estéreo por saída (não há várias faixas no mesmo SRT). Trocar a escolha reinicia a conexão daquela saída.
- Por dentro: `SrtSettings::audioMix` (0 = Master, 1 a 7 = bus), que é a mistura da libobs que o encoder AAC lê.
- Testado: selftest, grupo `output` (6 de 6), com a verificação nova "SRT: leva o som do bus escolhido, nao so o Master":
  um vídeo só no Bus G chega a -18 dB com Bus G e em silêncio com Master. O campo foi visto na tela. **Não testado**: o
  selftest completo, trocar a escolha pela janela, um receptor de fora com um bus.

## Rede do SRT: o que cada conexão mede (2026-12-09)

- Cada conexão SRT (saídas, entradas e o obsMix Link, docs/42) lê as estatísticas da libsrt uma vez por segundo,
  na própria thread (`SrtLink::reports()`): Mbps, pacotes enviados/recebidos, ping, latência combinada, perdidos,
  reenviados e **too late** (os que não chegaram a tempo e viram imagem quebrada), mais os últimos 2 minutos.
- Na tela: a janela **SRT Connections** (botões SRT / LINK em cima), a seção SRT network da janela Performance e o
  botão SRT vermelho quando a saída teve too late nos últimos 10 s.
- No log: a cada 10 s em que houve perda, `[obsMix SRT] '<nome>' last 10 s: ... lost, ... resent, ... too late`, e o
  total quando fecha.
- O que se viu numa conexão real pela rede virtual (ZeroTier) com Latency 200: dezenas de pacotes perdidos por
  minuto, todos reenviados a tempo, e 176 / 198 too late em 9 minutos. Subir a latência para 800 dá folga.
- **Pacotes fora de ordem (2026-12-11).** Num link real pela rede virtual, o sinal recebido mostrava metade dos
  pacotes "perdidos" e ~7 Mbps para um vídeo de 4000 kbps, laranja o tempo todo, enquanto o envio no sentido
  contrário ficava limpo. Medido: quase todo pacote reenviado também chegava, atrasado (`pktRcvBelated` ≈ reenviados),
  com desordem de até ~170 pacotes (`pktReorderDistance`), sem nenhum too late. Era a rede trocando a ordem, não
  perda. Duas mudanças:
  - quem recebe espera por um pacote fora de ordem antes de pedir de novo (`SRTO_LOSSMAXTTL` = latência / 4 pacotes,
    entre 16 e 256; a libsrt só aumenta a espera quando vê desordem, então numa rede limpa nada muda);
  - **perdido**, do lado de quem recebe, passa a ser só o que faltou de verdade: reenvios que chegaram menos os que
    chegaram depois de reenviados (a libsrt conta cada buraco na ordem como perda);
  - **Unsteady** (laranja) só quando mais de 0,5 % dos pacotes dos últimos 10 s precisaram de reenvio; Bad continua
    sendo qualquer too late;
  - a janela SRT Connections e o log mostram a desordem: "Out of order: up to N packets apart, waits for M · K came
    after being asked again".
  - Resultado no mesmo link: Good, perda real de 0 a 12 pacotes por 10 s, sinal entre 4,3 e 7 Mbps (os reenvios
    caem bastante mas não somem: a desordem dessa rede às vezes passa da espera). Quem envia não sabe quais reenvios
    eram desnecessários, então o lado de lá ainda pode ver laranja no envio.
- Um envio espaçado do quadro-chave (`SRTO_MAXBW`) foi experimentado na mesma noite e desfeito a pedido: numa
  conexão o envio caiu para ~1 Mbps sem perda (o lado de lá não consumia). No laboratório, com latência 800, não se
  repetiu, e a causa não foi provada.

## Latência no ZeroTier (2026-12-29)

Em Add Input > Stream / SRT, um Hostname numa rede ZeroTier deste computador sobe a latência para **800 ms** (o que
segura bem no ZeroTier, como no obsMix Link e na SRT PTZ Camera, docs/49). Só sobe: um valor maior digitado fica.
Testado no Linux: 172.30.x.x → 800; trocando para 192.168.x.x o 800 ficou.
