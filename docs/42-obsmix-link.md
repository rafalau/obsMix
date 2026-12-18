# 42 — obsMix Link: um obsMix recebendo outro

Pedido do usuário (2026-12-09): duas pessoas operam juntas, cada uma na sua casa, cada uma com um obsMix. Um
recebe a imagem do outro, nos dois sentidos, pela mesma rede ZeroTier. Era preciso conectar sem digitar IP, porta
e latência, escolher **qual Output** e **qual som** (Master ou um bus), e ver o estado da conexão como no Call
Manager.

## Como ficou

- **Add Input > obsMix Connect** (`AddInputLink.cpp`; até 2026-12-17 "obsMix"):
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
  - **LINK** na barra de cima: verde se tudo vai bem; laranja se está conectando ou se mais de 0,5 % dos pacotes
    precisou de reenvio (pacote só fora de ordem não conta, docs/20); vermelho se caiu ou chegou algo atrasado (imagem quebrada) nos últimos 10 s.
  - Clicar em **LINK** (ou em **SRT**) abre a janela **SRT Connections** (`SrtStatsWindow`), no estilo do Call
    Manager: para cada SRT aberto (link, entrada ou saída), Good / Unsteady / Bad, Mbps, ping, latência,
    pacotes, perdidos e reenviados, too late, fora de ordem (quem recebe) e o gráfico dos últimos 2 min.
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

## Rendezvous em vez de Caller/Listener (2026-12-09, mesma noite)

- Liberar o firewall de cada máquina na mão não é o que se quer. Por isso o Link passou a funcionar **sem mexer no
  firewall**:
  - **SRT em Rendezvous**: os dois lados disparam a conexão ao mesmo tempo, e o firewall de cada um deixa entrar a
    resposta ao que ele mesmo mandou. O envio usa a porta 29700 + (output−1)·8 + som e o recebimento a mesma + 40
    (29740…). Os dois sentidos entre as mesmas duas máquinas, e o selftest numa máquina só, nunca dividem porta.
    `SrtSettings::localPort` / `SrtLink::Options::localPort` dão a porta local quando é diferente da remota.
  - **O pedido do feed vai por UDP** (porta 29799, pacote `linkwant`), e não mais pela API HTTP (`/api/link` saiu;
    `/api/link/info` ficou para o Find). Ele vai na hora, como resposta a cada anúncio do outro (o firewall de lá
    aceita a resposta ao broadcast dele), e a cada 4 s.
  - Os anúncios também vão por unicast a cada obsMix conhecido.
- Com várias redes na mesma máquina (local e ZeroTier), o mesmo obsMix aparece por dois endereços. Cada lado fica
  no endereço em uso enquanto ele responde; sem isso, o envio era refeito o tempo todo.
- Inputs criados pela versão anterior (Caller) passam sozinhos para Rendezvous.
- Testado: selftest `link` (Rendezvous na mesma máquina, 1080p + Bus G, 0 perdidos) e `output`.
- **Não testado** ainda entre duas máquinas.

## Trocar depois e todos os buses (1.0 beta 3)

- O input recebido tem a página **obsMix Link** no ⚙ (`InputSettingsLink.cpp`): Output, Sound e Quality mudam a
  qualquer hora. O input é renomeado ("<obsMix> - Output N - Bus X"), o SRT dele segue, e o pedido novo vai na
  hora. O feed antigo do outro lado para sozinho em 30 s.
- Sound mostra sempre Master e os buses A–G (`LinkManager::fillChoices`). No primeiro teste real só aparecia
  Master, porque a lista vinha só dos buses ligados no outro obsMix. Agora os desligados lá aparecem como
  "(off over there)" e chegam mudos até serem ligados.
- Testado: compila; não testado no app (publicado para o teste de atualização do usuário).
