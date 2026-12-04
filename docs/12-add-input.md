# Etapa 12 — Add Input ("Input Select")

Pedido: "veja como é ao adicionar o input... quero parecido... pode ser o que temos de input no momento, aos poucos vamos implementando os outros... mas o estilo quero igual".

Referência: a janela **Input Select** do programa de referência, vista no programa de referência do usuário (só a janela de Add Input aberta, páginas olhadas, Cancel; nada foi adicionado nem alterado no projeto dele).

## Como é

- **Add Input** abre a janela *Input Select*:
  - Tipos de entrada à esquerda, em fundo preto; o tipo escolhido fica verde.
  - A página do tipo fica à direita, em fundo branco.
  - Embaixo: **Number**, **OK** e **Cancel**.
  - O tamanho é o mesmo do programa de referência.
- A janela abre no último tipo usado. A seta **▴** ao lado de Add Input abre direto num tipo.
- **Só aparecem os tipos que o obsMix já tem.** Os outros entram na lista quando forem implementados.

| Tipo | Página |
|---|---|
| **Video** | Faixa preta de instrução, caminho + **Browse**, lista dos arquivos abertos antes (clique escolhe, duplo clique abre), **Clear** limpa a lista |
| **List** | Lista de arquivos (arrastar reordena), **Add / Remove / Clear**, **Shuffle**; ao dar OK abre o painel List para editar, como no programa de referência |
| **Camera** | **Camera:** (em negrito), **Resolution:** e **Frame Rate:** com o que o dispositivo oferece, mais a opção "Padrão do dispositivo" |
| **NDI** | Aba verde **Network**, logo NDI, fontes agrupadas por máquina em quadros (duplo clique adiciona), **Low Bandwidth Mode**; campo de IPs extras (do obsMix) |
| **Image** | Igual ao Video, para uma imagem |
| **Colour** | **Colour** (quadrado da cor + botão do seletor) ou **Transparent** |
| **Web Browser** | **URL**, **Width**, **Height**, **Transparent Background**, lista de endereços usados, **Clear** (sem campo CSS, a pedido) |

- **Blank** (primeiro item do menu ▴ ao lado de Add Input): cria na hora, sem abrir a janela, uma
  entrada transparente chamada "Blank". Serve de tela vazia para montar o que quiser com as Layers (docs/16).
  No programa de referência o Blank também é uma entrada do tipo Colour; aqui é uma Colour transparente (`Engine::addBlankInput`).
- **Number**: a posição da nova entrada (padrão: a última). Escolhendo outro número, as entradas dali para frente andam uma casa, e os quadros e o mixer seguem a nova numeração.
- **Não implementado ainda**, por isso fora da lista:
  - os outros tipos do programa de referência (DVD, Stream/SRT, Instant Replay, Image Sequence, Video Delay, Photos, PowerPoint, Audio, Audio Input, Title, Virtual Set, Video Call, Zoom, Telestrator);
  - as abas OMT e Local Desktop Capture do NDI;
  - Colour Bars;
  - as opções "Video contains Alpha Channel" e "Video is Interlaced";
  - Browser Version e "Disable GPU Acceleration".
- **Miniaturas NDI**: cada fonte mostra uma imagem dela (foto parada, como pedido pelo usuário: "não precisa ser movimento").
  - `Ndi::Previews` abre, numa thread própria, um receptor no stream de prévia do NDI (o de menor banda), pega 1 quadro, reduz e fecha o receptor.
  - Só funciona enquanto a página NDI está aberta. Até a imagem chegar, aparece um monitor.
  - Testado com "programa de referência - Output 1": a imagem aparece em ~2 s; o obsMix seguiu respondendo e os Drops ficaram em 0/0/0.
  - Selftest: 3 falhas de "audio sem estalos" seguidas, depois 3/3 PASS com o mesmo código. A versão anterior deu 2/2 PASS no meio delas. É o estalo intermitente com o programa de referência aberto (docs/10); o selftest não executa esse código.

## Código

- `AddInputDialog.*`: a janela. Cada página tem um "criador" que monta a entrada ou explica o que falta (a janela não fecha).
- `EngineAdd.cpp`: criação de cada tipo no motor (`addFileInput`, `addCameraInput`, `addNdiInput`, `addColourInput`, `addBrowserInput`) e `moveInput` (Number). Arrastar arquivos para a janela também usa `addFileInput`.
- `Engine::cameraResolutions` / `cameraFrameRates` (Engine.cpp) perguntam ao plugin da câmera, como a própria janela do OBS faz. Só no Windows por enquanto.
- `Icons`: glifos Video, List, Image, Colour, Browser.
- O histórico (até 20 itens) fica no registro, em `addInput/history/{video,image,browser}`.
- **Lista de câmeras:** os drivers são consultados na thread da interface, só ao abrir a página Camera. A interface pode parar por um instante; o Output não para, porque roda em outra thread.

## Testado (2026-11-11, `--demo`)

- Todas as páginas conferidas na tela, lado a lado com as do programa de referência.
- **Colour → Transparent com Number 1**:
  - a entrada entrou como 1 e as outras andaram uma casa (quadros e mixer);
  - Drops 0/0/0.
- **NDI**: a fonte "programa de referência - Output 1" apareceu em "RAFA-NEO-261026"; duplo clique adicionou a entrada, com imagem.
- **Camera**:
  - a webcam listou 1920x1080, 1280x720, 640x360 e 640x480; em 1280x720, a Frame Rate listou 30;
  - com OK, o log confirmou "resolution: 1280x720, fps: 30.00", e a imagem apareceu no quadro.
- **Video**: caminho digitado + Enter adicionou o arquivo; ao reabrir, ele estava no histórico; Clear limpou.
- `--selftest`: 11/11 PASS.
- **Não testado na tela**:
  - List e Web Browser pelo OK;
  - a página NDI sem o runtime NDI instalado (deve mostrar o aviso no lugar da lista).

## Web Browser: interagir com a página (2026-11-11)

Pedido: "webbrowser precisa ter a opção de mexer na tela".

- No menu da entrada (botão de engrenagem vermelho ou clique direito), **Interagir com a página...** abre uma janela com a página. Dá para clicar, rolar, digitar, fazer login etc.
- O que for feito ali é o que vai ao ar.
- No topo, uma barra de endereço com **Go** e **Reload**. Um endereço novo fica gravado no projeto.
- Código: `BrowserInteract.*`. Repassa mouse, roda e teclado à fonte (`obs_source_send_*`), com as mesmas contas da janela "Interagir" do OBS.
- **Corrigido:** a página não rolava. O navegador do OBS aplica por padrão o CSS `overflow: hidden`.
  - O obsMix aplica o seu próprio CSS, sem `overflow: hidden`, e a página rola.
  - O CSS é aplicado em `Engine::addInput` quando a entrada não tem CSS próprio, então vale também para projetos antigos.
- **Fundo branco:** página sem cor de fundo fica branca, como no navegador e no programa de referência (antes saía preta).
  - Para títulos e overlays em HTML, marque **Transparent Background** no Add Input.
  - CSS: `Engine::BrowserWhiteCss` / `BrowserTransparentCss`.
- **Efeito colateral:** uma página maior que a tela agora mostra a barra de rolagem também no ar.
- **Testado** (pt.wikipedia.org):
  - clique na busca + digitar "Cavalo" + Enter abriu o artigo;
  - a roda do mouse rolou a página;
  - a janela fecha sozinha se a entrada for fechada (pelo código, não testado na tela).

## Tempo embaixo do vídeo

- A linha de tempo dos monitores ficou menor e mais moderna:
  - antes: 18pt em negrito; agora 12pt, em fonte monoespaçada, sem os números "dançarem";
  - altura de 30 para 26 px;
  - separada por `|`;
  - tempo atual em branco, duração em cinza, tempo restante em âmbar com "−".
- O tooltip explica os três tempos.

## Arrastar do Explorer e soltar (2026-11-16)

Uma alternativa ao Add Input: arquivos e pastas soltos na janela do obsMix viram entradas.
- **Arquivo de vídeo** → Video.
- **Foto** → Image.
- **Arquivo de som** (mp3, wav, aac, m4a, flac, ogg, opus, wma, aif, ac3) → **Audio**:
  - usa o mesmo player do Video (play, loop, Mark In/Out, velocidade, mixer);
  - fica marcado como áudio (`obsmix_audio_file` nas configurações da fonte, `Input::audioFile`);
  - o Input Settings mostra "Audio";
  - nova página **Audio** no Add Input, como o "Audio" do programa de referência (MP3, WAV...). Antes, um mp3 entrava como Video.
- **Pasta** (só vídeos, só fotos, só sons ou misturada) → **uma List** com o nome da pasta e os arquivos dela, em ordem
  de nome, contando os números como números ("som 2" antes de "som 10"). Títulos e páginas web numa pasta ficam de
  fora da List.
- **Pasta sem nenhuma mídia** → ignorada, com aviso na barra de status.
- **Leitura numa thread de trabalho**: antes, a pasta era lida na thread da interface quando o mouse entrava na janela
  (uma pasta grande ou de rede travaria a tela); agora o soltar é aceito na hora e a leitura vem depois.
- O log registra cada item solto ("[obsMix] dropped: ... (folder|file)").
- **Entra na aba aberta** (2026-12-02): com uma aba colorida aberta, o arquivo e também a pasta (List) soltos entram
  nela; antes a pasta ia só para TODAS (sem categoria) e precisava ser arrastada para a aba. Testado no Linux (modo
  demo, soltar simulado com a aba 2 aberta: a pasta e o vídeo entraram na aba 2 e aparecem nela).
- **Testado**:
  - na tela, com um arrasto de verdade do Windows (o mesmo mecanismo do Explorer: `DoDragDrop`) de quatro pastas, uma
    pasta vazia, um som, uma foto e um vídeo. Resultado: quatro List, Audio, Image, Video e o aviso da pasta vazia;
  - `--selftest`: "arquivo de áudio entra como Audio (e volta do projeto); tipos da pasta solta" (82 verificações,
    todas PASS).
- **Não testado**: pasta de rede; arrastar do Explorer à mão (feito por programa, com o mesmo mecanismo).

## Camera (captura) sem travar; Audio da captura (2026-11-22)
"Quando adiciono uma captura dá uma travada... o ideal seria vir como None... ler em background... precisa ter a
opção de escolher a fonte de áudio... e inserir apenas a imagem, áudio None, nem cria o canal de áudio."
- Antes: ao abrir a página, a lista de dispositivos era pedida na thread da interface e já se escolhia a primeira
  câmera, cujas resoluções eram lidas na hora (o driver abre o dispositivo: com placa de captura, segundos parado).
- Agora: **Camera começa em None** (nada é aberto até escolher); a lista de câmeras e de áudios e as resoluções /
  frame rates são pedidos em thread própria com COM (`Engine::askDevices`, que o fechamento do app espera), com
  "Looking for cameras..." / "Reading..." enquanto isso; resposta velha é descartada.
- **Audio:** "None (picture only)" — sem áudio: a captura recebe `use_custom_audio_device` com dispositivo vazio
  (o plugin não abre som) e `obsmix_no_audio` (o input não ganha canal no mixer: `Input::noAudio`,
  `AudioEngine::addInput(source, withAudio)`); "The device's own audio" (padrão, como antes); ou qualquer entrada
  de som do sistema (`audio_device_id` da captura, lista `Engine::cameraAudioDevices`).
- Medido no `--demo` (mensagens à janela a cada 50 ms, maior demora de resposta): abrir o Add Input na página
  Camera 120 ms (montar o diálogo); escolher a webcam ACER (lê as resoluções) 6 ms; criar o input 89 ms. Webcam com
  Audio None: sem volume no XML da API (o mesmo teste do mixer). Selftest 114 PASS.
- Não testado: com a placa de captura do usuário (UC3300S1, não conectada hoje) e trocar o áudio de uma captura
  já criada (só no Add Input por enquanto).

### Change de uma captura: o dispositivo é solto (2026-11-22)
"Se eu for dar um change em dispositivos de captura, dar um aviso que o dispositivo ficará offline e desabilitar ele...
às vezes precisamos apenas mudar uma resolução ou frame rate, mas se não desativar fica travado."
- Input Settings > Change num input Camera: aviso "While you change it, <nome> goes OFFLINE" (Change / Cancelar).
  Confirmado: `Engine::releaseDevice(input, true)` usa o `activate(bool)` do próprio DirectShow (fila na thread
  dele, não espera) → o input mostra OFFLINE (`Input::released`), a verificação de dispositivos não o reabre, e
  `inputUsingCamera` não o conta como "já aberto". O Add Input de troca já vem com o mesmo dispositivo escolhido e
  lê as resoluções em segundo plano. OK → troca (Engine::replaceInput); Cancel → `releaseDevice(false)`, volta como
  estava. Uma captura sempre abre ativa ao carregar (se o app parar no meio, não fica desligada).
- Testado no `--demo` com a webcam ACER: aviso, tile OFFLINE, ACER já escolhida; Cancel reabriu (imagem volta);
  Change para 1280x720 + OK: o input 8 novo abriu em 1280x720 com imagem; maior demora da janela 171 ms.
  Selftest 114 PASS. Não testado com a placa de captura do usuário (não conectada hoje).
- Carregando à vista ("deixar o select disabled e uma bolinha rodando"): enquanto procura os dispositivos, Camera e
  Audio ficam desabilitados com um `Spinner` (Widgets.*: arco azul girando, timer de 33 ms só enquanto aparece) ao
  lado; ao ler os modos de um dispositivo, Resolution e Frame Rate idem. Ao terminar, o foco volta para Camera.

### Controles da câmera: exposição, branco, foco... (2026-11-27, Linux)
"Nas webcams, a opção de abrir aquele aplicativinho que tem no OBS, pôr no modo manual, ajustar cor, branco, foco"
(funciona na C920).
- Input Settings (⚙) de um input Camera > página **Camera**: a imagem da câmera em cima e, embaixo, os controles que
  o driver oferece, agrupados como ele os agrupa (User Controls / Camera Controls). Valores: slider + número + Reset;
  liga/desliga ("White Balance, Automatic", "Focus, Automatic Continuous"): caixa; opções ("Auto Exposure: Manual
  Mode / Aperture Priority", "Power Line Frequency: 50 / 60 Hz"): lista. Um controle que o driver ignora no
  momento (tempo de exposição com a exposição automática ligada) fica cinza e volta quando o automático é desligado.
  **Defaults** volta tudo ao padrão da câmera.
- Linux: controles V4L2 (`CameraControls.*`), lidos e gravados numa thread de trabalho pelo próprio `/dev/videoN`
  (a captura continua rodando). Mudanças rápidas (arrastar um slider) são juntadas: só o último valor de cada
  controle é gravado. Os modos automáticos são gravados antes dos valores manuais.
- **Salvos no projeto** (`obsmix_camera_controls` nas configurações do input) e **gravados de novo** 1,5 s depois de
  a câmera abrir (ao abrir o projeto) e depois de um Reset / reconexão (câmera desplugada e plugada volta nos
  padrões dela). O próprio OBS no Linux não reaplica: a câmera voltava no automático.
- Windows: a página tem o botão **Camera Settings...**, que abre a janela de configuração do driver ("Configurar
  vídeo" do DirectShow, `video_config`). Não testado no Windows.
- Testado pelo usuário com a C920 (exposição, branco, foco, com a imagem mudando na hora).

## Áudio de input novo: tudo desligado; "Audio Visible in Mixer" (2026-12-04)

Pedido: um vídeo adicionado durante a transmissão saiu tocando som alto. "Na dúvida vem tudo desligado e o usuário
ativa se quiser."

- **Todo input novo com som** (vídeo, música, List, câmera, NDI, Audio Input...) entra **mudo**: **Audio desligado**,
  **Auto desligado** e **sem M** (sem nenhum bus). O operador liga o que quiser no bloco ou no mixer.
  - `AudioEngine::addInput`: `on = false`, `follow` = Settings → Audio → Automatically Mix Audio (desligado por
    padrão), buses = Settings → Audio Outputs → **Default Bus for New Inputs**, agora **None** por padrão (chave nova
    `audio/newInputRouting`, para o "Master" gravado antes não voltar).
  - Audio Input também entra desligado (antes entrava ligado, docs/23).
  - Projeto aberto, clonar input: continuam como foram salvos.
- **Add Input → Video** e **List**: caixa **Audio Visible in Mixer**, já marcada. Desmarcada, o input entra só com
  imagem: sem canal no mixer e sem VU (`obsmix_no_audio`, como a câmera com Audio "None"); a List guarda isso no
  projeto (`noAudio`).
- O `--selftest` faz os inputs dele já ligados no Master (`setTestNewInputs`, não salvo), para os testes de som
  continuarem ouvindo; duas verificações novas conferem o padrão mudo e a caixa desmarcada.
- Testado: `--selftest` no Linux, 150 PASS, 1 FAIL já conhecido ("sem perder quadros enquanto envia", docs/09),
  captura de tela pulada (Wayland). Não testado: a caixa clicada na janela de verdade.
