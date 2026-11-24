# Etapa 5 — Ícones do programa de referência, seek bar e arrastar arquivos

## Ícones (`src/Icons.cpp`)

Ícones vetoriais desenhados com QPainter (glifos brancos e sólidos), em vez de emoji, para ficarem iguais em Windows, macOS e Linux e nítidos em qualquer escala:
play, pause, anterior, próximo, loop, engrenagem, monitor, lupa, alto-falante (ligado/mudo), fones, fechar, Auto (setas), menu, estatísticas, multiview, câmera, cadeado, barras de cor, layout.

Onde aparecem:
- Transporte dos monitores: ⏮ ⏭ ▶/⏸ (⏮ ⏭ ainda sem função).
- Cabeçalho dos monitores: barras de cor, layout, engrenagem (a engrenagem abre o menu da entrada).
- Bloco de entrada: X no cabeçalho; loop (fundo verde quando ligado), play/pause, monitor, engrenagem em fundo vermelho.
- Busca de entradas: lupa.
- **Sem dicas (tooltips)** desde 2026-11-15, a pedido do usuário: as ~150 chamadas `setToolTip` saíram do código
  (e o parâmetro de dica dos ajudantes de botão), e o `main.cpp` bloqueia `QEvent::ToolTip` no app inteiro, inclusive
  as dicas próprias do Qt. Testado: mouse parado 2,5 s sobre Settings não mostra nada; `--selftest` 73 PASS.
  O que só aparecia em dica e se perdeu: o detalhe das conexões SRT no indicador da barra (continua em
  Settings > Outputs), o motivo de um arquivo faltando no Open Preset (a linha continua vermelha) e o valor do botão
  de volume dos fones.
- Mixer: engrenagem, Auto, alto-falante (verde ligado / vermelho mudo), fones; botão giratório dos fones desenhado como o do programa de referência (`Knob`).
- Barra inferior: engrenagem antes de Record, External, Stream, MultiCorder e PlayList; à direita menu (vermelho), estatísticas, multiview, foto e cadeado (ainda sem função).

## Seek bar (`src/Widgets.cpp`, `SeekBar`)

Visual do programa de referência: marcas de escala, trilho cinza, puxador com contorno branco, marcas de entrada (verde) e saída (vermelha).
- **Clique**: pula para o ponto clicado.
- **Arrastar**: procura em tempo real (no máximo uma busca a cada 60 ms).
- **Soltar**: busca na posição final.
- Com a mídia pausada, a libobs só atualiza o tempo quando volta a tocar; a barra e o timecode mantêm a posição buscada até a mídia alcançá-la.

Ao carregar, um vídeo/áudio fica pausado **no primeiro quadro** (00:00:00).

## Arrastar do Explorer e linha de comando

- Soltar arquivos ou pastas na janela cria entradas (`MainWindow::addFile`). Pastas adicionam os arquivos de dentro, em ordem alfabética.
- `obsmix.exe arquivo1 arquivo2 ...` faz o mesmo (serve para "Abrir com").
- Formatos aceitos: vídeo (mp4, mov, mkv, avi, wmv, webm, ts, mxf, mpg...), áudio (mp3, wav, aac, m4a, flac, ogg...), imagem (png, jpg, bmp, gif, tga, webp, tif, psd) e HTML (como navegador). Outros arquivos são ignorados.

## Barra de baixo

Mesmo formato do programa de referência: **Add Input ▴**, depois pares **[⚙][Nome]** — Record, External, **Stream ▴**, MultiCorder, PlayList —, e à direita Overlay + ícones (atalhos em vermelho, estatísticas, MultiView, foto, cadeado). A setinha ▴ aponta para cima porque o menu abre para cima.

- **⚙ Record**: pasta, formato (MP4, MKV, MOV), bitrate de vídeo e de áudio. Salvo em `HKCU\Software\obsMix\obsMix\recording`.
- **⚙ Stream** (ou ▴ → Configurar): URL, chave e bitrates. O botão **Stream** inicia direto com o que foi salvo; só pergunta se nada estiver configurado. Salvo em `...\stream` — **a chave fica em texto simples no registro**.
- **Estatísticas** (ícone de barras): FPS, tempo de render, CPU e GPU.
- External, MultiCorder, PlayList, Overlay e os outros ícones: visual pronto; ao clicar avisam que ainda não existem.

Testado: janela do ⚙ Record abre com os valores atuais; Record gravou um MP4 de 6,8 MB com o botão vermelho durante a gravação.

## Fullscreen

- O botão fica no centro da barra superior, **exatamente acima do Quick Play**: a barra superior usa as mesmas três partes da linha dos monitores (Preview | coluna de transições | Output), então o alinhamento se mantém em qualquer tamanho de janela.
- A setinha **▾** lista os monitores conectados (nome, resolução, qual é o principal). A escolha é salva (`HKCU\Software\obsMix\obsMix\fullscreen\screen`) e, se a tela cheia estiver ligada, ela muda de monitor na hora.
- Sem escolha (ou monitor desconectado): usa a segunda tela; com um só monitor, usa ele.
- Sai da tela cheia **somente com clique triplo** na própria tela (ou pelo botão Fullscreen). Clique simples, duplo clique e Esc não fecham, para nada derrubar a saída sem querer durante o ao vivo.

Testado (2026-11-10, notebook 2560×1600 + ARZOPA 1440×2560): abriu no ARZOPA (2560,0–4000,2560), trocou ao vivo para o monitor 1 (0,0–2560,1600); 1 clique, duplo clique e Esc mantiveram aberta; clique triplo fechou.

## Testado (2026-10-13)

| Teste | Resultado |
|---|---|
| Ícones em todos os pontos acima | OK (screenshot conferido) |
| Seek: clique no meio, mídia pausada, 3 s depois | 00:00:06 de 00:00:12, puxador no meio |
| Seek: arrastar até ~85% | 00:00:10 |
| Seek + play | toca a partir do ponto buscado |
| `obsmix.exe Alarm01.wav img14.jpg hosts` | WAV e JPG viram entradas; `hosts` ignorado |
| Mídia carregada | parada em 00:00:00 |

**Não testado automaticamente**: o arraste real do Explorer. A simulação de mouse não consegue disparar um arraste OLE nesta máquina (falhou até contra uma janela de teste que aceita arquivos). O drop usa o mecanismo padrão do Qt e a mesma função `addFile` testada pela linha de comando.

## Ícones planos no programa todo (2026-11-13)

Regra do usuário: **todos os ícones são planos, de uma cor (branco), no estilo Font Awesome** — nada de emoji nem de
símbolo de texto fazendo papel de ícone. Ícones novos são desenhados em `Icons.cpp` (caixa 24×24, formas cheias com
recortes) e usados por `Icons::icon(Glyph, cor)`.

Trocados nesta passada: as setinhas de menu (▾ do Fullscreen e de cada transição, ▴ do Add Input e do Stream →
`CaretDown` / `CaretUp`), subir/descer do painel List (▲ ▼ → `ArrowUp` / `ArrowDown`), o ▶ do item que toca na List
(→ ícone `Play` na cor do item), os + / − dos presets do Title Editor e o + da janela Data Sources (→ `Plus` /
`Minus`), além dos ícones do Title Editor (`Database`, `Clock`, `Stopwatch`). Ficam como texto: o "⚙" dentro de dicas
("⚙ ao lado de Stream", é texto explicando onde clicar) e o "-∞ dB" (unidade).

## Ícones da direita funcionando (2026-11-19, versão 1.0 beta)

- **Menu vermelho**: Data Sources, Title Designer.
- **Barras coloridas**: relatório completo de consumo (`PerformanceWindow`): CPU/GPU/memória do obsMix e do
  sistema (com barras), RAM livre (aviso abaixo de 1 GB), vídeo (fps, tempo de render sobre o tempo de um
  quadro, quadros perdidos em render / codificação / saídas, com a causa), cada gravação/stream/saída de
  rede com kb/s, total enviado, perdas e congestionamento, espaço livre no disco da gravação (lido numa
  thread), entradas sem imagem. Atualiza a cada 1 s.
- **4 quadradinhos**: Shortcuts (saiu do menu vermelho).
- **Câmera**: foto do Output (com overlays e FTB) em JPG, em `Imagens\obsMix\Snapshot <data hora>.jpg`;
  cópia da GPU lida um quadro depois numa thread (não trava vídeo nem interface); o botão pisca verde
  (salvou) ou vermelho (falhou); botão direito abre a pasta. Testado: PGM vermelho → JPG 1920x1080 com
  (192, 32, 32) no centro.
- **Cadeado**: trava a lista de entradas: Add Input (e ▴) desligados, sem X nas entradas, sem Clone,
  Change, arrastar para mudar a ordem nem soltar arquivos. Vermelho com cadeado fechado enquanto travado;
  fica salvo. Testado no `--demo`. A API (RemoveInput etc.) continua funcionando com o cadeado.
- **External**: feito (docs/29). O botão **Overlay** foi tirado (pedido do usuário, 2026-11-19); com ele saiu o aviso "ainda não foi implementado", que nenhum botão usa mais.

## Caixas de marcar visíveis (2026-11-22)

"As caixas de checkbox estão muito apagadas... precisa ter uma visualização melhor" (no Title Designer o usuário não
achou o "Run the text across its box" do Ticker). O tema (`Theme.hpp`) agora define a caixa para o app inteiro: 18 px,
borda clara de 2 px (#AEB7C2) sobre fundo escuro; marcada = azul cheio com o ✓ branco; borda azul ao passar o mouse;
desativada mais apagada. Botões de opção redondos no mesmo estilo; as janelas de Settings usam a mesma borda clara.
Visto no Designer (Properties > Font e Ticker).
