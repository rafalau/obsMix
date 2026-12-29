# 28 — Câmera IP por RTSP e busca de câmeras (ONVIF)

Pedido (2026-11-19): ligar câmeras IP por RTSP praticamente sem atraso e com qualidade máxima.
Primeiro foi feito com um plugin RTSP de terceiros (binário fechado, só Windows). Em 2026-11-24 ele foi
**trocado por uma fonte própria** (`obsmix_rtsp`), que roda no Windows e no Linux, e passou a trazer
também o **som** da câmera.

## Como está feito

- **Fonte** `obsmix_rtsp` (`RtspSource.cpp/.hpp`), com o FFmpeg que o obsMix já usa (avformat/avcodec):
  - cada entrada recebe e decodifica **numa thread própria** (`obsmix-rtsp-recv`), nunca nas threads de
    vídeo, áudio ou interface;
  - **baixo atraso**: `fflags nobuffer`, `flags low_delay`, `max_delay` 100 ms, sem fila de reordenação,
    decodificador com `LOW_DELAY` e threads por fatia (threads por quadro seguram quadros) — opção "Low delay";
  - **movimento fluido** (2026-11-24, Linux): os quadros vão para a fila da libobs e aparecem no tempo da
    câmera (`NetClock`, ~40 ms à frente da chegada), como no NDI. Antes, mostrados assim que chegavam
    (`obs_source_set_async_unbuffered`), o tremor da rede fazia o movimento tropeçar (dois quadros num ciclo,
    nenhum no seguinte);
  - **decodificação na placa**: "Automatic" tenta D3D11VA e depois DXVA2 no Windows, NVDEC (CUDA, placas NVIDIA) e depois
    VA-API no Linux
    (VideoToolbox no Mac); se nenhuma serve, CPU. O log diz qual foi usado;
  - **som**: AAC/PCM/etc. decodificado e entregue à libobs no formato dele (a libobs converte); vira um
    canal no Audio Mixer. "Camera sound" desligado = `obsmix_no_audio`, sem canal e sem decodificar;
  - **tempo**: o tempo da câmera (pts) passa para o relógio local pelo `NetClock`, o mesmo de NDI/OMT,
    para não fazer a libobs aumentar o buffer de áudio de todo o obsMix;
  - antes do primeiro quadro-chave nada é mostrado (evita a mancha cinza); quadros com erro não aparecem.
- **Reconexão sozinha**: sem imagem nem som por 5 s, ou erro do FFmpeg, fecha e conecta de novo (0,5 s
  depois de uma queda; falhas seguidas esperam 1, 2… até 5 s). O prazo só anda quando chega mídia de
  verdade: depois de interrompido, o FFmpeg ainda devolve pacotes que tinha guardado, e eles não contam.
  "Keep the last picture while reconnecting" mantém a última imagem; desligado, a imagem some.
- **Reset** do input (clique direito) = conectar de novo na hora (`Rtsp::reconnect`).
- **Configurações** (salvas no preset): `rtsp_host`, `rtsp_port`, `rtsp_stream`, `rtsp_user`, `rtsp_pass`,
  `rtsp_protocol` (tcp/udp/auto), `hw_decode` (auto/d3d11va/dxva2/cuda/vaapi/cpu), `unbuffered`,
  `freeze_on_disconnect`, `obsmix_no_audio`. São os mesmos nomes do plugin antigo: presets antigos abrem.
- **Add Input > IP Camera (RTSP)** (`AddInputRtsp.cpp`): Find cameras, lista (câmera · perfil), IP/porta,
  stream (/1, /2, /stream1, /stream2 ou digitado), usuário/senha, protocolo, decodificador (só os da
  plataforma), "No buffer", "Keep the last picture while reconnecting", "Camera sound", nome.
- **Busca** (`Onvif.cpp`): ONVIF, serve para qualquer marca: WS-Discovery em cada interface IPv4, depois
  GetDeviceInformation (nome), GetCapabilities (Media), GetProfiles e GetStreamUri. Usuário/senha vão
  como WS-Security UsernameToken quando a câmera pede. Tudo assíncrono na rede do Qt; nada bloqueia.

## Teste automático

`scripts/rtsp-test-server.py <ffmpeg> [porta]` é um servidor RTSP de teste (só UDP): no PLAY, o ffmpeg
manda barras de teste 1080p30 H.264 e um tom de 440 Hz AAC para o cliente. Num caminho com "drop", ele
para de mandar 3 s depois do PLAY sem fechar a sessão (como um cabo puxado), uma conexão sim, outra não.

```
python scripts/rtsp-test-server.py obs-studio/.deps/obs-deps-*/bin/ffmpeg.exe 8554
OBSMIX_SELFTEST_RTSP=127.0.0.1:8554/test obsmix.exe --selftest <vídeo1> <vídeo2>
```

Sem a variável, o selftest mostra `SKIP RTSP`. Verificações (`SelfTestRtsp.cpp`): imagem e som chegam; a
imagem é a das barras (cores); Reset reconecta; remover o input não espera a rede; a câmera cai sem
fechar e volta sozinha.

## Testado (2026-11-24, Windows)

- Selftest com o servidor de teste: **119 PASS**, MIDI SKIP. Conectado em ~120 ms, 1920x1080 H.264
  decodificado na placa (D3D11VA), AAC 48 kHz estéreo. Queda: percebida em 5 s, reconectado 0,65 s depois.
  Remover o input: 3 ms.
- O plugin antigo saiu do projeto e da pasta `obs-plugins` do build; o log não o carrega mais.

## Não testado / limites

- **Câmera real**: a PTZ de rede (192.168.1.4) estava desligada; testar `/stream1` com ela (TCP).
- Transporte **TCP**: o servidor de teste só faz UDP ("auto" = UDP; TCP só com a câmera real).
- Atraso ponta a ponta não medido.
- Câmeras com senha (RTSP com usuário, ONVIF com UsernameToken) não testadas.
- Formatos de imagem: NV12, I420, I422, I444, YUY2, UYVY, P010, BGRA. Outros são avisados no log uma vez
  e não aparecem (câmeras mandam 4:2:0, que está coberto).
- **Linux**: VA-API escrito mas não testado (docs/31).

## Relógio que não acumula atraso (2026-12-29)

O `NetClock` (tempo da câmera → relógio local, usado pelo RTSP e pelo OMT) tinha o mesmo defeito achado no NDI
(docs/10): o deslocamento **só andava para frente**. Cada quadro atrasado pela rede o empurrava, e ele só voltava ao
passar de 400 ms. Simulado com o código antigo (10 min, câmera com relógio 2000 ppm diferente, rede segurando 300 ms a
cada 8 s): o atraso ia para **~340 ms já no primeiro minuto** e ficava lá. Com rede boa, 69 ms.

Agora (`NetClock.hpp`):
- O deslocamento segue o **menor atraso visto nos últimos 2–4 s** (chegada − tempo da câmera, do vídeo e do som; vale
  o maior dos dois) mais 40 ms de folga. Um quadro que a rede segurou não o move: a imagem para enquanto a rede segura
  e volta com o mesmo atraso.
- Relógio da câmera adiantado ou atrasado: ele acompanha devagar (sobe até 40 ms/s, desce até 10 ms/s, parado dentro
  de ±8 ms), então o atraso é o mesmo o show inteiro. Mais de 500 ms fora: pula.
- Nos primeiros 2 s de cada conexão vai direto ao ponto certo (o vídeo chega depois do som: quadro-chave,
  decodificador).
- Um fluxo cujo próprio tempo pula (o RTCP da câmera alinhando os fluxos alguns segundos depois de conectar) é
  emendado: a imagem não congela esperando o tempo novo.
- Quando o deslocamento pula, a libobs recebe `obs_source_resync_async_media` (linha do tempo nova); antes, um salto
  para frente segurava a imagem ("the next picture is held, 381 ms ahead", visto no Reset do teste RTSP).

**Teste** `OBSMIX_SELFTEST_ONLY=netclock` (`SelfTestNetClock.cpp`, também no selftest completo): 10 minutos simulados
por caso, calculados na hora.

| 10 min simulados | Atraso 1º minuto → último |
|---|---|
| Relógio da câmera +2000 ppm, rede segurando 300 ms a cada 8 s | 69,2 → 69,3 ms (antes ~340 ms) |
| Relógio da câmera −2000 ppm, mesmos engasgos | 47,9 → 47,2 ms (antes ~320 ms) |
| Relógio certo, só jitter | 68,0 → 68,0 ms |
| Tempo da câmera pula 5 s no meio | 68,0 → 68,0 ms, sem congelar |

Nenhum quadro atrasado fora dos engasgos, nunca volta no tempo. RTSP de verdade (servidor de teste): 5/5.

**Som e imagem de fontes diferentes** (imagem de uma PTZ por RTSP, som de uma interface de áudio): o som chega antes,
porque a câmera codifica e a rede/decodificação atrasam a imagem. Ajuste: Audio Settings da interface › **Delay**
(ms). Com o atraso agora constante, o valor acertado vale o show todo. A sincronia de áudio e vídeo dentro de uma
mesma entrada RTSP/OMT não foi medida (o som continua "colado" pela libobs; sem reamostragem).

**Não testado**: câmera PTZ RTSP de verdade, OMT de outra máquina.
