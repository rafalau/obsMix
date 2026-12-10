# 21 — 4 Outputs e MultiView

## Como é no programa de referência (visto no programa de referência em 2026-11-13; guia p. 33–35, 163)

- **Settings → Outputs / NDI / OMT / SRT**:
  - Fullscreen 1 e 2 com Source (MultiView, Output...).
  - **Output 1–4**, cada um com:
    - Source: Output, Preview, MultiView ou InputN;
    - NDI / OMT / SRT On/Off;
    - engrenagem;
    - Overlays;
    - Description: Output 1 "Record / Stream / External", os outros "External 2–4".
- **MultiView Layout**:
  - MultiView 1 e 2;
  - 4 desenhos de layout (Preview/Program em cima e 8 ou mais inputs embaixo, só Preview/Program, um só) e "Legacy";
  - **Customise Layout**, que escolhe o input de cada quadro.

## Como ficou no obsMix

- **4 Outputs** (`EngineNetwork.cpp`, `NetOutputs.hpp`, `SettingsOutputs.cpp`):
  - O Output 1 é sempre o Output (Program).
  - **Gravação de qualquer Output** (2026-12-08): ⚙ ao lado de Record > **Record** escolhe um dos 4, com o que cada um
    mostra agora. O som é sempre o Master. O arquivo de um Output 2–4 leva "Output N" no nome. Trocar entre Preview,
    MultiView e inputs no meio da gravação não a interrompe; trocar de ou para o Program só vale quando ela para.
    Uma gravação por vez. Teste: `OBSMIX_SELFTEST_ONLY=output`.
  - **Saída limpa: Overlays por saída** (2026-12-08): coluna Overlays em Settings > Outputs, nos Fullscreen 1 e 2 e nos
    Outputs 2–4, quando a fonte é Output (Preview, MultiView e inputs saem sem overlays). O menu marca Overlay 1–8,
    Turn All On e Turn All Off, e fica aberto enquanto se marca. O Output 1 leva sempre todos. Vale para tudo que
    sai daquele Output: NDI, OMT, SRT, RTSP, gravação, transmissão (em pé também) e retorno da chamada.
    Por dentro é a fonte `obsmix_clean_feed` (`CleanFeed.*`), que desenha os canais principais da libobs (o que está no
    ar com a transição, os overlays marcados, o FTB), sempre em dia com o Program. Mudar de "todos" para "alguns"
    troca o vídeo do Output: uma transmissão dele para, e uma gravação segura a mudança até terminar.
    Testado por gravação do Output 3; o Fullscreen sem overlays não foi testado numa segunda tela.
  - Os Outputs 2–4 podem ser **Output**, **Preview**, **MultiView** ou **Input N** (pelo número).
  - Cada um tem NDI ("obsMix - Output N") e SRT com configurações próprias (porta padrão 9001–9004), e sempre leva
    o áudio Master.
- **View só quando usada**:
  - Um Output que mostra outra coisa que não o Program ganha uma **view** da libobs (`obs_view_add2`), criada só
    enquanto NDI ou SRT dele está ligado: sem saída, nada é renderizado a mais.
  - A view segue o switcher (`syncOutputSources`, chamado em `stateChanged` e `inputsChanged`): o Preview muda, uma
    entrada é removida.
- **Saída NDI ligada à view**:
  - A saída NDI agora é uma *output* do libobs (`obsmix_ndi_output`, raw, ligada ao vídeo do Output com
    `obs_output_set_media`).
  - Isso é obrigatório: a libobs só renderiza uma view quando uma output usa o vídeo dela (`raw_active`). Uma
    função de retorno direta no vídeo da view não recebe nada.
- **O SRT** codifica o vídeo do Output dele (Program ou view).
- **Configurações**:
  - Salvas no QSettings (`netOutputs/outputs`, `fullscreen`, `multiview`).
  - O formato antigo (só o Output 1: chaves `ndi`/`srt`/`srtSettings`) é lido e convertido.
- **MultiView** (`Multiview.cpp`, fonte `obsmix_multiview`, do tamanho do Output):
  - **Layouts**:
    - Preview + Output e 8 inputs (4×2);
    - Preview + Output e 18 inputs (6×3);
    - só Preview + Output;
    - só Output.
  - **Customise Layout**: o input (número) de cada quadro, ou None; "In Order" volta a 1, 2, 3...
  - **Molduras**:
    - Preview verde, Output vermelho;
    - nos inputs, vermelha quando está no ar (inclusive por overlay ou layer) e verde quando está no Preview;
    - cinza nos outros.
  - **Nomes**: "N  nome" numa faixa escura embaixo de cada quadro (na List, o item atual).
  - **Desenho**:
    - Na thread gráfica, direto das fontes.
    - O Output é a imagem que o Program **já fez** naquele quadro (`obs_get_main_texture`): nada é renderizado
      duas vezes.
    - Os nomes são pintados numa imagem em uma **thread de trabalho**, só quando mudam, e enviados à GPU uma vez.
  - **Onde aparece**: num Output (2–4) por NDI ou SRT, e no **Fullscreen**. Settings → Fullscreen: Output ou
    MultiView; vale ao abrir o Fullscreen.
- **Não feito**:
  - Overlays por output (clean feed);
  - Fullscreen 2;
  - MultiView 2;
  - Preview no Fullscreen;
  - OMT;
  - escolher o áudio por output;
  - clicar num quadro do MultiView para mandar ao Preview.

## Fullscreen como no programa de referência (2026-11-13)

- **No programa de referência**: a seta ao lado do Fullscreen abre **"Display 1 ▸"**, que lista o que mandar para a tela (Output,
  Preview, MultiView, MultiView2, Replay, Mix1, Input1…), com o atual marcado. O monitor fica em Settings → Display.
- **No obsMix agora**:
  - A seta abre "Display 1 ▸" com **Output, Preview, MultiView e Input N (nome)**. O monitor saiu desse menu: fica
    só em Settings → Display.
  - A escolha vale na hora, mesmo com o Fullscreen aberto (`ObsDisplay` em modo Program mostra a fonte dada, ou o
    Output se não houver).
  - O Fullscreen em Preview acompanha o switcher.
  - A mesma escolha aparece na linha Fullscreen de Settings → Outputs, e fica salva (`netOutputs/fullscreen`,
    `fullscreenInput`).
  - Com o Fullscreen ligado, **o botão inteiro fica verde, com a seta**.
- **Testado na tela**:
  - o menu igual ao do programa de referência;
  - Input 3 Azul → Fullscreen mostrou o azul, com o botão e a seta verdes;
  - com o Fullscreen aberto, trocar para MultiView mudou na hora;
  - desligado, o botão voltou à cor normal.

## Fullscreen 1 e 2 (2026-11-13)

- Para máquinas com mais monitores (Program num, MultiView noutro):
  - **Settings → Display**: botões **Fullscreen 1 | Fullscreen 2**, cada um com o seu monitor
    (`fullscreen/screen`, `fullscreen2/screen`). O 1 tem "Automatic" (segundo monitor, se houver); o 2 tem "None"
    (desligado, o padrão).
  - **Seta do Fullscreen**: **Display 1 ▸** e, quando o Fullscreen 2 tem monitor, **Display 2 ▸**, cada um com Output,
    Preview, MultiView e os inputs.
  - **Settings → Outputs**: as linhas "1 Fullscreen" e "2 Fullscreen" (Description Display 1 / Display 2).
  - **Padrão**: Fullscreen 1 = Output, Fullscreen 2 = MultiView.
  - **O botão Fullscreen** abre todos os que têm monitor, e fecha todos. Fica verde enquanto algum está aberto. O
    triplo clique numa tela fecha só aquela.
- **Testado na tela**:
  - os botões Fullscreen 1/2 e a lista de monitores (None, 1: notebook, 2: ARZOPA);
  - Fullscreen 2 no monitor 1: os dois abriram juntos (Fullscreen 2 com o MultiView no notebook, Fullscreen 1 no
    ARZOPA), e a seta mostrou Display 1 e Display 2;
  - o triplo clique fechou só o 2, e o botão continuou verde;
  - o botão fechou o 1 e voltou ao normal.
  - Depois do teste, o Fullscreen 2 voltou a None.

## Testado

- **Na tela**:
  - A página nova mostra o Fullscreen (Source), os 4 Outputs (o 1 travado no Output; o 2 Preview, o 3 MultiView e o 4
    Input 1, por padrão), NDI/SRT/engrenagem, os 4 desenhos de layout e o Customise Layout.
  - Fullscreen = MultiView no monitor 2 (vertical, com faixas pretas):
    - Preview "1 Vermelho" com moldura verde e o Output preto com moldura vermelha;
    - os inputs 1–7 com nomes e imagens.
  - Depois do Cut, o Output mostrou o vermelho e o tile 1 ganhou a moldura vermelha.
- **`--selftest`** (65 verificações, todas PASS):
  - o Output 2 com o MultiView sai por NDI (241 quadros recebidos);
  - o MultiView renderizado tem verde à esquerda e vermelho à direita;
  - SRT e NDI do Output 1 continuam passando;
  - nenhum quadro perdido;
  - no fim, as saídas voltam a desligadas.
- **Não testado**:
  - Customise Layout na tela;
  - layout de 18;
  - Output por Input N ou Preview recebido em outro programa;
  - custo de GPU com as 4 views ligadas ao mesmo tempo.

## Streaming: 3 canais, cada um com a sua saída (2026-11-17)

O programa de referência tem 5 destinos; o usuário pediu 3.

**Configuração** (⚙ ao lado de Stream), abas Stream 1/2/3, cada uma com:
- liga com o botão Stream;
- nome (ex.: YouTube, Instagram), URL e chave;
- **saída** (Output 1 = Program, Output 2–4);
- **resolução** (igual à da saída, 1920×1080, 1600×900, 1280×720, 960×540, 854×480);
- bitrate de vídeo e de áudio.

O canal 1 continua com as chaves antigas do registro (`stream/...`); os outros usam `stream2/...` e
`stream3/...`.

**Uso:**
- O botão Stream liga todos os canais ativados e configurados, e desliga todos.
- A seta tem Start/Stop de cada canal e "Streaming Settings...".
- Com qualquer canal no ar, o grupo Stream fica vermelho e a barra mostra STREAM.

**Motor** (`EngineOutputs.cpp`):
- Cada canal tem a sua saída RTMP, o seu serviço e os seus encoders.
- Encoder NVENC (GPU) quando existe; senão x264. Se a resolução for outra, a mudança de tamanho
  também é feita na GPU (`gpu_scale_type`).
- Saída 2–4: a view daquela saída fica renderizando enquanto um canal a usa
  (`streamUsesOutput`, em `applyNetOutputs`).
- Se o operador trocar a fonte daquela saída no Settings, o canal que a usa é parado antes de a view
  ser refeita (`releaseStreamsOn`); senão o encoder ficaria ligado a uma view destruída.
- Ao parar, os encoders são soltos 3 s depois (`obs_output_stop` termina a conexão com calma).

**Testado:**
- Receptor RTMP local (ffmpeg `-listen`), canal 3 → Output 2 em 1280×720.
- Chegou H.264 1280×720 + AAC, pelo NVENC. A imagem era o MultiView, que é o que o Output 2 do
  usuário mostra.
- O grupo Stream ficou vermelho.
- Selftest 85/85.

**Não testado:**
- dois ou três canais ao mesmo tempo;
- plataformas reais (YouTube, Instagram). O Instagram pede RTMPS e chave nova a cada live;
  `rtmp_output` aceita `rtmps://`;
- o vertical (1080×1920) não está na lista: escalar uma saída horizontal distorceria. Para vertical,
  a própria saída precisaria ser vertical.

### Streaming em pé (Instagram), 2026-11-17

- Novas resoluções: **1080×1920** e **720×1280**, "vertical (Instagram, sides cut)".
- Não estica: a fonte `obsmix_portrait` (`PortraitSource.cpp`) faz a saída ocupar a altura toda,
  centralizada, e corta as laterais.
- Mostra o Program (a imagem principal, com overlays) ou o que o Output 2–4 mostra. Segue as
  mudanças, por exemplo quando o Preview muda.
- O canal em pé tem a sua própria view, no tamanho vertical, e o encoder fica nela (NVENC).
- Testado com o receptor local: Output 2 (MultiView) e Output 1 (Program) chegaram em H.264
  1080×1920, com o centro da imagem e a proporção certa. Selftest 85/85.

- Menu da seta: "Start" de um canal só fica habilitado com a configuração completa (URL `rtmp://`
  ou `rtmps://` com endereço, e chave preenchida; `StreamSettings::configured`). Itens
  desabilitados de qualquer menu ficam cinza (`Theme.hpp`). Testado: Stream 1 (configurado)
  habilitado, Stream 2 e 3 cinza.

## Streaming Settings mais claro (2026-11-23)

- "Streaming está um pouco confuso; melhore o layout e nas abas 2 e 3 coloque algo para ativar e desativar." Cada
  aba (Stream 1–3) tem no topo um interruptor **ON / OFF**: desligado, só o interruptor e a explicação ("o botão
  Stream deixa este de lado"); ligado, aparecem os campos. Estado na própria aba: "● Nome" (pronto), "● Nome
  (incomplete)" (ligado sem URL / chave, aviso em âmbar), "Nome · off". Stream 1 como estava; 2 e 3 só aparecem
  ligados se já estavam configurados.
- Campos em dois grupos: **Destination** (Service — YouTube / Facebook / Twitch preenchem a URL; reconhece o serviço
  pelo site da URL —, Name, URL, Stream key com Show) e **Picture & quality** (Output, Resolution, Video, Audio).
- `MainWindowStreamSettings.cpp` (saiu do `MainWindowOutputs.cpp`).
- Testado no `--demo` com as configurações reais do usuário (aberto e cancelado; conferido que nada mudou no
  registro): aba 1 ligada reconheceu YouTube; aba 2 desligada sem campos; ligada mostra os campos e "(incomplete)".
  Não testado: salvar e transmitir com 2 ou 3 streams ligados.

## Streaming: confirmar para parar, conexão caída em laranja, Stream Log (2026-11-23)

- "Deve ter um confirm para encerrar; se perder a conexão deve mudar de cor e ter log para saber que está com algum
  erro." Agora:
  - **Parar pede confirmação** ("Stop streaming?" com os que estão no ar), no botão Stream e no Stop de cada um na
    setinha.
  - **Estado de cada stream** pelos sinais da saída da libobs (`start`, `reconnect`, `reconnect_success`, `stop`
    com o código; `EngineStreamHealth.cpp`): no ar → **caiu e reconectando** (botão Stream, engrenagem e setinha
    em **laranja piscando**; a libobs tenta 20 vezes a cada 2 s) → **voltou** (vermelho de novo) ou **parou por
    erro** (laranja fixo até iniciar de novo ou "Clear stream errors"). O motivo em palavras: URL errada, não
    conectou (internet / firewall / URL), chave recusada, conexão caiu e não voltou, formato, encoder.
  - **Avisos na tela** (Toast) na queda, na volta e no erro; **Stream Log...** na setinha (hora, stream, o que houve;
    também no log do app como `[obsMix stream]`); a setinha mostra o estado de cada um ("(live)",
    "(reconnecting...)", "(stopped: motivo)").
- Testado no `--demo` com o Stream 3 apontado para um servidor RTMP local (ffmpeg `-listen 1`; configuração do
  usuário guardada e devolvida): sem servidor → "STOPPED - could not connect…" e laranja; com servidor → no ar;
  servidor derrubado → laranja piscando (amostras alternando), "connection lost", "still reconnecting"; servidor
  de volta → "reconnected" e vermelho; confirmação ao parar (Cancelar mantém no ar); Stream Log com as linhas.
  Não testado: YouTube de verdade caindo; chave recusada (precisa de um servidor real).

## OK em Settings ligava o Fullscreen sozinho (2026-12-10)

- Relatado: ligar NDI e SRT na linha do Output em Settings e dar OK abria o Fullscreen.
- Causa: não era o NDI nem o SRT. Ao dar OK, o obsMix recoloca as janelas de Fullscreen no monitor escolhido (ele pode
  ter mudado). Um Fullscreen desligado continua guardado, escondido (abrir de novo assim é mais rápido), e recolocá-lo
  o mostrava de novo. Acontecia com qualquer OK, desde que o Fullscreen tivesse sido ligado alguma vez.
- Correção (`MainWindowOutputs.cpp`, `showSettings`): só é recolocado o Fullscreen que está aparecendo.
- Testado no projeto do usuário: Fullscreen ligado e desligado pela API, Settings, OK sem mudar nada. Antes: o
  Fullscreen 1 abriu no segundo monitor. Depois: continua desligado; e com o Fullscreen ligado, o OK o mantém ligado.
