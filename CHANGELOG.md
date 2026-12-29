# obsMix — o que mudou

Cada versão nova aparece no obsMix (botão UPDATE em cima, ou ? > Check for Updates).

## 1.0 beta 20 (build 20) — 2026-12-29

- **ptzBridge** (**Settings > ptzBridge**): as câmeras PTZ da rede do evento acessadas de longe pelo ZeroTier, sem abrir
  porta no modem. O obsMix que está na rede das câmeras as acha sozinho e publica cada uma no endereço ZeroTier dele:
  controle VISCA, vídeo SRT e RTSP e a página web da câmera. Precisa do ZeroTier instalado nos dois computadores.
- **Add Input > SRT PTZ Camera**: acha sozinha as câmeras PTZ desta rede e as dos ptzBridges de outros obsMix. Escolhida
  a câmera, a imagem vem por SRT (ou RTSP) e o controle da PTZ já fica ligado, sem configurar nada.
- **SRT pelo ZeroTier com 800 ms**: endereço numa rede ZeroTier entra com latência de 800 ms (SRT PTZ Camera e
  Stream / SRT).
- **PTZ NDI move por VISCA**: ao adicionar uma câmera NDI, o movimento usa VISCA, como no RTSP, que é mais preciso; o
  PTZ do NDI fica só para câmeras sem VISCA.
- **Web Controller**: botão na barra da PTZ, embaixo do Preview/PGM, que abre a página web da própria câmera. A barra
  agora mostra **PTZ On** / **PTZ Off**, mais curto.
- **Stream / SRT**: uma câmera SRT adicionada por ali também liga a PTZ sozinha, se responder a VISCA.

## 1.0 beta 19 (build 19) — 2026-12-29

- **NDI sem travar**: a imagem NDI (câmeras PTZ inclusive) é recebida como nos monitores do próprio NDI, um quadro
  por quadro do Output. O atraso não cresce mais com o tempo nem com engasgo de rede, e as configurações de NDI da
  máquina (Reliable UDP) passam a valer.
- **RTSP e OMT**: o atraso não vai acumulando durante a transmissão (o relógio segue o menor atraso recente).
- **Stinger 1 a 4**: quatro Stingers no projeto. Qualquer botão de transição usa qualquer um (setinha do botão >
  Stinger N), e a API também (`Stinger1`..`Stinger4`).
- **Título como Stinger**: um `.gtzip` / `.obstitle` vira Stinger (entra e sai com as animações dele). Na janela do
  Stinger dá para trocar as imagens do título ou ligá-las a um Data Source.
- **Merge**: o mesmo input dos dois lados desliza da posição antiga para a nova.
- **Títulos**: recorte e borda suave; animação de grupo vale para o que está dentro dele. No **Editor de títulos**,
  uma barra como a dos editores de texto: fonte, tamanho, negrito, itálico, cor e alinhamento de cada campo (o
  arquivo do título não muda; **Original** volta ao desenho).
- **Lista**: a busca fica no alto do painel, depois o tempo da imagem (**Dur. img.**); **Sempre no topo** solta o
  painel numa janela acima das outras; o painel acompanha a Lista posta no Preview.
- **Atalhos**: cada um com **On** para desligar sem apagar.
- **API**: `SetOutputFullscreen` / `SetOutputFullscreen2` escolhem o que cada tela cheia mostra.
- **Plugins**: nova versão da interface de plugins. **Quem usa o plugin Leilão de Gado precisa instalar o plugin
  novo (1.1)** depois desta atualização; o antigo não abre mais.

## 1.0 beta 18 (build 18) — 2026-12-22

- **Apoie o obsMix**: no menu **?** e em **Settings > About**, uma janela para quem quiser ajudar o projeto: QR code do
  PIX, botão para copiar o código (copia e cola) e doação pelo PayPal (de qualquer país).
- **Muitos vídeos no ar pesam menos**: um vídeo de 60 quadros por segundo num projeto de 30 não copia mais da placa de
  vídeo os quadros que nunca aparecem (metade deles). Ajuda em computador mais fraco, com Wipe Deck ou várias Lists no
  ar.

## 1.0 beta 17 (build 17) — 2026-12-19

- **Plugins**: recursos que nem todo mundo usa agora se instalam à parte, cada um com o seu instalador. **Settings >
  Plugins** mostra os instalados, liga e desliga cada um e abre as configurações dele. Quem não instala nenhum não vê
  nada novo.
  - um plugin abre uma aba ao lado de List / Audio Mixer, que também solta em janela;
  - tem os próprios atalhos (teclado, MIDI ou Stream Deck, com a mesma ação obsMix Shortcut), separados dos do obsMix.
- **Campos de escolha e de número** com visual novo no app inteiro: seta fina e lista com mais espaço.

## 1.0 beta 16 (build 16) — 2026-12-17

- **Português (Brasil)**: o obsMix e o obsMix Controller em inglês ou português, escolhido em **Settings > Display >
  Language** (vale na próxima vez que o obsMix abrir). Os termos de corte ficam em inglês (Cut, Fade, Wipe, Stinger,
  Preview, Program, Output, Overlay, On / Off...); "List" vira "Lista".
- **Atalhos: Export... e Import...** no rodapé da página Shortcuts: leva os atalhos para outro projeto num arquivo
  `.obsshortcuts`. Cada atalho acha o input pelo nome (ou pelo número) no projeto novo.
- **Add Input**: o último item agora se chama **obsMix Connect**.

## 1.0 beta 15 (build 15) — 2026-12-17

- **Wipe Deck** (botão embaixo, ao lado de Assets): escolha de 2 a 8 vídeos das Lists do projeto, na ordem do clique,
  e **Create** faz um input novo com eles lado a lado, sempre em loop (sem som). Os wipes já criados ficam.
  - ao abrir já vem a List que está no ar, com o vídeo ativo dela (etiqueta NOW) escolhido como 1;
  - campo de filtro para achar o vídeo pelo nome; visualização em ícones grandes, pequenos ou lista;
  - embaixo: o modelo das janelas, o fundo (um input ou Asset do projeto), legendas das camadas e borda (preta, 65 %
    transparente, 5 px, para fora); **Reset** limpa a escolha;
  - **Edit Wipe** no menu do wipe (botão direito): troca ou inclui vídeos no mesmo input.
- **List acompanha a pasta (Sync with Folder)**: List feita de uma pasta (arrastada ou **Add Folder...** em Add Input >
  List) recebe sozinha os vídeos novos da pasta, no fim, só quando terminam de copiar; apagado da pasta sai. Desliga no
  botão direito da List. Escolhendo vídeos soltos, a List fica fixa.
- **Som não atrasa mais tudo**: quando um vídeo, a List ou um input ao vivo (NDI, câmera, chamada, SRT) engasgava, o
  som de todo o programa podia ficar até 1 s atrasado até reabrir. Agora só o som atrasado daquele input é descartado,
  e uma entrada com o horário sempre atrasado volta a soar no lugar.
- **Vídeos leem o arquivo antes**: disco ocupado não faz mais o vídeo engasgar; Play logo depois de abrir ou pausar não
  segura mais a imagem.
- **List: Restart** toca de novo o item atual (antes voltava ao primeiro da lista).
- **Mixer**: duplo clique no fader não leva mais o volume a 100 %.
- Bordas novas em Layers começam **para fora**.

## 1.0 beta 14 (build 14) — 2026-12-15

- **List: transição entre os itens.** Botão **Transition** ao lado de Interlaced: Cut, Fade (com duração) ou Stinger
  (vídeo e ponto de corte próprios da List). Vale para Next, Previous, duplo clique e Auto Next; fica salvo no preset.
  - no Fade, o item antigo fica parado na última imagem enquanto o novo entra já andando;
  - o Stinger da List toca sem som e só aparece com a List no ar; com Auto Next ele começa antes do fim do item.
- **Stinger com ponto de corte à vista**: a janela mostra o quadro do vídeo no momento do corte; arraste, digite os
  milissegundos ou ande quadro a quadro. Onde aparecem quadradinhos, o vídeo é transparente.
- **Remove** tira o vídeo do Stinger (na janela e no menu do botão de transição).
- **Stinger sempre por cima**: passa acima de todas as layers e dos 8 overlays; só o Fade to Black o cobre.

## 1.0 beta 13 (build 13) — 2026-12-14

- **PSD: todos os textos vêm editáveis.** Antes, texto com fonte não instalada ou com mais de uma cor entrava
  como imagem. Agora:
  - fonte que falta no computador: o texto fica editável com o nome da fonte do arquivo e usa outra até você
    instalar; ao abrir, o Title Designer mostra quais fontes faltam;
  - texto com várias cores ou fontes: editável, com o estilo da maior parte dele.

## 1.0 beta 12 (build 12) — 2026-12-14

- **PSD com degradê**: o degradê de preenchimento (Gradient Overlay) e o de borda (Stroke com degradê) vêm do
  Photoshop. No texto viram o degradê do próprio título (continua editável, dá para mudar as cores no Designer);
  na imagem ficam desenhados igual ao Photoshop. Linear, radial e refletido, com transparência.

## 1.0 beta 11 (build 11) — 2026-12-14

- **Title Designer abre arquivos do Photoshop** (.psd e .psb), em Open ou em Add Input > Title:
  - cada camada no seu lugar, grupos como grupos, camadas escondidas continuam escondidas;
  - **textos viram texto editável** (fonte, tamanho, cor, alinhamento, espaçamento, sombra e contorno), prontos
    para ligar a dados e trocar ao vivo;
  - imagens com máscara, recorte e efeitos (sombra, brilho, contorno, sobreposição de cor) iguais ao Photoshop;
  - texto com várias cores/fontes ou com uma fonte que não está instalada entra como imagem, igual ao original;
  - salve como .obstitle para usar como título.
- **Letter spacing** nas propriedades do texto do título.

## 1.0 beta 10 (build 10) — 2026-12-14

- **Layers**: layouts prontos revistos: dois de três em linha (no lugar do antigo), "Six, spaced" com janelas maiores
  e pouco espaço entre elas, janela grande com uma, duas ou três janelas à direita; 15 layouts que não eram usados
  saíram.
- **Janela principal**: a altura que você deixa entre Preview/PGM e os inputs fica guardada para a próxima vez.
- **Audio mixer**: botão direito no nome de um canal de input o minimiza numa faixa estreita (número e nome na
  vertical, vermelho escuro quando mudo); botão direito na faixa volta ao normal. Fica salvo no preset.
- **Video sem Loop** que tocou até o fim: Restart volta a imagem e o tempo para o começo, e o primeiro Play toca.
- **Triggers**: Video sem Loop dispara os OnCompletion ao terminar; as listas abrem presas ao campo.
- **OverlayInputXOff** tira o overlay na hora (sem transição); Out e Off aceitam um Input.
- **Title Designer**: caixa **Style** ao lado da fonte, com todos os estilos da família (Thin... Black, itálicos,
  Condensed...).

## 1.0 beta 9 (build 9) — 2026-12-11

- **SRT e obsMix Link**: numa rede que troca a ordem dos pacotes (ZeroTier, Wi-Fi), quem recebe espera o pacote
  atrasado antes de pedir de novo. Menos reenvio à toa (o sinal recebido deixa de usar quase o dobro do bitrate) e a
  conexão não fica mais laranja à toa.
- **SRT Connections**: "Lost" conta só o que faltou de verdade; laranja só acima de 0,5 % de reenvio; linha nova
  **Out of order** com o quanto a rede embaralha os pacotes.

## 1.0 beta 8 (build 8) — 2026-12-11

- **obsMix Controller**: os retornos (NDI, SRT, RTSP) soltam numa janela própria com **Pop out**: arrastar, aumentar,
  levar a outro monitor; duplo clique põe em tela cheia (Esc sai). **Put back** (ou fechar a janela) prende de novo na
  página. A página lembra da janela solta e a reabre no mesmo lugar.

## 1.0 beta 7 (build 7) — 2026-12-11

- **obsMix Controller**: nas listas de **Input** e de **Function** dá para digitar e filtrar (qualquer parte do nome,
  maiúscula ou não): "ptz" mostra só as câmeras PTZ, "input1" mostra as OverlayInput1...
- **obsMix Controller**: os **Hidden Inputs** (H1, H2...) aparecem sempre nas listas de input das ações, depois dos
  outros.

## 1.0 beta 6 (build 6) — 2026-12-10

- **obsMix Controller** (novo, vem junto no instalador): um programa à parte com uma página de botões, textos,
  placares, cronômetros, volumes, T-Bar e retornos de vídeo (NDI, SRT, RTSP) que controla o obsMix pela rede, sempre
  sincronizado. Abre pelo menu Iniciar, pelo menu vermelho do obsMix (**obsMix Controller...**) ou por um atalho na
  área de trabalho (opção no instalador).
  - **Exemplo de mesa de corte**: New > Example: telas Preview e Program, filas PROGRAM e PREVIEW com os botões 1 a 8
    (seguem o número do input), knobs de volume, T-Bar, CUT, FADE, REC/STR/FTB/FULL e F1–F4.
  - Cada botão pode ter uma **tecla do teclado** e uma **tecla do Stream Deck** (Properties > Find e apertar a tecla).
  - Acha o obsMix em todas as redes do computador (local, ZeroTier, VPN); dá para trocar o endereço em Connection.
  - Mostra também os **Hidden Inputs** quando você quiser (opção em Connection e no widget Inputs).
  - Volume como fader ou **knob redondo**; qualquer widget pode ficar **sem a caixa**; T-Bar no estilo do obsMix.
- **Plugin do Stream Deck** atualizado (ação obsMix Controller), instalado sempre junto; o app do Stream Deck é
  fechado e aberto de novo sozinho na instalação.

## 1.0 beta 5 (build 5) — 2026-12-10

- **List no ar sem tela preta**: voltar (Previous) ou clicar num vídeo fora da ordem não pisca mais preto; o vídeo
  novo é aberto antes, enquanto o atual continua tocando, e entra já andando (como o Next). O som entra junto, sem
  estalo.
- **Fullscreen**: dar OK em Settings (por exemplo depois de ligar NDI/SRT) não liga mais o Fullscreen sozinho.
- **Botão Fullscreen** em cima ocupa todo o espaço, com a setinha da mesma altura.

## 1.0 beta 4 (build 4) — 2026-12-09

- **Hidden Inputs**: com a aba Hidden aberta, o que você adiciona (Add Input, arrastar arquivo do Explorer, Blank,
  Output) entra direto nela.
- **Trocar de aba mais leve**: com muitos inputs, ir e voltar da aba Hidden (ou de qualquer aba) dava uma travadinha;
  as miniaturas que voltam a aparecer não refazem mais o ajuste de cor da tela uma por uma, e a troca é desenhada de
  uma vez.

## 1.0 beta 3 (build 3) — 2026-12-09

- **obsMix Link**: o input recebido tem a página **obsMix Link** no ⚙ — troque o Output, o som e a qualidade quando
  quiser; o outro obsMix passa a mandar o novo em poucos segundos.
- **obsMix Link**: a lista de som mostra todos os buses (A a G); os desligados no outro obsMix aparecem marcados
  (chegam mudos até serem ligados lá). Antes só aparecia Master quando o outro não tinha bus ligado.

## 1.0 beta 2 (build 2) — 2026-12-09

- **Atualização pelo próprio obsMix**: quando sai versão nova aparece UPDATE em cima; baixa enquanto você trabalha
  e instala quando você mandar (o obsMix fecha e abre de novo com o seu projeto). Nunca durante gravação/stream.
- **obsMix Link** (Add Input > obsMix): um obsMix recebe um Output de outro obsMix da mesma rede (ZeroTier ou rede
  local), com o Master ou um bus, por SRT com 800 ms de latência, sem digitar IP nem porta. Os dois precisam desta
  versão.
- O Link funciona sem liberar nada no firewall do Windows (SRT Rendezvous; portas 29700–29799, longe das 9000+
  usadas à mão).
- **LINK** em cima (verde / laranja / vermelho) e janela **SRT Connections** (clique em LINK ou SRT): cada conexão
  SRT com Mbps, ping, pacotes perdidos, reenviados, atrasados (imagem quebrada) e gráfico dos últimos 2 minutos.
- **Saída SRT**: Audio Source por saída (Master ou um bus ligado).
- **Atalhos**: várias ações na mesma tecla, em ordem; cada ação numa linha com seletores (função com busca, input,
  valor).
- **Stream Deck** (plugin 1.0.2): inputs escondidos (H1, H2...) na lista e no tally, funções HideInput/ShowInput;
  espaços chegam certos.
- **Vídeos**: HDR de celular não fica mais preto, vídeo em pé fica em pé e com som, .ts/.m2ts mostram a imagem desde o
  começo.
- **Layers**: mais 27 layouts prontos (2, 3, 6, 7 e 9 janelas).
- O instalador ficou bem menor: o LibreOffice (para PowerPoint) é baixado na instalação só se você marcar.

## 1.0 beta (build 1) — 2026-12-08

- Primeira versão distribuída.
