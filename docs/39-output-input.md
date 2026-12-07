# 39 — Output input (o PGM como input)

Como no programa de referência: o Program (Output 1, com overlays) vira um input, para usar em outro lugar.
Uso típico: PiP do PGM num layer, outra imagem nos Outputs 2–4 ou no retorno da Video Call com o PGM pequeno, MultiView.

- **Adicionar**: setinha ao lado de **Add Input** > **Output**. API: `Function=AddInput&Value=Output`.
- **Imagem**: só vídeo (sem som: o som do PGM é o Master, entraria nele de novo). Tamanho do canvas.
- **No ar** (ele mesmo no Output, num overlay ou como layer do input no ar, ou numa transição): mostraria a si
  mesmo; segura a última imagem do PGM, como na referência. Volta a ficar ao vivo 0,2 s depois de sair do ar.
  Se o projeto abre com ele já no ar, fica preto (ainda não há imagem anterior).
- Pode haver mais de um (a referência deixa um só); cada um custa uma cópia de textura por quadro na GPU.

Por dentro (`OutputInput.*`, fonte `obsmix_output`, `InputType::Output`, "output" no preset):
- Depois que a libobs desenha o PGM (`obs_add_main_rendered_callback`), a textura principal é copiada uma vez por
  quadro (`gs_copy_texture`) e o input desenha essa cópia: nunca lê a textura que está sendo desenhada.
- `obs_add_main_render_callback` marca quando a mistura que começa é a do PGM (alvo = textura principal). Se o input
  é desenhado nela, está no ar: a cópia para (sem isso a imagem se copiava em cima de si e estourava em branco em
  poucos quadros, visto no primeiro teste).

Testado (2026-12-07): numa cópia do projeto, Preview e tile mostram o PGM ao vivo; como layer (PiP) mostra o PGM
ao vivo no Preview e congela quando vai ao ar; ele mesmo no ar por Cut e por Fade, sem estourar e sem quadros
perdidos. Selftest `OBSMIX_SELFTEST_ONLY=output` (3 verificações): mostra o PGM e como layer, no ar segura sem
disparar e sem perder quadros, volta com o projeto.

- **Cor** (corrigido 2026-12-07): dentro de uma cena (layer) a imagem saía lavada: a cópia era desenhada como valores
  comuns num alvo sRGB e a correção de cor entrava duas vezes. Agora é desenhada como a libobs desenha o PGM
  (`gs_effect_set_texture_srgb` com framebuffer sRGB). O selftest usa um tom médio (180,90,40) e compara o valor:
  antes dava 219,160,110 como layer; agora 180,90,40.
