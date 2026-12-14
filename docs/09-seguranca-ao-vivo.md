# Etapa 9 — Segurança ao vivo, selftest e organização do código

Regra do projeto: **produção ao vivo não pode travar nem fazer barulho**. Esta etapa mediu os riscos apontados na auditoria (CLAUDE.md), corrigiu o que travava e deixou um teste automático para não regredir.

## Medido antes de corrigir

List com 3 vídeos de teste e 2 fotos de 24 MP (tamanho de foto de câmera), no ar, trocando de item a cada 1,5 s, 16 trocas:

| Troca para | Quadros perdidos no Output (render atrasado) |
|---|---|
| vídeo | 0 em todas |
| foto 24 MP | +9 a +10 por troca (~0,3 s congelado) e uma de **+347** (segundos) |

Conclusão: abrir vídeo local não trava; **foto trava**. O `image_source` do OBS decodifica a foto inteira e sobe uma textura de ~96 MB para a GPU **na thread de vídeo**.

## Correção: fonte de imagem própria (`StillImage.cpp`, id `obsmix_still`)

- Decodifica numa thread separada, já reduzida ao tamanho do canvas durante a decodificação (o JPEG reduz enquanto decodifica — bem mais rápido), corrige a rotação EXIF das fotos de câmera, sobe uma textura pequena e troca quando está pronta.
- Usada pela entrada **Image** e pelas imagens da **List**; a List decodifica antes a **próxima** imagem, então a troca é instantânea.
- Ao fechar, o obsMix espera as imagens em decodificação antes de desligar a libobs.
- GIF animado mostra só o primeiro quadro (antes animava).

Depois: **0 quadros perdidos** em 16 trocas vídeo/foto 24 MP (eram 376).

## Indicador de quadros perdidos

Barra de status: **`Drops: render / encode / saída`** — render atrasado (thread de vídeo perdeu quadro), encoder pulou quadro, gravação/transmissão descartou quadro (rede). Fica vermelho por 10 s sempre que aumenta, para o operador perceber no ar. Render e encode contam a partir de 30 s depois de abrir (a janela Performance também): o que se perde na abertura (primeiros quadros, encoders, dispositivos abrindo) não é problema do ar e vai só para o log ("frames lost while opening (not counted)"). O selftest mede com o contador desde o início.

## `obsmix.exe --selftest <vídeo1> <vídeo2> [foto]`

Refaz automaticamente as medições feitas à mão nas etapas 7 e 9 e termina com PASS/FAIL (relatório no log e em `%APPDATA%\obsMix\obsMix\selftest.txt`; código de saída 0 = tudo passou):

1. vídeo abre pausado no 1º quadro (sem "micro play");
2. seek exato (pedido 20 000 ms → no máximo 100 ms de erro);
3. toca ao ir para o ar;
4. **áudio sem estalos**: grava o Master na memória durante clique na barra, pause, play, arraste e restart, e procura saltos amostra-a-amostra;
5. Mark In / Mark Out;
6. List trocando vídeo/foto no ar **sem perder quadros**;
7. List: Out de um item passa ao próximo.

Usar depois de mexer no motor e depois de atualizar o OBS (docs/08). Resultado em 2026-11-11, com os vídeos 01/02 e 02/03 e fotos de 24 MP: **8/8 PASS** nas duas rodadas.

```powershell
obsmix.exe --selftest "D:\...\video1.mp4" "D:\...\video2.mp4" "C:\fotos\foto.jpg"
```

## Organização do código

Os dois arquivos grandes foram divididos por assunto (código movido sem mudar):

| Antes | Depois |
|---|---|
| `Engine.cpp` (1652 linhas) | `Engine.cpp` (início, entradas, corte, overlays) · `EngineMedia.cpp` (transporte com fades, Mark In/Out) · `EngineList.cpp` (List) · `EngineOutputs.cpp` (gravação, stream, estatísticas) |
| `MainWindow.cpp` (1643) | `MainWindow.cpp` (montagem e atualização) · `MainWindowInputs.cpp` (adicionar entradas, barra de entradas, menus) · `MainWindowOutputs.cpp` (transições, gravação/stream, fullscreen, mixer solto) |

## O que ainda fica

- Abrir/fechar vídeo na thread de vídeo do OBS: medido sem perda com arquivos locais (inclusive Dropbox sincronizado); não medido com disco de rede.
- Salvar/abrir projeto (Presets) e recuperação depois de uma queda.

## Barra de status: CPU, GPU e memória como o monitor do sistema (2026-11-13)

Pedido: "a leitura do uso da CPU e GPU, memória não bate com o monitor do sistema"; "o ideal: mostrar o sistema ou o
que o programa está consumindo? ... se puder deixar as duas, melhor".

- Antes: "CPU" era só o processo do obsMix pela libobs (tempo de processador, sem a correção de turbo que o Gerenciador
  de Tarefas do Windows 11 usa), "GPU" mostrava só o nome da placa, e não havia memória.
- Agora (`SystemStats.cpp`, contadores do Windows — os mesmos do Gerenciador de Tarefas, pelos nomes em inglês, que
  funcionam com o Windows em português):
  - **CPU obsMix / Total**: o total é "% Processor Utility"; o do obsMix é o tempo dele em todos os núcleos, ajustado
    pela mesma proporção utility/time (como a coluna do Gerenciador).
  - **GPU obsMix / Total**: por motor da placa (3D, cópia, vídeo...), a soma de todos os processos; a placa é o motor mais
    ocupado (como o Gerenciador); o do obsMix é o motor dele mais ocupado.
    **Uma por placa** (2026-12-02): num notebook com duas placas aparece "GPU NVIDIA obsMix / Total" e "GPU Intel
    obsMix / Total" (placas pelo DXGI, a que o obsMix usa primeiro; o LUID dos contadores comparado em minúsculas, o
    PDH escreve "0x00014A22"). Achado assim: a Intel cheia era um player de outro programa recebendo o SRT do obsMix.
  - **GPU Mem**: memória de vídeo dedicada usada pelo obsMix (MB, ou GB acima de 1 GB). **RAM**: conjunto de trabalho
    privado do obsMix (a coluna "Memória" do Gerenciador).
  - O nome da placa passou para a dica da barra de status.
- Os contadores são lidos **numa thread própria, uma vez por segundo** (alguns levam dezenas de ms para ler); a barra
  só pega o último valor. Linux: ainda só a CPU da libobs (a fazer com /proc e a API da placa).
- Conferido com as classes WMI do próprio Windows na mesma hora: RAM 169 MB (barra 168), memória de vídeo 49 MB (barra
  49), GPU 3D 23 % (barra 21–22 %). `--selftest` 48/48 com a leitura rodando (sem quadros perdidos na List e no NDI).
  Na abertura em 1080p60 o contador mostrou 1 quadro perdido no render (não medido se é da abertura a 60 fps).

## Revisão de desempenho e de riscos de queda (2026-11-16)

Medido com o obsMix rodando: CPU por thread (nome e módulo de cada thread), memória do processo e da placa, e o
motor de decodificação da GPU. Ferramentas no scratchpad da sessão (`threadcpu.ps1`, `mem.ps1`, `gpueng.ps1`).

### Corrigido
- **Cada vídeo carregado custava ~20 threads, ~420 MB de RAM e ~250 MB de memória da placa, mesmo pausado.**
  - Causas, no player do OBS:
    - cada fonte criava o próprio dispositivo de decodificação por hardware (um contexto CUDA cada, na NVIDIA);
    - o decodificador abria uma thread por núcleo (21 nesta máquina), mesmo com a decodificação na placa.
  - Correção (patch 0007 do OBS, `shared/media-playback/decode.c`):
    - um dispositivo por tipo, compartilhado por todas as fontes; um tipo que falhou não é tentado de novo;
    - 4 threads quando a placa decodifica, e no máximo 8 em software.
  - Com 14 vídeos carregados:

    | | Antes | Depois |
    |---|---|---|
    | Threads | 366 | **153** |
    | RAM | 6,3 GB | **2,4 GB** |
    | Memória da placa | 3,6 GB | **1,4 GB** |

  - **Por que 4 threads, e não 1** (medido com a verificação "áudio sem estalos", rodada só ela, 20 vezes cada):

    | Threads | Estalos |
    |---|---|
    | 1 | 7 em 20 |
    | Padrão (uma por núcleo) | 3 em 20 |
    | **4** | **0 em 20** |

    Com 1 thread, o Restart demorava a encher e o som estalava logo depois (sempre no mesmo ponto do teste). Com
    1 thread o ganho de memória era maior (97 threads, 2,1 GB e 1,2 GB), mas estalar no ar não é aceitável.
  - Sumiu também o erro "Failed setup for format cuda".
  - A decodificação continua na placa: o motor de vídeo da GPU trabalha durante a reprodução.
  - `--selftest` com 81 PASS (seek exato, áudio sem estalos, List sem perder quadros, velocidade).
- **Video Call: apagar a entrada com o convidado conectado** mandava um quadro preto para a fonte que estava sendo
  destruída, e o decodificador podia estar entregando um quadro nessa hora. Agora a ordem é:
  1. marca "parando";
  2. espera as threads de mídia;
  3. fecha as conexões.
- **Log do NDI**: "output 1 not started (NDI runtime missing?)" aparecia quando **dois obsMix rodavam ao mesmo tempo**
  (o segundo não consegue o mesmo nome NDI). A mensagem agora diz isso.

### Revisado, sem problema
- **Mixer**: nenhum caminho da interface chama a libobs com a trava do mixer segura. Só a thread de áudio lê
  valores da libobs com ela, então não há espera cruzada (deadlock).
- **Threads soltas** (`detach`): todas voltam por id do input, `QPointer` ou aviso de "ainda vivo". As que usam a placa
  de vídeo (imagem, título, MultiView) são esperadas antes de a libobs desligar.
- **Autosave**: uma thread só, gravações em ordem e arquivo temporário (uma queda no meio não corrompe o projeto).
- **Sem ganchos de teste** (variáveis de ambiente) nem TODOs esquecidos no código.

### Medido, sem mudança
- **Projeto real do usuário** (5 entradas, saída OMT ligada): ~60% de um núcleo no total, 3% da máquina.
  - Placa de vídeo (libobs): ~15%.
  - **Codificador OMT (libvmx): ~15%**, o custo de enviar OMT. Só existe enquanto a saída OMT está ligada.
  - Interface: ~2%.
- **31 entradas** (`--demo` com 14 vídeos): interface ~2% de um núcleo.
- **Pendente**:
  - textos antigos ainda em português na interface ("Enviar ao Preview", "Renomear...", "(ainda sem imagem)"...),
    para a passagem para o inglês;
  - o Video Call decodifica o convidado por software (alguns % de CPU por convidado). Dá para passar para a placa,
    se for preciso.
- **Selftest**: numa rodada, "video call: convidado chega" perdeu 10 quadros. Nas duas seguintes, 0. Intermitente,
  com a máquina ocupada.

## Fechar sempre libera câmeras, placas e microfones (2026-11-22)

"Quando eu fecho o app precisa se certificar que vai liberar as placas de captura (câmeras) e microfones." Visto em
21/11: um obsMix fechando parou logo depois de soltar o microfone (Studio 2+) e ficou vivo, sem janela, mais de 20 min,
segurando o que ainda não tinha soltado (o próximo era provavelmente a câmera).
- `Engine::shutdown`: as entradas com dispositivo (câmera/placa, Audio Input, captura de tela/janela) saem antes de
  todas as outras, cada uma no log ("closing: giving back the device of 'CAMERA'"); as linhas "destroyed" /
  "Terminated" da libobs vêm logo depois (medido: Studio 2+ 4 ms, CAMERA 16 ms depois).
- `ShutdownWatchdog`: a partir do fim da janela, se fechar passar de 12 s o processo termina e o Windows solta tudo
  que ele segurava (o log diz qual dispositivo estava sendo solto). Não vale em `--demo`/`--selftest`.
- Testado (executável de teste com o projeto do usuário, `last.obsmix` e configurações guardados e devolvidos):
  fechamento normal em 2 s, dispositivos primeiro; com um driver travado simulado (gancho temporário, removido) o log
  parou em "CAMERA" e o processo terminou sozinho 13 s depois. Selftest: tudo PASS menos "atalhos: não enquanto
  digita" (intermitente de foco, já falhava antes).
- Não testado: um driver de verdade travando (não há como provocar).

## Dispositivo desconectado aparece OFFLINE (2026-11-22)

"Se abrir e tiver dispositivos ausentes (não conectados), aparecer em algum lugar do input que está OFFLINE... uma
imagem de fundo igual fizemos com canal de áudio e arquivos de música."
- `EngineDevices.cpp`: a cada 3 s, numa thread (COM própria), lista as câmeras/placas e as entradas de som que o
  sistema tem; entrada Camera ou Audio Input (dispositivo) cujo aparelho não está na lista fica `deviceMissing`.
  Câmera: vale o id ou o nome (outra porta USB muda o id). Quando o aparelho volta, a entrada se reconecta sozinha
  (o mesmo que Reset) e o log diz "is back: reconnecting".
- `Placeholder`: imagens OFFLINE (vermelhas, ícone riscado, "OFFLINE · DEVICE NOT CONNECTED") para câmera e áudio,
  nas miniaturas e no Preview (nunca no ar); offline, o último quadro congelado não é desenhado por cima.
- O fechamento espera uma verificação em andamento (`waitForDeviceCheck`).
- Testado: projeto do usuário com a placa UC3300S1 e a Studio 2+ desconectadas: CAMERA e LINE IN mostraram OFFLINE
  (miniatura e Preview), TRILHAS (dispositivo presente) normal. Selftest novo "dispositivo desconectado aparece
  OFFLINE" (id inexistente) PASS. **Não testado**: religar o aparelho (volta sozinho) — não havia como plugar aqui.

## Avisos (Toast) no canto de baixo à direita (2026-11-23)

- Pedido do usuário: "esses toasts é bom aparecer em algum lugar que não atrapalhe… canto inferior direito em cima
  dos ícones… todos os toasts". `Toast.cpp`: todos aparecem no canto inferior direito da janela, logo acima da
  fileira de ícones (no Title Designer, no mesmo canto). Conferido na tela com um aviso de erro de streaming.

## Queda do selftest não reproduzida (2026-11-23)

- Uma rodada do `--selftest` caiu (falha de segmentação) logo depois de "SRT/NDI: desligar a saída não trava", na
  passagem para os testes de Photos. As duas rodadas seguintes, com o mesmo executável, deram 115 PASS. Não tem
  relação com o streaming (o selftest não transmite). Causa não achada; ficar de olho.

## Vigia da interface (2026-11-27)
`UiWatchdog.*`: um timer na thread da interface marca "viva" a cada 100 ms e uma thread própria confere; parada de
mais de 250 ms vai para o log ("the interface was busy for N ms"). Serve para separar uma parada de verdade de um
aviso do sistema ("não está respondendo") depois de um evento. Ver docs/31 (GNOME).

## Teste de estresse com o projeto real (2026-11-28)

`scripts/stress-test.py`: um "operador automático" pela API (Preview, Cut, transições, overlays com títulos, texto
dos títulos, itens de List, play/pause, volume, FTB, rajadas de cortes), sempre gravando; com `--streams` também
os 3 canais de transmissão e a Fullscreen. Mede 4×/s os quadros perdidos (`<frames>` do XML da API), memória,
CPU e o tempo de resposta da API (que roda na thread da interface), e liga cada quadro perdido aos comandos de
logo antes. Roda numa **cópia** do projeto (`XDG_CONFIG_HOME` / `XDG_DATA_HOME` apontando para cópias), nunca
no do operador; as transmissões vão para receptores RTMP locais (`ffmpeg -listen 1`).

Projeto do usuário para a transmissão (14 entradas: microfone, vídeo, 4 layouts com layers, 2 Video Calls, 2
Lists, 3 títulos com Data Source, imagem) e uma versão pesada (25 entradas: + 6 Lists, 4 vídeos, um quadro com 4
Lists tocando nas layers), 1080p60.

| Rodada | Quadros perdidos (render) | Memória | Observação |
|---|---|---|---|
| 1: projeto real, 10 min, gravando | 79 | 2,5 → 2,9 GB | 0 erros, API < 3 ms |
| 2: pesado, 15 min | 143 | 4,7 → 5,7 GB (subindo) | quase sempre logo depois de Next/Previous/Restart numa List |
| 3: pesado + 3 streams + gravação + Fullscreen, 15 min | 140 | 5,5 → 7,2 GB (subindo) | as 3 transmissões a 60 fps no receptor, sem cair |
| 5 (com as correções): igual à 3, 20 min, ~2100 comandos | **0 durante a operação** (48 só ao ligar/desligar os 3 streams + gravação + Fullscreen juntos) | 4,1 → 4,6 GB, estável | 0 erros, API máx. 164 ms |

O que foi achado e corrigido:
- **Quadro perdido a cada troca de item de List** (~0,4 por troca). Medido por partes: não era abrir nem fechar
  o vídeo (a atualização da fonte < 3 ms), e sim a thread de vídeo esperando 20–55 ms para entrar no contexto
  gráfico. A thread do player (`obs_source_set_video_frame`, o quadro mostrado de um vídeo pausado/procurado, que a
  List usa ao deixar o item seguinte pronto) entrava no contexto gráfico para enviar a textura; o contexto GL
  mudava de thread e, ao voltar, a thread de vídeo esperava a GPU. Agora o quadro só é copiado (trava própria) e a
  thread de vídeo envia a textura no próximo desenho (patch 0013). 180 trocas: 76 → **0** quadros perdidos.
  O tamanho da fonte vem desse quadro já no tick (patch 0015): sem isso, um vídeo aberto pausado ficava preto até
  o play (a cena não desenha fonte de tamanho 0, e o envio só acontecia no desenho).
- Também: o vídeo trocado é fechado numa thread de limpeza (patch 0014), não no tick da thread de vídeo (esperava
  a thread de decodificação e desmontava o decodificador de hardware).
- **Memória subindo** (~50 MB/min com muitas Lists): arenas do malloc do glibc, uma por thread de decodificação,
  que ele quase não devolve. `mallopt(M_ARENA_MAX, 4)` no início do `main` (Linux): estabiliza, sem custo em
  quadros. Com 1000 cortes seguidos entre layouts a memória já ficava estável (não é vazamento).
- API: `<frames rendered renderLagged encoded encodeSkipped outputDropped/>` no XML e Fullscreen / FullscreenOn /
  FullscreenOff (docs/15).

Ainda: ligar os 3 streams + gravação + Fullscreen ao mesmo tempo custa ~10–25 quadros (encoders NVENC e janelas
de tela cheia criados juntos). Ao vivo isso é uma vez, antes de ir ao ar. Não medido: Video Call com convidado
durante o estresse (as 2 entradas de chamada estavam sem convidado), Windows.

## Zerar as estatísticas (2026-11-29)

- **Onde**:
  - clicar em **Drops** na barra de status;
  - botão **Reset Statistics** na janela Performance;
  - função da API **ResetDrops** (Stream Deck, atalho).
- **O que muda**: os quadros perdidos (render / encode / saída) mostrados voltam a contar do zero, e o vermelho de
  perda recente apaga.
- **Log**: grava quanto havia antes de zerar.
- **API**: o `<frames>` do XML continua contando desde a abertura (para quem mede de fora).

## Som de inputs mudos na gravação, no stream e no NDI (2026-11-29, patch 0016)

- **Sintoma** (visto no NDI): o som dos vídeos de uma List, com o áudio desligado e fora do Master, saía no NDI.
- **Medido**: com o Master mudo, a gravação saía a -10 dB em vez de silêncio. Bastava uma List tocando numa layer
  do input no ar.
- **Causa**:
  - um encoder com redução de tamanho na GPU (o retorno da Video Call em 1280x720) cria na libobs uma mistura
    "só de encoder" que usa a mesma visão principal;
  - o laço de áudio da libobs percorria essa visão duas vezes e marcava todas as fontes como "duplicadas";
  - a libobs mistura direto, como raiz, toda fonte marcada como duplicada, fora do mixer do obsMix. Assim
    entravam no mix 0 (gravação, stream, NDI) os inputs mudos, os convidados e até as saídas do mixer;
  - também empurrava o buffer de áudio da libobs para 128–256 ms, por causa das chamadas.
- **Correção** (patch 0016, `obs-audio.c`): cada visão é percorrida uma vez só, primeiro as misturas com áudio.
- **Medido depois**: fontes misturadas direto: 29 → 11 (Program, overlays, FTB e o mixer do obsMix). Gravação com
  o Master mudo: -91 dB.
- Achado com o gdb no processo rodando (`obs->audio.root_nodes`).

## Drops "indo para a lua" depois de trocar o formato de vídeo (2026-11-30)

- **Sintoma**: o número do meio dos Drops (codificação) virava bilhões. Visto no selftest, que troca o frame rate.
- **Causa**: a troca de formato cria uma saída de vídeo nova, e os contadores dela começam do 0. O obsMix subtraía a
  base antiga, e o número sem sinal dava a volta.
- **Correção**: `shownFrameStats` recomeça a base quando o contador fica menor que ela.
- **Selftest**: os Drops ficam em números normais depois de uma troca de formato.

## Saída travando com janela escondida ou monitores mudando (Linux, 2026-12-01)

Sintoma: surtos de quadros perdidos (até ~60 por segundo, a saída a ~1 quadro/s) ao mexer na configuração de
monitores do GNOME, e drops "do nada" ao ir para outro programa. A GPU caía para ~4 %: o obsMix não estava
sobrecarregado, estava esperando.

Causa (pilha da thread `libobs: graphics` com gdb): `gl_x11_egl_device_present` → `eglSwapBuffers` (NVIDIA,
`libnvidia-egl-xlib`) → `xcb_wait_for_special_event`. No XWayland, a troca de buffers de uma janela espera o
compositor, que para de responder enquanto a janela não é mostrada (coberta, minimizada, monitores sendo
reconfigurados): cerca de um quadro por segundo. As janelas de vídeo (Preview, PGM, prévias, Fullscreen) eram
desenhadas e trocadas na mesma thread que monta a saída, então NDI, RTSP, gravação e stream esperavam junto.

Correção (patches OBS 0018 e 0019, `libobs-opengl/gl-x11-egl.c`):
- cada janela tem uma thread `libobs: present` com um contexto EGL compartilhado, dona da superfície da janela;
- a thread de vídeo desenha a janela numa textura (o "framebuffer padrão" da janela, `gs_swap_chain::default_fbo`)
  e entrega com uma fence; a thread de apresentação copia para a janela e troca;
- enquanto o quadro anterior não foi trocado, `gs_is_present_ready()` diz não e a janela é pulada naquele quadro:
  só a prévia escondida para de atualizar;
- a textura é **sRGB** (`GL_SRGB8_ALPHA8`, patch 0019), como o buffer da própria janela: a libobs desenha com
  `GL_FRAMEBUFFER_SRGB` ligado, e numa textura RGBA8 as cores ficavam lineares (tudo escuro nas janelas do obsMix:
  barras de 75 % com cinza 129 em vez de ~191). A cópia para a janela é byte a byte;
- ao fechar uma janela, nunca se espera a thread (ela pode estar presa numa troca): ela apaga a textura, o contexto
  e a superfície quando termina.

Testado: janela principal minimizada por 15 s → 900 quadros, 0 perdidos (antes: a saída a ~1 quadro/s); prévias
certas e voltam a mexer ao restaurar; cores conferidas pelas barras de uma placa de captura (branco 253, amarelo
252/239/0). **Falta**: o teste do usuário mudando os monitores com a correção; o
selftest completo.

Também medido: a placa USB de captura e a troca de monitores **não** deixam a placa de som muda (docs/23).

Depois (patch 0020 + `ObsDisplay::renderSize`): no Linux as janelas de vídeo desenham no máximo na resolução do
projeto (mantendo a proporção da janela) e a cópia final amplia; o Fullscreen 4K de um projeto 1080p desenha
1920×1080. Medido: **não mudou os drops** (Render Time ~12 ms com ou sem; o Fullscreen soma ~20 % de GPU, que é
do compositor). Sobra um quadro perdido a cada **8,55 s**, regular, com ou sem Fullscreen (às 17:03, antes do
patch 0018, era ~1 a cada 28 s): **causa ainda não achada**; próximo passo, comparar com a thread de apresentação
desligada.

**Show de 2026-12-01 com essa versão** (log de 19:05 às 22:22): stream de 2 h 41 min sem cair, 96 quadros perdidos
na renderização em 581 254 (0,0 %), 0 na saída; o pinga-pinga de 8,55 s não apareceu (era da sessão aberta antes,
sumiu ao reabrir); a placa de som não ficou muda nenhuma vez.

**Depois do show (2026-12-02):**
- Chave para voltar atrás sem recompilar: `OBS_X11_PRESENT_THREAD=0` apresenta as janelas na thread de vídeo, como
  antes (sem a thread própria, sem a cópia ampliada; o `ObsDisplay` volta a desenhar no tamanho da janela).
- Selftest alternando com e sem a thread: com ela, "List sem perder quadros" perdia 1 e o envio SRT/NDI/RTSP 6–7;
  sem, 0 e 1–2. Duas causas achadas e corrigidas (patch 0018):
  - um `glFlush` por janela (≈20 por quadro): agora as janelas do quadro vão juntas, num só flush ao sair do
    contexto (`send_queued_presents`). List voltou a 0 perdidos.
  - a textura da janela era recriada a cada mudança de tamanho, apagando a velha na thread de vídeo (medido até
    46 ms): agora ela só cresce (passos de 256 px, o quadro fica no canto) e a velha é apagada pela thread da janela.
- O que sobra no envio SRT/NDI/RTSP vem de **criar uma janela de vídeo** (entrada nova): 30–85 ms dentro do driver
  NVIDIA no XWayland (criar a superfície e o primeiro make current nela), **com ou sem a thread** (medido: 23–31
  quadros perdidos no teste da legenda sem a thread, 19–32 com). Esperar o primeiro make current da thread dentro
  da criação não mudou nada (descartado). Ao vivo: adicionar entrada no ar pode perder 1–9 quadros, como antes.
- **Ainda em aberto:** o teste "SRT/NDI/RTSP: sem perder quadros enquanto envia" segue perdendo 6–7 com a thread
  (1–2 sem), nas 4 rodadas depois das correções; as perdas caem quando as entradas SRT e NDI do teste entram (cada
  uma cria uma janela de vídeo enquanto 3 encoders e o NDI estão enviando). Não achado o porquê da diferença.
  "NDI: fluido com rede irregular" falha às vezes, com ou sem a thread.

**Ligar o Fullscreen perdia 6–12 quadros (2026-12-02, Linux, monitor 4K em pé):** a janela era criada e destruída a
cada vez. Medido: um ffplay em tela cheia no mesmo monitor não perde nenhum, então era do obsMix. Agora a janela do
Fullscreen fica escondida ao desligar (sem desenhar: `ObsDisplay::setDrawing(false)`) e volta direto para tela cheia
quando o monitor é o mesmo (passar por janela normal antes redimensionava a imagem duas vezes); é destruída só ao
fechar o obsMix. Medido com o projeto do usuário, ligando/desligando pela API 5 vezes: a 1ª vez depois de abrir
perde 11 (a janela nasce), as outras 1–2; desligar 0–2. Não testado: sair com triplo clique e trocar o monitor
do Fullscreen em Settings com essa mudança.

**A primeira rolada dos inputs perdia ~20 quadros (2026-12-05, Linux):** o monitor de cada input fora da tela só
era criado quando aparecia (`isExposed`), e criar a janela de vídeo segura a thread de vídeo — o Output perdia o
quadro. Agora o monitor é criado assim que o input existe e está visível, mesmo fora da tela, ou seja, na abertura
(as perdas da abertura não contam). Medido com o projeto do usuário, app recém-aberto, 3 roladas para baixo e para
cima: 20 antes, 0–1 depois; as perdas da abertura subiram de ~95 para ~130 (não contadas). Testado: parar de desenhar
os monitores fora da tela não diminuiu as perdas com o app parado (descartado).
- **Perdas com tudo parado (0–7 a cada 20 s, ~36 em 8 min), achado o motivo:** medindo cada quadro atrasado, o
  tempo ia no desenho das saídas (11–25 ms antes do Output), não nos monitores; eram as janelinhas dos inputs a
  60 fps copiadas entre as placas do notebook híbrido (sessão Wayland, obsMix no XWayland), que só eram reduzidas a
  30 fps no X11. Agora a 30 fps também no Wayland (docs/31): parado, 0 e 0 em 120 s (antes 19 e 2).
  Adicionar input no ar ainda cria o monitor na hora (1–9 quadros, como antes).

## A tela não apaga com o obsMix aberto (2026-12-05)

- No TriCaster a tela apagou no meio do selftest: a proteção de tela do X (10 min sem mouse/teclado). Ao vivo o
  operador pode ficar 10 min sem mexer e perderia o multiview. O obsMix agora pede ao sistema para a tela não apagar
  nem dormir enquanto está aberto (`os_inhibit_sleep_*` da libobs no `main.cpp`: Linux = ScreenSaver por D-Bus e
  `xdg-screensaver reset` a cada 30 s; Windows = tela sempre ligada).
- Conferido com a proteção de tela em 40 s: aberto mais de 1 min sem mexer, o tempo parado do X nunca passou de ~30 s.
  (Com 40 s ela ainda pode apagar uma vez antes do primeiro reset; com os 10 min normais, não.)
- Na máquina do TriCaster o apagamento também foi desligado no sistema (XFCE: Gerenciador de energia, "blank-on-ac" = 0).

## Restart depois do fim de um vídeo sem Loop (2026-12-14)
- O usuário: um vídeo sem Loop tocado até o fim; Restart voltava a linha do tempo, mas a imagem ficava no último
  quadro (o certo é a imagem acompanhar a linha do tempo: o início dele é preto, tinha que ficar preto). Depois, o
  1º Play só trazia a imagem do início e era preciso um 2º Play para tocar.
- Causa: o obsMix pausa o vídeo um pouco antes do fim, mas o player já leu o arquivo até o fim e guarda essa marca.
  Um seek (Restart, clique na linha do tempo) não limpava a marca: pausado, nada era lido depois do seek. No Play,
  o player achava o fim na hora, voltava ao início e parava.
- Correção no player do OBS (patch 0027): a marca de fim é limpa a cada seek que deu certo.
- Medido pela API e na tela, com o vídeo do usuário (6,5 s): antes, depois do Restart a imagem do fim (brilho 13) e
  o 1º Play parado; depois, a imagem do início (preta) e o 1º Play tocando. Clique no meio da linha do tempo depois
  do fim: a imagem daquele ponto, e o Play toca.
- Selftest "video sem Loop no fim: Restart volta a imagem ao inicio e o 1o Play ja toca" (`SelfTestAssets.cpp`,
  também em `OBSMIX_SELFTEST_ONLY=assets`): falha sem o patch, passa com ele. Selftest completo no Linux: 193 PASS,
  1 FAIL que já falhava antes (quadros perdidos ao enviar SRT/NDI/RTSP nesta máquina).
