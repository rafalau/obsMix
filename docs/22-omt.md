# 22 — OMT (Open Media Transport): entrada e saída

## O que é

O OMT (https://www.openmediatransport.org, antigo omt.video) é o protocolo **aberto** de vídeo em rede local que o
programa de referência também usa. Parece com o NDI, mas é livre:

- **Licença**: MIT, "royalty and patent free".
- **Transporte**: só TCP, portas 6400–6600 (um sender por porta).
- **Descoberta**: DNS-SD (`_omt._tcp`, porta UDP 5353), ou um Discovery Server opcional (TCP 6399).
- **Codec**: VMX (intra-frame, 4:2:2:4, até 10 bits). Banda alta: 1080p60 ~260 Mbps em High, menos em Medium/Low.

No programa de referência (Settings → Outputs / NDI / OMT / SRT) cada Output tem um botão **OMT** On/Off, e o Add Input é
**"NDI / OMT / Desktop Capture"**, com filtros NDI e OMT.

## Como ficou no obsMix

- **Biblioteca** (`app/third_party/omt`, ver `README.md`):
  - `libomt` + o codec `libvmx` do release oficial v1.0.0.19 (Windows x64), mais o `libomt.h` e a licença MIT.
  - O CMake copia as DLLs para junto do `obsmix.exe`.
  - **Carregada em tempo de execução** (`Omt.cpp`, `LoadLibraryEx`/`dlopen`): sem ela, o app abre normalmente e só o
    OMT fica indisponível. Por isso o `#pragma comment(lib, "libomt.lib")` do header foi tirado.
  - No Linux, `libomt.so`/`libvmx.so` precisam ser compilados das fontes (libomt usa .NET Native AOT). O código já
    procura `libomt.so`.
- **Entrada OMT** (fonte `obsmix_omt`, `Omt.cpp`): como a NDI.
  - Recebe numa thread própria (`omt_receive` com timeout de 100 ms), em UYVY, ou BGRA quando o sender tem alpha.
  - Áudio FPA1 (float planar) direto para o mixer.
  - Mostra os quadros no relógio do sender (timestamps em 100 ns); se eles não avançam, passa a mostrar na chegada.
  - Manda **tally** de volta (no ar / no Preview).
  - A descoberta (`omt_discovery_getaddresses`) roda numa thread própria a cada 1 s; a lista é lida sem esperar.
  - Salva no projeto como `"omt"` (`omt_name`).
- **Add Input → "NDI / OMT"**:
  - Botões **NDI** e **OMT** (filtros, os dois ligados) e as fontes das duas redes, por máquina.
  - Cada quadro tem o selo NDI ou OMT. As miniaturas ao vivo continuam só no NDI; o OMT mostra o ícone de monitor.
  - Duplo clique adiciona.
- **Saída OMT** por Output (Settings → **Outputs / NDI / OMT / SRT**, coluna OMT):
  - Fonte "obsMix - Output N", aparece como "MÁQUINA (obsMix - Output N)", com o vídeo do Output e o Master.
  - O `NdiOutput` virou **`NetSender`**, que manda por NDI ou OMT: a mesma saída raw do libobs (NV12 sem conversão,
    buffers já alocados, thread própria). O OMT comprime (VMX) nessa thread, nunca nas threads de vídeo e áudio.
  - Usa os timestamps do libobs, então áudio e vídeo ficam juntos.
  - Qualidade Default: o receptor sugere, e o sender usa a maior sugestão.
- **Não feito**:
  - escolher a qualidade OMT por Output (Low/Medium/High);
  - Discovery Server;
  - miniaturas ao vivo das fontes OMT no Add Input;
  - alpha na saída;
  - "Cameras / Audio Inputs" por OMT.

## Testado

- **`--selftest`** (66 verificações; numa das rodadas todas PASS, na outra falhou só a "audio sem estalos",
  intermitente):
  - "OMT: a saída chega a uma entrada OMT": o Output 1 por OMT, recebido por um input OMT do próprio app, deu 241
    quadros de vídeo e 332 blocos de áudio;
  - "472 frames in, 472 sent; 692 audio blocks sent, 0 dropped";
  - a descoberta achou também "programa de referência - Output 1" (o OMT do programa de referência).
- **Na tela**:
  - Add Input → NDI / OMT mostrou "programa de referência - Output 1" duas vezes (selos NDI e OMT);
  - o duplo clique no OMT criou o input 8 com o Program do programa de referência, com imagem e canal de áudio no mixer (log:
    "receiving 'RAFA-NEO-261026 (programa de referência - Output 1)'");
  - a coluna OMT apareceu em Settings → Outputs.
- **Não testado**:
  - a nossa saída OMT recebida no programa de referência (não mexi no preset dele);
  - uso de CPU do VMX em 1080p60 por várias saídas;
  - OMT entre máquinas diferentes.

## Entrada OMT: mesmo cuidado de relógio do NDI (2026-11-19)

- A entrada OMT que recebe a saída do obsMix também levava o buffer de áudio da libobs a ~966 ms,
  numa de 3 rodadas do selftest ("adding ... audio buffering (source: obsMix - Output 1)",
  `obsmix_omt`).
- Agora usa o mesmo `NetClock` do NDI (`NetClock.hpp`, docs/10):
  - áudio e vídeo no relógio desta máquina com um deslocamento só, 40 ms à frente da chegada;
  - o deslocamento anda quando um quadro chega atrasado;
  - o áudio é contínuo.

## Linux

O OMT ficou fora da versão Linux (2026-11-27, decisão do usuário): não há libomt pronta para Linux (é .NET
Native AOT). `Omt::Supported` é falso fora do Windows; a interface mostra só NDI.

## Relógio que não acumula atraso (2026-12-29)

O `NetClock` deixou de só andar para frente: segue o menor atraso dos últimos segundos, sobe e desce devagar, e na
reconexão começa do zero. Detalhes e números em docs/28 ("Relógio que não acumula atraso").
