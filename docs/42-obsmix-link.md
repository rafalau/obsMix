# 42 — obsMix Link: um obsMix recebendo outro

Pedido do usuário (2026-12-09): duas pessoas operam juntas, cada uma na sua casa, cada uma com um obsMix. Um
recebe a imagem do outro, nos dois sentidos, pela mesma rede ZeroTier. Era preciso conectar sem digitar IP, porta
e latência, escolher **qual Output** e **qual som** (Master ou um bus), e ver o estado da conexão como no Call
Manager.

## Como ficou

- **Add Input > obsMix** (`AddInputLink.cpp`):
  - lista os obsMix achados na rede, com nome e endereço;
  - Output 1–4 (com o que cada um mostra do outro lado), Sound (Master ou os buses que estão ligados lá) e
    Quality (2,5 / 4 / 6 / 8 Mbps);
  - se o outro não aparecer, dá para digitar o endereço dele e apertar **Find**.
- **Achar os outros** (`Link.cpp`, `LinkManager`): cada obsMix se anuncia a cada 2 s por broadcast UDP na porta
  **29799**, em cada rede IPv4 (`Engine::linkInfo`: id, nome do computador, porta da API, o que cada Output mostra,
  buses ligados). A rede do ZeroTier carrega broadcast como uma rede local. Nada vai para a internet.
- **O feed** (`EngineLink.cpp`): o input é um SRT Caller com as configurações `obsmix_link`. A cada 4 s ele pede
  `GET /api/link?output=&audio=&kbps=` ao outro obsMix. Isso liga lá um SRT Listener só para aquele Output + som,
  na porta `29700 + (output−1)·8 + som` (29700–29731, longe das portas 9000+ usadas à mão no SRT), com **latência 800 ms**. Se ninguém pedir por 30 s, o feed para.
  - O Output é renderizado enquanto é pedido (`linkUsers`, como os retornos da Video Call).
  - Trocar o formato ou o que o Output mostra recria o feed sozinho.
  - Se o outro obsMix mudar de endereço, o input acha de novo pelo id e chama o novo.
  - `/api/link/info` responde o mesmo que o anúncio (para o Find).
- **Estado da conexão**:
  - **LINK** na barra de cima: verde se tudo vai bem; laranja se está conectando ou perdendo pacotes que ainda
    são reenviados a tempo; vermelho se caiu ou chegou algo atrasado (imagem quebrada) nos últimos 10 s.
  - Clicar em **LINK** (ou em **SRT**) abre a janela **SRT Connections** (`SrtStatsWindow`), no estilo do Call
    Manager: para cada SRT aberto (link, entrada ou saída), Good / Unsteady / Bad, Mbps, ping, latência,
    pacotes, perdidos e reenviados, too late, e o gráfico dos últimos 2 min.
  - Os números vêm do `SrtLink`, medidos uma vez por segundo na thread de cada conexão (docs/20).

## Testado

- Selftest `OBSMIX_SELFTEST_ONLY=link`: o obsMix se acha na rede (o próprio anúncio volta pelo broadcast), pede à
  própria API (numa porta de teste, 18088) o Output 1 com o Bus G e recebe em 1920x1080 com o som do Bus G a
  −18 dB, latência 800 ms, 0 perdidos. A janela de conexões e o LINK verde foram vistos na tela.
- **Não testado**: duas máquinas de verdade pelo ZeroTier (o broadcast passar pela rede deles); se o firewall do
  Windows pedir licença para a porta 29799; Linux.

## Firewall do Windows (2026-12-09, primeiro teste real)

- No primeiro teste entre duas máquinas pelo ZeroTier, um lado recebia e o outro não.
- O ping passava, mas a API do outro lado (TCP 8088) não respondia: o firewall do Windows de lá bloqueava a entrada
  do obsMix. A rede do ZeroTier costuma ficar como "Pública", e a permissão dada no aviso do Windows vale só para a
  Privada.
- O pedido do feed (HTTP) e o SRT (UDP 29700+) entram no obsMix que envia, então o firewall dele precisa deixar
  entrar.
- Correção: o instalador cria a regra "obsMix" (entrada permitida, todos os tipos de rede), e o desinstalador a
  remove.
