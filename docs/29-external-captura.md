# 29 — External (câmera virtual e Blackmagic) e captura de tela

Pedido (2026-11-19): "faz o external e adicione captura de tela tmb... sei que o OBS tem isso". Sobre o External: "uma vez
eu inseri uma placa Blackmagic que tinha saída SDI e o external mandou o vídeo para ele".

## External

No programa de referência o External manda o Output para fora do computador: placa de saída (Blackmagic DeckLink, AJA) e a câmera
virtual (o Output vira webcam no Zoom, Teams, navegador). No obsMix:

- **Botão External** liga/desliga (fica vermelho no ar, como Record); a **engrenagem** abre "External Output":
  - **Virtual Camera**: a câmera virtual do OBS (`virtualcam_output` do `win-dshow`). Ela só existe depois de
    registrada no Windows uma vez, como administrador: botão **Install Virtual Camera...** (o Windows pede
    permissão; registra as DLLs de 64 e 32 bits) e **reiniciar o obsMix**. O nome que os programas mostram é
    "OBS Virtual Camera" (é a DLL do OBS; trocar o nome exigiria mudar o OBS).
  - **Blackmagic card**: aparelho, modo de vídeo (precisa ter a mesma taxa de quadros do obsMix) e Keyer
    (Off / Internal / External), pela saída `decklink_output` do OBS, com o som do Master.
- Se um dos dois não liga, aparece o motivo (não instalada, sem driver, modo com outra taxa); o outro segue.
- Configuração guardada na máquina (`HKCU\Software\obsMix\obsMix\external`), não no preset (é do hardware).
- `EngineExternal.cpp`, `MainWindowExternal.cpp`.

## Captura de tela (Add Input > Desktop Capture)

- **Screen**: um monitor inteiro (`monitor_capture`, método automático: WGC/DXGI); **Window**: uma janela
  (`window_capture`), com opção de **capturar o som da janela** (Windows 10 2004+). Mostrar o cursor: opção.
- Lista de monitores/janelas lida da própria captura do OBS; **Refresh** atualiza. A captura do OBS não lista
  janelas do próprio obsMix.
- Tipos novos `InputType::Screen` / `Window` (projeto: "screen" / "window"; API: "Desktop" / "WindowCapture").
- Linux (depois): `xshm_input` / `xcomposite_input` já estão no lugar; PipeWire (Wayland) fica para a etapa Linux.

## Testado (2026-11-19)

- Captura de monitor: a imagem chega (2560x1600 e 1440x2560, os dois monitores); só o tamanho foi lido, nada da
  tela foi guardado. Captura de janela: um Bloco de Notas com um texto de teste chegou inteiro (1194x860).
- Selftest: "captura de tela: o monitor chega como entrada" e "External sem destino não liga e avisa".
- **Não testado**: a câmera virtual ligada (não está instalada nesta máquina; instalar pede o administrador) e
  a Blackmagic (sem placa nem driver aqui). Som da janela não testado.

## Quadros perdidos no teste do Video Call (investigado)

Com a máquina carregada, o teste "video call: convidado chega" às vezes conta quadros perdidos do render do obsMix
durante a chamada. Comparado nas mesmas condições (programa de referência e WSL fechados), 3 rodadas de cada: versão anterior ao
chroma próprio (bf84993) 10 / 0 / 0, versão atual 13 / 0 / 0; a última rodada atual passou inteira (108). É
intermitente nas duas, não veio das mudanças deste dia (o chroma nem existe nessa hora do teste).
