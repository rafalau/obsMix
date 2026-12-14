# Etapa 4 — Mixer de áudio, GPU dedicada e ajustes

## O que mudou

- **Basic** removido da barra superior.
- **GPU**: `src/Gpu.cpp` escolhe o adaptador DXGI com mais memória dedicada e exporta `NvOptimusEnablement` / `AmdPowerXpressRequestHighPerformance`, para o driver usar a placa dedicada. No notebook de teste: D3D11 na RTX 5070 (antes, Intel). A GPU aparece na barra de status.
- **Mixer de áudio** novo, independente do vídeo, como o do programa de referência.

## Arquitetura do áudio

No OBS o áudio segue as cenas (só toca o que está no ar). O programa de referência tem um mixer próprio. Para replicar:

1. Cada entrada entra no vídeo por uma fonte **"só vídeo"** (`obsmix_video_proxy`), que desenha a entrada mas não carrega o áudio dela.
2. Todo o áudio passa por uma fonte composta **`obsmix_audio_mixer`** no canal de saída 10. O `audio_render` dela faz a mixagem do programa de referência:
   - mix 0 da libobs = **Master**; mixes 1–7 = **barramentos A–G**;
   - por entrada: liga/desliga (botão **Audio** do bloco = 🔊 do mixer), **Auto** (como o programa de referência: liga o áudio quando a entrada entra no ar — Output ou Overlay — e desliga quando sai, com fade na duração da transição; o botão acompanha), solo, canal (estéreo/mono), roteamento M/A–G;
   - por barramento: fader, mute, enviar ao Master, solo;
   - Master: fader, mute, Fade To Black opcional.
3. **Fones**: a mixagem dos fones (Master, ou só o que está em solo) é enviada para a fonte `obsmix_headphones`, monitorada pela libobs no dispositivo escolhido.
4. Volume, ganho e pad viram o volume da fonte; delay vira o sync offset; EQ (filtro próprio de 10 bandas, `src/Equalizer.cpp`), compressor e noise gate são filtros da libobs, na ordem gate → EQ → compressor.

5. **Saídas físicas** (como Settings → Audio Outputs do programa de referência): Master, Headphones e cada barramento A–G têm uma fonte `obsmix_output_feed` própria, monitorada pela libobs no dispositivo escolhido. Padrão: Headphones = dispositivo padrão do sistema; Master e barramentos = nenhum. As feeds são filhas ativas do mixer: a libobs **só toca monitoração de fontes ativas** (esse era o motivo de não sair som na primeira versão).

**Mudanças na libobs**:
- `obs_source_set_monitoring_device(source, id)` (novo, em `obs.h`/`obs-source.c`): cada fonte pode monitorar num dispositivo próprio; os três backends (WASAPI, CoreAudio, PulseAudio) usam `obs_source_monitoring_device_id()`.
- `MAX_AUDIO_MIXES` passou de 6 para 8 em `obs-studio/libobs/media-io/audio-io.h` (Master + A–G). Mexeu nisso, **recompile a árvore inteira**: os plugins compartilham as estruturas de áudio.

## Painel: tamanho, rolagem, soltar e prender

- **Redimensionar**: divisor arrastável entre a área de entradas e o mixer. Os canais quebram de linha conforme a largura; sem espaço, aparece a rolagem (vertical, e horizontal só se ficar mais estreito que um canal).
- **Soltar** (alfinete 📌 no canto superior esquerdo do mixer): o mixer vai para uma janela própria, "obsMix — Audio Mixer", que pode ir para outro monitor e ser redimensionada.
- **Prender de novo**: o alfinete da janela solta (inclinado) ou fechar essa janela pelo X.
- O botão **Audio Mixer** mostra/esconde o painel (ou a janela solta).
- Fica salvo (`HKCU\Software\obsMix\obsMix\mixer`): largura do painel, se está solto e a posição/tamanho da janela solta. Ao reabrir com o mixer solto, ele volta solto no mesmo lugar.

Testado (2026-11-10): divisor alarga e estreita o mixer (canais quebram de linha, rolagem aparece); alfinete soltou o mixer, janela levada ao monitor 2; alfinete e X prenderam de volta na largura anterior; mixer solto ao fechar o app reabriu solto em 2701,300.

## Interface (`src/AudioMixer.cpp`, `src/AudioDialogs.cpp`)

- Abas verticais **OUTPUTS** / **INPUTS** (clique esconde a seção).
- Strip de entrada: número + nome, ⚙, S, ⇄ (Auto), 🔊, fader com escala em dB e medidor estéreo com pico retido, botões M e A–G (só os barramentos ligados, ou todos se a opção estiver marcada).
- O controle de balanço (pan) que havia embaixo do nome foi removido a pedido do usuário (2026-11-11): não tem uso nas produções dele.
- Strip Master: ⚙, i, 🔊, fader, 🎧 + volume dos fones. Strip de barramento: ⚙, S, i, 🔊, fader, M (enviar ao Master).
- **Botão de volume dos fones** (`Knob`, 2026-11-15):
  - Antes era um `QDial` do Qt: ele saltava para o ângulo clicado (impreciso num botão de 28 px) e, no máximo,
    puxar para a esquerda passava pelo vão de baixo e **pulava para zero** (o usuário notou).
  - Além disso, o desenho usava 270° e o QDial usava 300°, então o ponteiro não batia com o valor.
  - Agora o arraste é **relativo**: para cima/direita aumenta e para baixo/esquerda diminui, a faixa inteira em 200 px;
    com Shift, o passo é fino. Nunca salta.
  - A roda do mouse muda 1% por clique, e o valor aparece num tooltip enquanto se mexe.
  - A resolução passou de 1% para 0,1%.
  - Testado na tela:
    - arrastar 50 px para cima: 25% → 42%;
    - para a direita até o fim: 100%;
    - do máximo, 50 px para a esquerda: 83% (antes pulava para 0);
    - 3 cliques da roda para baixo: 80%.
    - O registro do usuário (`audio/headphones` = 0,25) foi devolvido depois.
- ⚙ da entrada: **General** (nome, ganho 0–24 dB, −20 dB pad, canal, delay −2000…2000 ms, visível no mixer), **EQ** 10 bandas, **Compressor**, **Noise Gate**, **Bus Mixer** (roteamento, Auto, solo) e medidor Post.
- ⚙ das saídas: ligar/nomear barramentos A–G, enviar ao Master, dispositivo dos fones, barramento padrão para novas entradas, mostrar todos os botões, mixagem automática, FTB inclui áudio. Salvo em `HKCU\Software\obsMix\obsMix\audio`.
- i: estatísticas do mecanismo de áudio.
- Indicador **SOLO** na barra de status.

## Testado (2026-10-13, `--demo`, entrada `Ring05.wav`)

| Teste | Resultado |
|---|---|
| GPU escolhida | RTX 5070 (log: `Loading up D3D11 on adapter NVIDIA GeForce RTX 5070`) |
| Entrada no ar → Master | Master −16,6 dB |
| Fora do ar, Auto desligado | Master −45,7 dB |
| Fora do ar, Auto ligado | Master silencioso |
| Solo | botão amarelo + indicador SOLO |
| Barramento A ligado | strip A e botão A nas entradas |
| Roteado M + A | Master e A com o mesmo nível (−60,8 dB) |
| Entrada pausada | medidor zera (antes congelava) |
| Som na placa (medidor de pico do Windows, sessão do obsmix.exe) | no ar: 0,202; fora do ar: 0,000 |
| Auto: Cut para o Output | botão Audio e 🔊 ligam sozinhos, sai som (0,034) |
| Auto: sai do Output | botão Audio e 🔊 desligam sozinhos (🔇 vermelho), silêncio (0,000) |

## Não testado / limitações

- Não ouvi os fones (testei com o volume deles em zero); EQ, compressor e gate não foram medidos.
- Solo é pré-Auto, mas pós-fader (o programa de referência tem PFL de verdade).
- Faltam do programa de referência: medidores Pre, Device Volume, AGC, Gain 2, Dynamics, Channel Matrix completa, plugins VST, saída de barramentos para dispositivos de áudio e saída do Master para um dispositivo além dos fones.
- As configurações por entrada ainda não são salvas (dependem dos presets).

## Saídas no "padrão do Windows" seguem a troca (2026-11-19)

Antes, uma saída (Master, Headphones ou BUS) configurada como dispositivo padrão do Windows abria a placa
uma vez e continuava nela se o padrão mudasse no Windows; só fechando o obsMix. Agora `DefaultAudioDevice`
(IMMNotificationClient) avisa a troca do padrão (eRender/eConsole); depois de 300 ms (o Windows avisa
várias vezes por troca), `AudioEngine::followDefaultDevice` reabre, numa thread de trabalho (com COM
própria), só as saídas que estão em "default". As que têm uma placa escolhida não mudam.

Testado: com `--demo`, padrão EDIFIER → CABLE Input → EDIFIER; a sessão ativa do obsmix.exe passou de uma
placa para a outra nas duas trocas (lido nas sessões de áudio do Windows). Não testado: ouvir a troca
durante música (se há estalo no momento da troca), e no Linux (lá o aviso ainda não existe).

## Minimizar um canal (2026-12-14)
- Botão direito no nome de um canal de input do mixer o minimiza: vira uma faixa estreita (24 px, a mesma largura
  de um input minimizado na barra de inputs), com o número em cima e o nome em pé. Botão direito na faixa volta ao
  normal. Pedido do usuário: "igual é nos inputs de vídeo".
- A faixa fica vermelho-escura enquanto o canal está mudo (a cor do botão de mudo), para o operador ver.
- Independente do minimizar do input de vídeo (`Input::audioMinimized`, `Engine::setAudioMinimized`); salvo no
  projeto (`"audioMinimized"`) e levado junto ao trocar o tipo do input. Master e buses não minimizam.
- Testado na tela (Linux): minimizar e voltar, o projeto salva e tira a chave, canal mudo minimizado vermelho, reabre
  minimizado.
