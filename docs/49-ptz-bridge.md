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

**Não testado**: Windows; a partir de outro computador com esta versão; mover a câmera; mais de uma câmera de verdade; SRT com
senha dentro do obsMix.
