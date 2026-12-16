# Etapa 8 — A base OBS e como atualizar

O obsMix usa a **libobs** (o motor do OBS Studio) para vídeo, áudio, codificação, gravação e transmissão. O app em si (`app/`) é nosso; o OBS fica em `obs-studio/` (fora deste repositório), na versão registrada em [`patches/obs/BASE`](../patches/obs/BASE) — hoje **32.2.2** — mais uma pequena série de mudanças nossas.

## As mudanças no OBS (patches/obs/)

Ficam no branch `obsmix` de `obs-studio/`, **um commit por assunto**, exportados como `patches/obs/000N-*.patch`. São ~180 linhas em 17 arquivos.

| Patch | O quê | Por quê | Arquivos |
|---|---|---|---|
| 0001 | Compila `app/` junto com o OBS | o app usa a mesma libobs | `CMakeLists.txt` |
| 0002 | 8 mixagens de áudio; dispositivo de monitoração por fonte | Master + barramentos A–G, cada saída num dispositivo | `libobs/media-io/audio-io.h`, `obs-source.c`, `obs-internal.h`, `obs.h`, backends de monitoração |
| 0003 | `obs_get_audio_render_ts()` | relógio do mixer sem pulos (sem estalos) | `obs-audio.c`, `obs-internal.h`, `obs.h` |
| 0004 | quadro mostrado pausado aparece | vídeo aberto pausado / seek pausado não fica preto | `obs-source.c` |
| 0005 | player: abre pausado, seek exato, ponto de partida | cue sem "micro play", seek preciso, Mark In | `plugins/obs-ffmpeg/obs-ffmpeg-source.c`, `shared/media-playback/` |
| 0006 | player: velocidade até 400 %, trocada ao vivo; seek exato em qualquer velocidade | PlayBack Speed do programa de referência vai a 400 % e troca sem piscar (o OBS reabria o arquivo); o seek exato da 0005 errava a posição fora de 100 % (docs/24) | `plugins/obs-ffmpeg/obs-ffmpeg-source.c`, `shared/media-playback/` |
| 0007 | player: um dispositivo de decodificação na placa para todos os vídeos; 4 threads com a placa | cada vídeo carregado criava um contexto CUDA e uma thread por núcleo (14 vídeos: 6,3 GB de RAM e 3,6 GB na placa → 2,4 GB e 1,4 GB) (docs/09) | `shared/media-playback/media-playback/decode.c` |
| 0008 | player: abre o próximo arquivo antes e troca para ele sem buraco; começa num instante dado | troca de vídeo na List sem tela preta e com o som de volta em ~120 ms, sem estalos (antes 8–11 quadros pretos e 270–520 ms mudo) (docs/07) | `plugins/obs-ffmpeg/obs-ffmpeg-source.c`, `shared/media-playback/` |
| 0009 | player: limpa o áudio antes de preparar o quadro pausado, não depois | depois de um seek ou início pausado, o começo do som se perdia (até 1,25 s num arquivo com o áudio guardado à frente do vídeo) (docs/07) | `shared/media-playback/` |
| 0010 | player: durante o seek exato, informa o tempo do destino | o tempo voltava por um instante depois de um seek ou troca de velocidade (320 ms medidos com decodificação por software) | `shared/media-playback/` |
| 0011 | monitoração (PulseAudio/PipeWire): o dispositivo escolhido não se mexe; "padrão" segue o padrão do sistema | no Linux o Master ia junto quando se trocava o padrão do sistema (docs/31) | `libobs/audio-monitoring/pulse/` |
| 0012 | cena privada usa o canvas principal | a libobs avisava "Attempted to add Scene without specifying a canvas!" a cada entrada (não há função pública de cena privada com canvas; o resultado é o mesmo de antes) | `libobs/obs-scene.c` |
| 0027 | player: um seek volta a ler o arquivo depois de ele ter chegado ao fim | vídeo sem Loop tocado até o fim: Restart voltava o tempo mas a imagem ficava no último quadro, e só o 2º Play tocava (o 1º só trazia o 1º quadro) (docs/09) | `shared/media-playback/` |
| 0028 | libobs / player: som atrasado de um arquivo não atrasa todo o som | um engasgo do player aumentava o buffer de áudio de tudo, e a troca seguinte da List o levava a 960 ms (docs/07) | `libobs/obs-audio.c`, `obs-source.c`, `obs.h`, `obs-internal.h`, `plugins/obs-ffmpeg/` |
| 0029 | player: arquivo local lido antes, por uma thread própria; log do quadro atrasado | um disco ocupado por 50 ms era um buraco no som e imagem parada (docs/07) | `shared/media-playback/` |
| 0030 | libobs: a primeira imagem de uma linha de tempo nova aparece na hora | Play logo depois de abrir ou pausar deixava a imagem parada até ~1 s (docs/07) | `libobs/obs-source.c`, `obs.h`, `obs-internal.h`, `obs-audio.c`, `plugins/obs-ffmpeg/` |

Regra: **mudar o OBS só quando não der para resolver no app**, e sempre como commit separado e explicado no branch `obsmix`, seguido de `scripts\obs-export-patches.ps1`.

## Atualizar para uma versão nova do OBS

```powershell
.\scripts\obs-update.ps1 -Tag 33.0.1
```

O script guarda a versão atual como branch `obsmix-<versão antiga>` (dá para voltar), cria `obsmix` a partir da versão nova, aplica os patches (`git am -3`), atualiza submódulos, reconfigura (VS 2022) e compila a árvore toda.

- **Conflito num patch**: o script para e mostra os arquivos. Resolva (manter o código novo do OBS e reaplicar a nossa mudança — a tabela acima diz o que cada patch faz), `git -C obs-studio add ...`, `git -C obs-studio am --continue` e rode de novo com `-Continue`.
- **Erro de compilação no app**: o OBS mudou alguma função que usamos; ajuste em `app/src`.
- **Desistir**: `git -C obs-studio am --abort` e `git -C obs-studio checkout obsmix-<versão antiga>`.

### Depois de atualizar
1. `obsmix.exe --demo`: abre, corta, transições, overlays, FTB.
2. Áudio: mixer com níveis, Auto, saídas em dispositivos diferentes, sem estalos em Play/Pause/seek/Restart.
3. Vídeo: abre pausado no 1º quadro (imagem visível, sem som), seek preciso, Mark In/Out, List (Auto Next, Loop).
4. Gravar e transmitir.
5. Registrar a nova base: `.\scripts\obs-export-patches.ps1 -Base 33.0.1` e commitar `patches/obs/`.

### Teste feito em 2026-11-11 com o OBS 33.0.1 (sem atualizar)

Aplicando a série sobre o 33.0.1: 0001, 0003, 0004 e 0005 entram sem conflito; a **0002 conflita** em `obs-internal.h` e `obs.h`, porque o OBS 33 reescreveu a monitoração de áudio (`obs_source_set_monitoring_type` virou *deprecated*, entrou `obs_source_set_monitoring_enabled`). O conflito é pequeno (linhas vizinhas), mas a migração também exige ajustar o `AudioEngine` do app para a API nova. Fica como etapa própria quando formos para o 33.

## Máquina nova

```powershell
.\scripts\obs-setup.ps1   # clona o OBS da versão BASE, aplica os patches e compila
```

## Para reduzir ainda mais o trabalho de atualizar (próximos passos)

- Levar o player de mídia (patch 0005) para um plugin próprio do obsMix: o OBS raramente mexe nele, mas aí ele deixaria de ser patch.
- Concentrar no app, num só lugar, as chamadas de libobs que mudam entre versões (monitoração de áudio, por exemplo).
- Um `obsmix.exe --selftest` que repete automaticamente as medições feitas à mão (cue pausado, precisão do seek, estalos no áudio), para validar uma atualização em minutos.
