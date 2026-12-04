# 23 — Audio Input

## Como é no programa de referência (visto no programa de referência em 2026-11-13; guia p. 62)

- **Add Input → Audio Input**:
  - **Audio Device**: None, Application Audio, System Audio, os microfones e placas, programa de referência Audio...
  - **Audio Channels**, quando o dispositivo é escolhido: "1 + 2", "3 + 4"... O guia diz: "any stereo pair or a single
    mono channel".
  - **Mute in Headphones**.
- O input entra com o **Audio ligado** e aparece no mixer como qualquer outro. No obsMix ele entra **desligado**,
  como todo input novo (pedido do usuário, docs/12).

## Como ficou no obsMix

- **Add Input → Audio Input** (ícone de microfone; `AddInputAudio.cpp`):
  - **Audio Device**: None, **Default** (o dispositivo padrão do sistema), os microfones e placas de entrada,
    **System Audio** (o som do computador) e **Application Audio** (o som de um programa, que aparece num campo
    "Application" ao escolher essa opção).
  - **Audio Channels**: "1 + 2", "1 (mono)" ou "2 (mono)", usando o modo de canal do mixer (Stereo / Mono L / Mono R).
  - **Mute in Headphones**.
  - A lista é montada ao abrir a página, porque dispositivos entram e saem.
- **Motor** (`EngineAudioInput.cpp`):
  - Usa as capturas do próprio OBS: `wasapi_input_capture` / `wasapi_output_capture` /
    `wasapi_process_output_capture` no Windows, e `pulse_input_capture` / `pulse_output_capture` no Linux.
  - Application Audio ainda não existe no Linux; a opção some lá.
  - O tipo de captura fica salvo nas configurações (`obsmix_audio_kind`), e o projeto reabre igual.
  - Entra **ligado e sem Auto**. Com Auto ficaria mudo, porque um microfone não "vai ao ar".
- **Mute in Headphones** (`AudioEngine`):
  - O input vai ao Master e aos buses, mas o Headphones recebe Master **menos** o que ele somou, com o mesmo ganho de
    Master e FTB.
  - Com Solo, ele ainda pode ser ouvido no fone.
  - Fica salvo no projeto (`muteInHeadphones`).
  - É feito na thread de áudio com o buffer já existente, sem I/O.
- **Não feito**:
  - **pares além de 1 + 2** (3 + 4, 5 + 6...): a captura do OBS entrega o dispositivo já reduzido ao layout de saída
    (estéreo), então interfaces com muitos canais precisariam de captura própria;
  - ASIO;
  - mostrar o Mute in Headphones também na janela de áudio do input (hoje só no Add Input e no projeto).

## Testado

- **`--selftest`** (67 verificações, todas PASS) — "audio input: som do sistema, ligado, salvo no projeto":
  - a fonte é `wasapi_output_capture`, Audio ligado e Auto desligado;
  - reaberta do JSON, mantém Mute in Headphones e Mono L.
- **Na tela**:
  - a página Audio Input igual à do programa de referência;
  - a lista com Default, as webcams NDI, Fuxi-H3, CABLE Output, microfones Intel, System Audio e Application Audio;
  - escolhendo o Fuxi-H3, o input 8 "Microfone (Fuxi-H3)" apareceu com o Audio ligado.
  - O Kaspersky pediu permissão de microfone para o obsmix.exe. Não respondi; isso fica com o usuário.
- **Não testado**:
  - o som do microfone chegando aos medidores (dependia da permissão do Kaspersky);
  - o Mute in Headphones ouvido de verdade (a lógica foi revisada; o áudio não foi gravado para conferir);
  - Application Audio na tela.

## Reset (botão direito no input) — 2026-11-15

- **No programa de referência**: o botão direito numa câmera ou áudio tem **Reset**, que reabre o dispositivo quando ele trava ou o USB
  foi desconectado e reconectado. No Photos, o equivalente é **Refresh Photos**, que no obsMix já existia (menu do
  botão direito e janela SlideShow; docs/19).
- **No obsMix**: **Reset** aparece no topo do menu do botão direito de Camera, Audio Input, NDI, OMT e Stream/SRT
  (`Engine::resetInput`, em `EngineAudioInput.cpp`). O input continua o mesmo (filtros, mixer, layers); cada
  plugin reabre na thread dele.
  - **Câmera no Windows (DirectShow)**: o botão "Desativar / Ativar" do próprio plugin, apertado duas vezes. No
    Linux/macOS, as configurações são aplicadas de novo.
  - **Audio Input (WASAPI / Pulse)**: a captura só reabre quando o dispositivo muda, então ele passa por um id
    provisório ("obsmix-reset") e volta ao original. O WASAPI espera o intervalo de reconexão dele, e o áudio volta
    em **~3–4,5 s**. No log aparece "Device 'obsmix-reset' failed to start", que é esperado.
  - **NDI / OMT**: o receptor fecha e conecta de novo (`Ndi::reconnect` / `Omt::reconnect`).
  - **Stream/SRT**: `obs_source_media_restart`.
- **Testado**:
  - `--selftest` "reset: entrada continua a mesma": System Audio depois do Reset continua a mesma fonte, com o mesmo
    device_id e o Audio ligado (69 verificações, todas PASS). No log: "Terminated", depois "initialized".
  - Na tela: o menu do input "System Audio" mostra Reset; clicando, o áudio foi reaberto em 3 s.
- **Não testado**: câmera de verdade, USB desconectado e reconectado, NDI/OMT/SRT pela tela.

## Imagem nos inputs só de som (2026-11-17)

- Em vez de fundo preto, uma imagem (`Placeholder.cpp`): ícone branco flat num fundo azul/violeta
  escuro com brilho, ondas em volta e um nome embaixo.
  - **Microfone "AUDIO INPUT"**: entrada de áudio (Audio Input).
  - **Fone de ouvido "MUSIC"**: arquivo de som (Audio) e List só de músicas.
- Só na interface: miniatura do input, Preview e prévia grande. **Nunca no ar**: Program, saídas,
  gravação e streaming continuam sem imagem.
- Feito no monitor (`ObsDisplay::setPlaceholder`), atrás da fonte. As texturas são criadas uma
  vez e compartilhadas, e liberadas antes da libobs fechar (`ObsDisplay::releaseShared`).
- Testado no `--demo`: Ring05.wav, a List só de sons e um Audio Input (Default Microphone) com a
  imagem, na miniatura e no Preview; o Program continua preto.

## Medidor em mono (2026-11-23)

- "Quando ligo o mono, o meter continua pulsando um único lado; precisa pulsar junto já que agora é mono." O
  medidor do input lê a fonte antes do mixer (volmeter), e o mono é aplicado no mixer: o som já saía certo, só o
  medidor não. Agora o medidor do canal mostra o que o modo faz: **Mono Left** → o esquerdo nos dois lados,
  **Mono Right** → o direito, **Mono (L+R)** → a média dos dois (calculada dos picos; exata quando os dois lados
  levam o mesmo som). `AudioMixer.cpp` (InputStrip).
- Testado no `--demo` com um arquivo de tom só no esquerdo: Stereo → só o esquerdo; Mono Left → os dois; Mono Right →
  nenhum; Mono (L+R) → os dois, ~6 dB abaixo.

## Buffer de áudio subindo até 960 ms (2026-11-30, patch 0017)

- **Visto ao vivo**: às 16:36:10 a saída do Bus A trocou de aparelho (HDMI Intel → HDMI NVIDIA). Em 1 s, a libobs
  subiu o buffer de áudio de 21 em 21 ms até o máximo (960 ms, "source: obsMix Output Bus A"). Daí em diante o som
  ficou atrasado quase 1 s.
- **Causa**: as saídas do mixer (Master, fones, buses), as "feeds", são fontes de áudio alimentadas pelo próprio
  mix, e por natureza ficam um bloco atrás. Contadas no buffer da libobs, um aparelho reaberto pode iniciar uma
  cadeia em que cada aumento pede outro.
- **Correção** (patch 0017): `obs_source_set_audio_not_buffering`. As feeds ficam fora da conta do buffer e
  continuam tocando normalmente.
- **Selftest**: trocar o aparelho de um bus não aumenta o buffer. Ele **não reproduziu** a escalada nem sem a
  correção (5 → 11 ms), então serve de regressão, não de prova. O gatilho exato (provavelmente o HDMI da NVIDIA
  sumindo e voltando) não foi reproduzido.

## Placa muda no sistema (2026-12-01)

Antes de um show, a placa de som abriu **muda no próprio sistema** (PipeWire/PulseAudio): o obsMix gravava dela e
recebia silêncio. A placa não tem mudo de verdade no hardware, então o mudo fica num arquivo de estado do sistema
(WirePlumber) e volta a cada boot. O suspeito é a tecla de mudo do microfone, que no GNOME deixa muda a entrada
padrão do sistema.

- `SystemMute.cpp` (Linux, libpulse): a verificação de dispositivos (`EngineDevices.cpp`, a cada 3 s, numa thread
  de trabalho) também tira o mudo do sistema das placas usadas pelos Audio Inputs de dispositivo ("default" =
  `@DEFAULT_SOURCE@`). Nunca espera mais de ~2 s pelo servidor de som.
- **Na hora (2026-12-01):** além da conferência a cada 3 s, `SystemMute::watch` mantém uma conexão com o
  servidor de som (thread própria do libpulse) e é avisado quando uma fonte muda: se uma das placas usadas ficou
  muda, o mudo sai na hora. Medido: **16 ms** entre o mudo e a volta, em 3 de 3 (programa de teste); no obsMix com o projeto do usuário, 3 de 3 já sem mudo 0,2 s depois. Se o servidor de som reiniciar,
  a conferência seguinte reconecta.
- Quando tira o mudo: aviso na tela ("... was muted in the system: unmuted") e no log
  (`[obsMix] '...' was muted in the system: mute taken off`).
- O mudo do **obsMix** (botão do input/mixer) não muda nada no sistema; este é só o mudo do sistema.

Testado: com a placa muda no sistema, ao abrir o obsMix o mudo saiu em ~2 s; deixada muda com o app aberto, saiu
em até 3 s. Não rodou o selftest completo (a mudança fica só na verificação de dispositivos).
