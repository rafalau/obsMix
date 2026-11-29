# 34 — Saída RTSP (servidor RTSP próprio)

Pedido do usuário (2026-11-29): na tela de Outputs, em vez do OMT (fora da versão Linux), uma saída **RTSP** para
puxar o Output em outros programas. Igual à câmera IP por RTSP (docs/28): imagem boa, quase sem atraso e codificada
na GPU.

## Como usar

- **Settings → Outputs / NDI / OMT / SRT / RTSP**: botão **RTSP** On/Off em cada um dos 4 Outputs.
- A engrenagem do Output tem a página **RTSP Settings**:
  - Enable RTSP;
  - Quality: H.264 de 1,5 a 10 Mbps; o padrão é 8 Mbps com AAC de 384 kbps;
  - Port (vale para todos os Outputs; padrão **8554**);
  - o endereço do Output.
- Endereço: `rtsp://<IP do computador>:8554/output1` … `/output4`. `rtsp://IP:8554/` sozinho é o Output 1.
- Os endereços completos, com o IP da rede e quantos receptores há em cada Output, aparecem embaixo da tabela.
- Recebe quantos receptores a rede aguentar (VLC, ffplay, outro obsMix como câmera IP, programas de produção...),
  por **UDP ou TCP**, o que o receptor pedir.

## Como funciona (`RtspServer.*`, `RtspOutput.*`)

- **Servidor próprio** (`RtspServer`):
  - roda numa thread própria (Qt Network: TCP para o RTSP, UDP para o RTP);
  - atende OPTIONS / DESCRIBE / SETUP / PLAY / PAUSE / GET_PARAMETER / TEARDOWN;
  - o SDP leva o SPS/PPS do H.264 e a configuração do AAC.
- **Mídia**:
  - H.264 em RTP (RFC 6184: NAL inteira ou FU-A em pedaços de 1400 bytes);
  - AAC em RTP (RFC 3640, AAC-hbr);
  - o pacote do encoder vai como está, sem remux;
  - **RTCP Sender Report** de cada trilha a cada segundo, e um logo antes do primeiro quadro de cada receptor:
    o receptor alinha som e imagem.
- **Receptores**:
  - quem entra começa no **próximo quadro-chave** (um por segundo);
  - um receptor TCP que não dá conta (mais de 6 MB parados para sair) pula para o próximo quadro-chave em vez de
    acumular atraso.
- **Encoder** (`RtspOutput`):
  - um por Output, criado e ligado numa thread própria;
  - NVENC (`obs_nvenc_h264_tex`, a textura vai direto da GPU) com tune `ll`, preset p4, **sem lookahead e sem
    B-frames** (os dois são atraso), CBR, quadro-chave a cada 1 s, cabeçalhos repetidos;
  - sem NVENC, x264 `veryfast` + `zerolatency`.
- **Cabeçalhos**: a NVENC com cabeçalhos repetidos não entrega SPS/PPS na partida (extra data vazia). O stream
  entra no servidor no primeiro quadro-chave, com os cabeçalhos tirados dele.
- **Output de view**: um Output que mostra Preview, MultiView ou um input usa a view dele (docs/21), como o NDI e o SRT.

## Atraso (medido 2026-11-29)

- **Como medi**:
  - um corte pela API entre duas entradas de brilho bem diferente;
  - um receptor mínimo em C (libavformat com `nobuffer`, `low_delay`, 1 thread) marca quando o brilho muda.
  - O ffmpeg de linha de comando não serve para medir: as filas internas dele somam centenas de ms.
- **Encontrado**:
  - a NVENC liga o **lookahead** (8 quadros) por padrão e segura uns 14 quadros: o pacote saía 235 ms depois do
    quadro;
  - o código ainda usava o nome errado da opção de preset (`preset2`), que a NVENC ignora;
  - corrigido com `lookahead` desligado e `preset`.
  - O mesmo valia para o **retorno da Video Call**, que entregava a imagem ~235 ms atrás do som, e para a **saída
    SRT** (com B-frames também): as duas foram corrigidas.
- **Resultado**:
  - do corte à imagem no receptor: **~290 ms → 115–150 ms** (UDP e TCP iguais);
  - o pacote sai ~100 ms depois do quadro, porque o vídeo espera o áudio na intercalação da saída. O áudio da libobs
    chega ~99 ms depois do carimbo de tempo (mixagem + AAC).
  - Com x264 o vídeo sozinho sai em ~20 ms.
- **UDP × TCP**:
  - por UDP, os quadros grandes logo depois de um corte podem perder pacotes quando o buffer de recepção do
    receptor é pequeno (Linux: 212 KB por padrão) e ele decodifica na mesma thread em que lê;
  - **TCP não perde nada e tem o mesmo atraso: recomendado.** A entrada RTSP do obsMix já usa TCP por padrão.

## Testado

- Selftest (seção 9i), na porta 18554 (a do usuário não muda):
  - o Output 1 volta para o próprio obsMix por duas entradas RTSP (`obsmix_rtsp`), uma por TCP e uma por UDP;
  - as duas recebem imagem 1920x1080 e som ao mesmo tempo, 133 quadros em 4,5 s (30 fps, nenhum perdido);
  - o servidor conta 2 receptores.
- ffprobe (externo) lê H.264 High 1920x1080 60 fps + AAC LC 48 kHz estéreo do projeto do usuário (cópia).
- Não testado:
  - receptores de outros programas (VLC, programas de produção) e outra máquina na rede;
  - Windows (o código é Qt Network, sem nada só do Linux).
