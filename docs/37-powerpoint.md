# 37 — Entrada PowerPoint (slides)

Uma apresentação (.pptx, .ppt, .pps/.ppsx, .odp, .key ou PDF) vira uma entrada que já está "em modo de
apresentação": mostra o slide inteiro, começa no primeiro e só anda quando mandam. Controles: os botões da própria
entrada, a API (atalhos, Stream Deck, controladores) e uma **página para celular** na mesma rede.

## Como funciona

- **Add Input > PowerPoint**: escolhe o arquivo (Browse ou recentes). Arrastar o arquivo para a janela também cria
  (`Engine::addFileInput` reconhece a extensão).
- Os slides são **preparados uma vez** numa thread de trabalho (`SlidesConverter`, `EngineSlides.cpp`):
  1. LibreOffice sem janela (`soffice --headless --convert-to pdf`, com perfil próprio em
     `~/.cache/obsMix/obsMix/slides/office-profile`: funciona com o LibreOffice do operador aberto). PDF pula esta etapa.
  2. `pdftoppm` (poppler) desenha cada página como PNG na largura do formato de saída (no mínimo 1280).
  - Ficam no cache (`~/.cache/obsMix/obsMix/slides/<hash>`, `.done` quando completo). O hash é do caminho, do tamanho e
    da data do arquivo: reabrir o projeto mostra na hora; salvar a apresentação de novo prepara de novo.
  - Enquanto prepara: aviso roxo "Loading deck.pptx..." no canto (verde "32 slides ready" no fim), e no quadro do
    input e no Preview um anel girando com "LOADING SLIDES" (`Placeholder::Kind::Loading`, desenhado pelo
    `ObsDisplay`, nunca no ar). Medido: um .pptx de 32 slides levou ~14 s na primeira vez. Erro (LibreOffice ou poppler
    faltando, arquivo que não abre) vai para a barra de status e o log, e a entrada fica preta, sem derrubar nada.
- Depois é o slideshow das Photos (`InputType::Slides` usa o mesmo `PhotosState`), com outros padrões: sem tempo
  (só à mão), corte seco (efeito trocável em SlideShow Settings), sem loop (para no último).
- Monitor: "deck - Slide 3" no título, "3 / 12" no tempo, ⏮ ⏭ andam. Botão direito: a lista "Slide 1, Slide 2...",
  **Reload Presentation** (lê o arquivo de novo e volta no mesmo slide), **Open Presentation**.
- Projeto: salva o arquivo (`deck`), as opções e o slide atual; reabre no mesmo slide.
- Animações dentro de um slide e vídeos embutidos **não** tocam (cada slide é uma imagem).

## API (docs/15)

`NextSlide`, `PreviousSlide`, `FirstSlide`, `LastSlide`, `SelectSlide` (Value = número do slide, 1 = o primeiro),
`ReloadSlides`. **Sem Input**: a apresentação no ar; senão a do Preview; senão a primeira. Assim um atalho ou tecla do
Stream Deck funciona sem configurar nada. As funções das Photos (`NextPicture`, `SelectIndex`...) também servem. No
XML, o input tem `type="PowerPoint"`, `selectedIndex` e `count`.

## Página do celular

`http://<IP deste computador>:8088/slides` (aparece em Settings > Web Controller / API, "Slides (phone)"). No próprio input: botão direito >
**Copy Phone Control Link**, ou ⚙ > linha **Phone control** com **Copy**. Esse link termina em `?input=<key>` e abre
a página já nessa apresentação (o IP é o da rede de verdade, sem as redes virtuais como a do Docker). Servida pelo
servidor HTTP da API (thread de rede própria):

- `/slides`: a página (HTML embutido em `SlidesWeb.cpp`, sem arquivos externos). Escolher a apresentação (lembrada no
  celular), tally ON AIR / PREVIEW, o slide atual grande com "3 / 12", o próximo pequeno, botões ◀ e **Next ▶**
  grandes; também deslizar o dedo e as setas / PageUp / PageDown / espaço (passador de slides com teclado).
- `/api/slides`: estado em JSON (pedido a cada 0,5 s).
- `/api/slides/picture?input=<key>&n=<slide>`: o slide como JPEG de 960 px (lido e reduzido numa thread à parte,
  nunca na da interface).
- Os botões chamam `/api/?Function=NextSlide&Input=<key>`. Sem senha, como o resto da API (só na rede local).

## Envio das imagens para a GPU (vale para Image, List e Photos)

Medido aqui (Linux, notebook híbrido, 1080p60): cada troca de slide perdia ~1,5 quadro (18 em 12 trocas), mesmo com
a entrada fora do Preview/Program. O envio em si levava 1–8 ms. A perda vinha de o `obsmix_still` entrar nos gráficos
da libobs numa thread de trabalho, o que troca o contexto OpenGL de thread. Agora a thread de trabalho só decodifica.
O envio da textura (uma imagem por quadro) e a liberação das antigas são feitos na própria thread de vídeo, num
render callback. Resultado: 0 perdidos em 24 trocas, e a imagem troca em ~0,1–0,2 s. Na abertura e no fechamento
(sem o callback) continua como antes.

## Instalação

- Linux: `scripts/linux-setup.sh` instala `libreoffice-impress` e `poppler-utils`. Só PDF não precisa do LibreOffice.
  O Debian divide o LibreOffice em pacotes: sem o Impress o `soffice` roda, mas só diz "source file could not be
  loaded". O obsMix percebe (falta o `libsdlo.so` ao lado do programa) e avisa "LibreOffice Impress is not installed".
- Windows (2026-12-05): `winget install TheDocumentFoundation.LibreOffice` e `winget install oschwartz10612.Poppler`
  (o poppler entra no PATH do usuário; o obsMix acha o `soffice.exe` em Program Files). Selftest dos slides: 5 PASS,
  inclusive o .pptx. O Qt do OBS no Windows vem sem PDF (`QT_FEATURE_pdf -1`): o selftest escreve o PDF de teste à
  mão. Ainda não feito: levar o LibreOffice/poppler junto com o obsMix (hoje cada máquina instala).

## Teste

`--selftest` (`SelfTestSlides.cpp`, só ele: `OBSMIX_SELFTEST_ONLY=slides`):

- um PDF de 3 páginas coloridas feito na hora vira 3 slides, abre no primeiro e não perde quadros;
- NextSlide / SelectSlide / PreviousSlide pela API, sem Input, trocam o índice e a imagem, e param no último;
- o estado da página do celular;
- volta com o projeto no mesmo slide;
- um .pptx feito pelo LibreOffice desse PDF vira 3 slides (SKIP sem o Impress).

Testado no app: Add Input > PowerPoint com um PDF de 4 slides; API; página em tamanho de celular (Chrome sem
janela, em pé e deitado); reabrir o projeto no mesmo slide. Um .pptx real (32 slides) abriu certo depois de instalar o `libreoffice-impress`.
