# 49 — ptzBridge: câmeras PTZ à distância pelo ZeroTier

Controlar as PTZ de um evento de longe, sem abrir porta no modem do local: o obsMix que está na rede das câmeras as
publica no endereço **ZeroTier** daquele computador. Do outro lado, qualquer obsMix (ou controlador VISCA) na mesma
rede ZeroTier usa esse endereço.

**Precisa do ZeroTier instalado e configurado** nos dois computadores, na mesma rede e autorizados (a página avisa).
O obsMix não cria rede nenhuma: usa a que já está rodando.

## Como usar

1. No computador do evento: **Settings > ptzBridge**, marcar **Enable**. Vem desligado.
2. As câmeras que respondem a VISCA entram sozinhas, cada uma com um número. As que só respondem a ONVIF (podem ser as
   de segurança do local) aparecem embaixo e só entram com **Add**. Também dá para pôr pelo IP.
3. Do outro lado: Input Settings > PTZ, **VISCA over IP**, com o endereço e a porta mostrados.
4. SRT: a câmera em modo Listener; a senha, se houver, na página. O link aparece pronto (Caller).
5. Cada câmera já vem com as portas mais comuns, que o operador muda se a dele for outra: **SRT 4578**, **vídeo da página
   web 30080** e **WebRTC 8000** (as da câmera, não as da ponte). 0 = off.

O que se faz na página vale na hora, não no OK. Quem está na rede ZeroTier alcança as câmeras.

## Do outro lado: Add Input > SRT PTZ Camera (2026-12-29)

Pedido do usuário: receber a PTZ por SRT de um jeito fácil, com busca.

- A página lista sozinha, ao abrir (e em **Search**):
  - as câmeras PTZ **desta rede** (a mesma busca da ponte: VISCA só de consulta e ONVIF, numa thread);
  - as câmeras do **ptzBridge de outros obsMix** na rede ZeroTier: cada obsMix com a ponte ligada põe a lista dela no
    aviso do obsMix Link (UDP 29799, a cada 2 s; `Engine::linkInfo`, campo `ptz`: endereço ZeroTier, número, nome,
    se tem SRT, se tem senha, se responde). **A senha SRT não vai no aviso** (ele também sai na rede do local): a
    página avisa que a câmera tem senha e pede para digitar.
- Escolhida a câmera, vêm preenchidos o endereço, a porta SRT (da ponte: `10000 + nº x 100 + 70`; na rede local,
  4578) e a **latência: 800 ms pela ponte** (o que segura bem no ZeroTier, como no obsMix Link; pedido do usuário) ou
  200 ms na rede local. Também dá para escolher RTSP.
- **Endereço numa rede ZeroTier deste computador → 800 ms** (`PtzBridgeScan::onZeroTier`), escolhido na lista ou
  digitado; vale também na página Stream / SRT (só sobe, nunca baixa o que foi digitado).
- OK cria a entrada SRT (Caller) ou RTSP e **liga a PTZ sozinha** no mesmo endereço: pela ponte, nas portas VISCA
  dela (`PtzManager::autoConnect` reconhece a porta da ponte com `PtzBridgeRelay::cameraOfPort` e testa VISCA over IP,
  TCP e UDP nas portas `+2`, `+3`, `+1`).
- **Web Controller** ao lado do endereço abre a página web da câmera (pela ponte, na porta `+80` dela): é lá que se liga
  o SRT da câmera como Listener. O mesmo botão fica na barra da PTZ embaixo do Preview/PGM (docs/26).
- Uma entrada SRT feita à mão (Stream / SRT, Caller) também liga a PTZ sozinha agora, se a câmera responder a VISCA
  naquele endereço (ou se for uma porta da ponte).

## Portas

`10000 + número da câmera x 100 +`:

| Serviço | + | Na câmera |
|---|---|---|
| VISCA puro UDP | 1 | 1259 |
| VISCA over IP (Sony) | 2 | 52381 |
| VISCA TCP | 3 | 5678 |
| RTSP (usar sobre TCP) | 54 | 554 |
| SRT | 70 | a configurada |
| Página web | 80 | 80 |
| WebRTC da página (UDP, não aparece) | 90 | 8000, ou a configurada |

E a do vídeo da página web (30080 nas câmeras com ZLMediaKit), com o mesmo número dos dois lados, porque é nela que a
página procura: uma só para todas as câmeras que usam a mesma. Se já estiver em uso no computador, a página avisa.

## Como funciona

- `PtzBridge.*`: thread da interface; a lista de câmeras e as configurações (`ptzBridge/enabled`, `ptzBridge/cameras`: do
  computador, não do projeto; a senha SRT fica em texto puro). O número acompanha o **MAC**; o último IP achado não é
  guardado (em outro evento, seria a máquina de outra pessoa), só o digitado.
- `PtzBridgeRelay.*`: thread própria; escuta **só** nos endereços ZeroTier e repassa sem ler. Confere o ZeroTier a cada
  3 s. O lado lento não acumula: acima de 512 KB o outro para de ser lido.
- Vídeo da página web: por WebRTC a câmera manda o navegador buscar o vídeo no IP local dela, que não existe para quem
  está longe. A ponte troca esse endereço na resposta (`rewriteWebRtc`). Essa porta sabe qual é a câmera pela página
  que pediu (`Origin`), por isso uma conexão por pedido.
- `PtzBridgeScan.*`: thread de baixa prioridade; pergunta a versão VISCA (só leitura) à rede local e faz a busca ONVIF. A cada
  2 min, ou 30 s enquanto nenhuma responde. Câmera em uso nos últimos 15 s não é perguntada.
- Rede maior que /22: só os 256 endereços em volta do computador.

## Limites

- NDI e controle por ONVIF não passam. Câmera em outra faixa de IP: pôr um IP dessa faixa no computador.
- Se a conexão cair no meio de um movimento, a câmera segue até outro comando (decisão do usuário: sem parada automática).
- Uma câmera que só responde para a porta 52381 do controlador obedece, mas a resposta não volta.

## Testado (2026-12-29, Linux)

- `OBSMIX_SELFTEST_ONLY=ptzbridge`: 11 verificações com uma câmera falsa em 127.0.0.51, com portas diferentes das que vêm preenchidas.
- Com uma PTZ de verdade, pelo endereço ZeroTier no mesmo computador: achada sozinha; os três VISCA (só consulta), RTSP, SRT
  e WebRTC em 1080p sem perder pacote; nome e porta SRT mudados pela página.

- SRT PTZ Camera (2026-12-29, Linux): `OBSMIX_SELFTEST_ONLY=ptzbridge` com duas verificações novas (portas por serviço; uma
  entrada SRT na porta da ponte liga a PTZ na porta VISCA da ponte). Com a PTZ de verdade, num obsMix isolado que
  ouve o próprio aviso (`OBSMIX_LINK_SELF=1`): a página achou a câmera na rede local e pela ponte; pela ponte vieram
  172.30.x.x:10170 e 800 ms; OK deu imagem 1080p por SRT (GPU) e "PTZ Connected" em VISCA over IP na porta 10102.

**Não testado**: Windows; a partir de outro computador com esta versão; mover a câmera; mais de uma câmera de verdade; SRT com
senha dentro do obsMix.
