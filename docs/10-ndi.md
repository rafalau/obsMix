# Etapa 10 — Entrada NDI

Primeira das entradas de rede pedidas (NDI, SRT, OMT). Equivale à entrada **NDI** do programa de referência.

## Como usar

- Requer o **NDI Runtime** instalado na máquina (vem com o NDI Tools — https://ndi.video/tools/ — ou o runtime avulso http://ndi.link/NDIRedistV6). Sem ele o obsMix funciona normalmente; só o item NDI avisa onde baixar.
- **Add Input ▴ → NDI...**: lista as fontes NDI encontradas na rede (atualiza sozinha a cada segundo). Escolha e OK (ou duplo clique). A entrada recebe o nome da fonte: `MAQUINA (Camera 1)` → `Camera 1`.
- **IPs extras**: câmera em outra sub-rede (esta máquina tem Ethernet 192.168.100.x e Wi-Fi 192.168.68.x) ou que não aparece sozinha → digite o IP dela (vários separados por vírgula). Fica salvo.
- **Low Bandwidth**: recebe a versão leve do sinal (rede fraca / muitas câmeras).
- **Tally**: a câmera NDI recebe vermelho quando a entrada está no ar (Output ou overlay) e verde quando está no Preview.
- O áudio da fonte NDI entra no mixer como qualquer entrada (Auto, barramentos, solo...).

## Como funciona (`app/src/Ndi.cpp`)

- Usa os headers oficiais do NDI SDK 6.3 (`app/third_party/ndi`, licença MIT nos headers) e carrega o runtime instalado em tempo de execução (`NDIlib_v6_load`, pasta `NDI_RUNTIME_DIR_V6`) — o obsMix não distribui a biblioteca NDI.
- A descoberta de fontes roda em segundo plano desde a abertura do obsMix (as fontes demoram alguns segundos para aparecer na rede).
- Cada entrada NDI recebe numa **thread própria** (`recv_capture_v3`, espera de 100 ms) — nunca nas threads de vídeo, áudio ou interface. Formato pedido: UYVY (ou BGRA quando a fonte tem transparência), sem campos entrelaçados; áudio float planar até 8 canais.
- **Fluidez**: a recepção passa pelo **frame-sync do NDI** (`NDIlib_framesync`), puxado uma vez por quadro do Output, meio quadro antes de a libobs desenhar. Ver "Frame-sync" abaixo (2026-12-29); o jeito anterior (timecode do remetente na fila da libobs) ficou na história desta doc.
- Se a fonte cair, o NDI reconecta sozinho e a imagem fica no último quadro.

## Testado (2026-11-11)

`--selftest` ganhou 2 verificações: o próprio obsMix envia um sinal NDI de teste (barra se movendo + tom de 1 kHz), acha na rede, recebe como entrada e põe no ar.

- Runtime encontrado: NDI 6.3.2.
- Fonte achada na rede; recebida em 1280×720 a **30,0 fps**, áudio chegando, **0 quadros perdidos** no Output. Conexão levou ~4 s (na troca para o ar a câmera já está conectada desde que a entrada foi criada).
- `--selftest` 10/10 PASS em duas rodadas.
- Janela "Adicionar entrada NDI" conferida na tela.

**Não testado com a câmera NDI real**: na hora do teste nenhuma câmera apareceu na rede (só o sinal de teste). Para conferir: ligar a câmera, Add Input → NDI; se não aparecer, digitar o IP dela em "IPs extras".

## Fluidez — "não está 100% fluido, umas dropadas" (2026-11-11)

Fonte do teste: programa de referência nesta máquina mandando NDI (`programa de referência - Output 1`, 1080p 29,97).

- **Causa**: a primeira versão exibia cada quadro assim que ele chegava (`async_unbuffered` + hora da chegada). Os quadros do programa de referência chegam com intervalo de 30 a 40 ms, quando o normal é 33,4. Quando a chegada cai perto do instante em que o obsMix desenha o quadro do Output, um atraso de poucos ms faz um quadro sair duas vezes e o seguinte ser pulado. A fase muda a cada conexão, então às vezes acontece e às vezes não ("quase imperceptível").
- **Como foi medido**:
  - O sinal NDI de teste ganhou atraso aleatório por quadro (`startTestSender(name, jitterMs)`).
  - `Ndi::startOutputWatch` lê **cada quadro que sai do Output** e decodifica a posição da barra: barra parada = quadro repetido, barra que andou mais de um passo = quadro pulado. Também mede a latência remetente → Output.
  - A primeira tentativa de medir usava `obs_source_get_frame` num `video_tick`. Isso não serve: essa função **retira** o quadro atual da fonte e atrapalha a exibição. Nunca usar para diagnóstico.

| Sinal | Antes (exibe na chegada) | Depois (timecode do remetente) |
|---|---|---|
| sem atraso | 0 repetidos / 0 pulados, latência 19 ms | 0 / 0, latência 50 ms |
| atraso aleatório até 30 ms | **13–20 repetidos e 13–20 pulados a cada 5 s** | 0 / 0 em 4 rodadas, latência 58–113 ms (constante em cada sessão) |

- **Custo**: em torno de 1 quadro a mais de atraso (~30 ms) com rede normal. É o mesmo tipo de compromisso de outros receptores de NDI.
- **No selftest**: verificação nova "NDI: fluido com rede irregular", com o sinal de teste mandado até 20 ms atrasado. Passa com 0 repetidos e 0 pulados.
- **Visto junto, mas é outro problema**: de vez em quando a renderização inteira do obsMix para ~300 ms (~10 quadros em "Drops: render"). Acontece com ou sem NDI e no modo antigo também. Com o programa de referência aberto na mesma máquina, o teste de "áudio sem estalos" falhou em 1 de 4 rodadas também na versão anterior (sem esta mudança) e em 3 de 5 na nova. Sem o programa de referência aberto, passava sempre. A suspeita é disputa de CPU/GPU com o programa de referência, mas a causa não foi achada.

## Frame-sync: atraso que crescia e congelava (2026-12-29)

**Relato** (amigos testando, várias câmeras PTZ NDI, rede cabeada): "começa bem, depois trava, até segundos".

**Causa** (medida): o NDI era exibido pelo timecode do remetente, com o `NetClock` (40 ms à frente da chegada) e a
fila da libobs (modo com buffer). Esse deslocamento **só andava para frente**: cada quadro atrasado pela rede o
empurrava, e ele só voltava ao passar de 400 ms. Uma câmera com relógio um pouco adiantado também o empurrava aos
poucos. O atraso crescia, a fila da libobs enchia (ela joga tudo fora com 30 quadros) e um engasgo de rede virava
um congelamento mais longo que o próprio engasgo. Para o PTZ é o pior caso: o operador mexe e a imagem responde
cada vez mais tarde.

**Como o programa de referência faz** (decompilado, só para comparar): recebe com `recv_capture`, ignora o timecode,
põe os quadros numa fila pequena na ordem de chegada e tira um por quadro do Output; se a fila fica com 2 ou mais
quadros por 5 quadros seguidos, joga um fora. O atraso não cresce, mas pula quadro (as "dropadas" que se veem nele).
Pode também receber num processo à parte.

**O que o obsMix faz agora** (`Ndi.cpp`, `receiveLoop`): o próprio SDK do NDI traz o **frame-sync**, um corretor de
base de tempo: decide com histerese quando repetir ou pular um quadro e reamostra o som para o relógio de quem recebe
(o cabeçalho cita "Video mixing: yes"). É o jeito das ferramentas NDI.
- A thread de cada entrada acorda uma vez por quadro do Output, meio quadro depois do último quadro desenhado pela
  libobs (`obs_get_video_frame_time`), e pede ao frame-sync a imagem daquele instante. Só uma imagem nova vai para a
  libobs (modo sem buffer): uma câmera de 60p num projeto de 30p copia só 30 imagens por segundo.
- O som: pede ao frame-sync as amostras até o próximo quadro, já no relógio do obsMix, e carimba cada pacote onde o
  anterior terminou (sem `NetClock`, sem buffer de áudio).
- Tally e comandos PTZ saem a cada quadro (antes esperavam até 100 ms).
- O `NetClock` continua no OMT e no RTSP.

**Teste** (`OBSMIX_SELFTEST_ONLY=ndi`, `SelfTestNdi.cpp`): o remetente de teste ganhou relógio adiantado
(`clockPpm`) e engasgos (`stallEveryMs`/`stallMs`: segura tudo e entrega de uma vez, como um reenvio TCP).
O `startOutputWatch` passou a medir o maior congelamento e o atraso nos primeiros e nos últimos 3 s.

| Câmera com relógio +2000 ppm, rede segurando 300 ms a cada 8 s, 40 s no ar | Antes | Frame-sync |
|---|---|---|
| Atraso nos primeiros 3 s → últimos 3 s | 87 → **594 ms** | 73 → 91 ms |
| Maior congelamento (o engasgo é ~9 quadros) | 14 quadros | 9 quadros |
| Buffer de áudio | 13 ms | 21 ms |

Rede irregular (quadros até 20 ms atrasados, timecode de áudio ±60 ms), 10 s: 299 quadros, 0 repetidos, 0 pulados,
atraso 77 ms, buffer de áudio 20 ms.

**Não testado**: com as câmeras PTZ NDI de verdade (HX), várias ao mesmo tempo, e no Linux.

**Transporte como o NDI Studio Monitor** (o receptor que o usuário acha o melhor): ele usa a configuração NDI da
máquina (Reliable UDP, o padrão do NDI, melhor para várias câmeras em banda cheia) e tem regra no firewall. O
obsMix forçava só TCP desde 2026-11-24 (sem regra, o firewall jogava fora o UDP). O instalador já cria a regra
"obsMix" (`windows-installer.iss`), então agora (`NdiLoad.cpp`, `firewallAllowsThisProgram`): se uma regra ligada,
de entrada, "permitir", vale para este obsmix.exe (procurada pelo nome da regra do instalador e, se não achar, em
todas as regras: ~15 ms, na thread da descoberta), o obsMix recebe com a configuração da máquina; sem regra, continua
só TCP. O log diz qual. Testado: a cópia de desenvolvimento (regra feita pelo Windows) achou a regra em 15 ms e o
teste `ndi` passou igual. O transporte em si não é exercitado no teste (remetente na mesma máquina).

Visto no Studio Monitor (só textos do executável; o NDI vem compilado dentro dele): modo suave por padrão
("lowest_latency": false), descarte de quadro com limites alto/baixo (histerese, "dropping frame [high:low]"),
aceleração por hardware desligada por padrão, desenho no v-sync do monitor.

## Próximos

- SRT e OMT (pedidos).
- Opção "baixa latência" por entrada (exibir na chegada) se algum uso precisar dos ~30 ms.
- Investigar as paradas de ~300 ms da renderização e o estalo com a máquina carregada (programa de referência aberto).
- Configurações da entrada NDI depois de criada (trocar fonte, Low Bandwidth) — programa de referência Input Settings.
- ~~PTZ das câmeras NDI~~ — feito na etapa 26 (docs/26-ptz.md): VISCA over IP e NDI PTZ.

## Processo preso ao fechar (2026-11-17)

- Sintoma: com uma entrada NDI (câmera NDI HX2), fechar o obsMix deixava o processo `obsmix.exe`
  vivo, sem janela, com 1 thread, impossível de matar ("o processo já está terminando"): a última
  thread ficava presa no kernel. O processo segurava o `obsmix.exe` (o build não conseguia copiar) e
  a porta 8088 da API. Sem entrada NDI (`--demo`) fechava normal.
- Causa: o runtime NDI nunca era finalizado; o processo terminava com trabalho do NDI (rede /
  decodificação do HX) ainda aberto.
- Correção: `Ndi::shutdown()` no fim do `Engine::shutdown()` (depois do `obs_shutdown`, quando todas
  as entradas/saídas NDI já fecharam): destrói a descoberta e chama `NDIlib_destroy`.
- Medido: `--demo` + câmera NDI + PTZ conectado, fechar com a confirmação: processo some em < 2 s
  (3 de 3); antes ficava preso sempre (3 de 3 hoje).

## Áudio NDI enchia o buffer de áudio de todo o obsMix (2026-11-19)

**Sintoma no projeto do usuário:**
- O buffer de áudio da libobs chegava a ~0,9–1 s ("adding ... audio buffering (source: CAMERA 1)"
  nos logs de 17/11).
- Esse buffer é um só para o obsMix inteiro e não diminui até reiniciar.
- Todo o som saía atrasado em relação à imagem, e a troca de vídeo da List sofria (docs/07).

**Causa:**
- O áudio NDI era carimbado com o timecode do **remetente**. A libobs alinha esse relógio ao nosso
  uma vez, no primeiro pacote.
- Depois, um pacote que chega mais tarde que o primeiro chegou (rede), ou um remetente cujos
  timecodes de áudio pulam (a CAMERA 1 pulava ~115 ms por pacote), parece "atrasado". A libobs
  então aumenta o buffer de todos.

**Correção** (`NetClock.hpp`, usado pelo NDI e pelo OMT):
- Áudio e vídeo vão para o **nosso** relógio com **um** deslocamento só: hora do remetente +
  deslocamento, 40 ms à frente da chegada.
  - A libobs guarda um único ajuste de relógio por fonte, para áudio e vídeo juntos.
  - Uma primeira versão (áudio no nosso relógio, vídeo no do remetente) fazia os dois brigarem por
    esse ajuste: numa de 3 rodadas o buffer voltou a 962 ms.
- Se um pacote ficar atrás da chegada (a rede atrasou, ou os relógios das máquinas escorregam um do
  outro), o deslocamento anda. Antes, era a libobs que aumentava o buffer.
- Mais de 400 ms à frente (o remetente reiniciou): volta para a chegada.
- O vídeo continua espaçado pelo timecode do remetente.
- O áudio corre contínuo no tempo do remetente (cada pacote onde o anterior terminou), ignorando
  pulos de até 200 ms do timecode.

**Selftest:**
- O remetente NDI de teste agora manda timecodes de áudio errados em até ±60 ms por pacote
  (`startTestSender(..., audioTimecodeJitterMs)`).
- Verificação nova: "NDI: timecode de áudio irregular não aumenta o buffer de áudio".

| | Antes | Agora (3 rodadas completas, com `NetClock` no NDI e no OMT) |
|---|---|---|
| Buffer no fim do teste NDI | 964 ms (FAIL) | 4 / 3 / 61 ms (PASS) |
| Aumentos de buffer no log | 386 | 0 / 0 / 1 (este do Audio Input de teste) |
| "audio is lagging" | 336 | 0 |

Falhas nessas rodadas, nenhuma de NDI ou OMT:
- "List troca de vídeo... sem estalos" (1 estalo a ~3,1 s), em 2 de 3. É intermitente e já
  aparecia antes destas mudanças.
- "List sem perder quadros" (7), em 1 de 3. Também intermitente.

- A entrada NDI que recebe a própria saída do obsMix também enchia o buffer; corrigida pelo mesmo
  motivo.
- Rodada completa: só falharam o "seek exato" e o "SRT/NDI: sem perder quadros" (7), os dois
  intermitentes e antigos.

**Não testado / atenção:**
- Com a CAMERA 1 do usuário de verdade.
- A sincronia de lábios do NDI não foi medida. O áudio pode ter ficado algumas dezenas de ms
  diferente da imagem (a folga de 40 ms). Conferir de olho e de ouvido.
- O buffer só volta ao normal ao reiniciar o obsMix (é da libobs).

## NDI de outra máquina: só som, tela preta (2026-11-24)

- Sintoma: o obsMix no Linux mandando NDI ("OBSMIXCASTER (obsMix - Output 1)"); no próprio Linux chegava; no
  Windows, só o som, imagem preta.
- Medido com uma sonda (runtime NDI direto, fora do obsMix): em 8 s, **0 quadros de vídeo e 7 blocos de áudio**;
  rede boa (ping < 1 ms, sem perda, 1 Gbps). O remetente manda a mídia por UDP (Reliable UDP / unicast), e o
  firewall do Windows descarta UDP de entrada para programa sem regra: o obsmix.exe não tem regra (as NDI
  Tools têm, por isso funcionam), e a rede estava como Pública. Com a mesma sonda só em TCP: 1920x1080 UYVY
  29,97, vídeo e áudio normais.
- Correção (`Ndi.cpp`, `receiveOverTcp`): no Windows, antes de carregar o runtime, o obsMix copia a
  configuração NDI da máquina (`%ProgramData%\NDI\ndi-config.v1.json`: grupos e IPs extras mantidos) para
  `%APPDATA%\obsMix\obsMix\ndi\` com a recepção RUDP / unicast / multicast desligada e TCP ligado, e aponta
  `NDI_CONFIG_DIR` para ela (só o processo do obsMix). A conexão TCP sai daqui: não precisa de regra no
  firewall. Um `NDI_CONFIG_DIR` já definido é respeitado. Envio NDI não muda.
- Testado: no app do usuário, a entrada do OBSMIXCASTER passou a mostrar a imagem; selftest com NDI todo PASS.
- Não testado: rede muito carregada (o TCP do NDI é um pouco mais pesado que o RUDP, irrelevante em rede local
  gigabit); câmeras NDI|HX continuam funcionando (vistas no log do usuário).
