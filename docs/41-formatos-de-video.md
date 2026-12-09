# 41 — Formatos de vídeo

Pedido (2026-12-08): um `.mov` abriu mas tocou tela preta; aceitar os principais formatos. O player é a Media Source do
OBS (FFmpeg).

## O que estava errado

O arquivo era de um celular: HEVC 10 bits em HDR (HLG, Dolby Vision 8.4), gravado em pé, com a primeira faixa de som em
APAC (som espacial) e a segunda em AAC.

- **Vídeo HDR preto** (qualquer um, não só de celular): a libobs converte HDR para SDR dividindo pelo nível do branco, e
  quem diz esse nível é o programa (`obs_set_video_levels`). O obsMix não dizia: divisão por zero. Agora 300 / 1000 nits,
  os valores do OBS (`Engine.cpp`).
- **Sem som**: o player pegava a primeira faixa, para a qual o FFmpeg não tem decodificador. Agora escolhe uma que ele
  saiba decodificar.
- **Deitado**: o arquivo diz como girar a imagem e o player ignorava. Cada quadro leva agora a rotação, e ela muda junto
  com a imagem (um item de List em pé seguido de um deitado).
- **`.ts` / `.m2ts` (e `.mpg`, `.vob`) sem imagem no começo**: esses arquivos não têm índice e a busca pulava a primeira
  imagem inteira; sem imagem até a próxima. Agora o começo é lido do primeiro byte, e uma busca no meio lê desde 3 s antes.
- **Posição errada em `.ts`** cujo relógio não começa em zero (gravações de TV): agora conta do começo do arquivo.

As mudanças no player são patches do OBS (docs/08).

## Teste

`scripts/make-format-samples.py <ffmpeg> <pasta>` cria um vídeo curto de cada formato (H.264, HEVC 8/10 bits, HDR HLG e
PQ, ProRes, DNxHD/HR, CineForm, Animation, MJPEG, Xvid, MPEG-2, WMV, VP8, VP9, AV1, Theora, DV, em mp4, mov, mkv, avi, ts,
m2ts, mxf, webm...). `OBSMIX_SELFTEST_ONLY=formats OBSMIX_SELFTEST_FORMATS=<pasta>` abre, põe no ar e toca cada arquivo da
pasta: a imagem não pode ser preta, tem que andar, e o som tem que chegar. Sem a pasta, SKIP. Dá para pôr arquivos reais nela.

**Testado** (2026-12-09, Windows): os 40 arquivos passam (38 do script, um vídeo em pé e o do celular). A
imagem do celular foi conferida ao lado da do FFmpeg: em pé, cores parecidas. O teste completo foi interrompido por falta
de memória no Windows, com 146 PASS e 2 FAIL que já apareciam de vez em quando antes ("audio sem estalos", 1 estalo, e
"PowerPoint: .pptx vira slides").

**Não testado:** busca no meio de um `.ts` longo, List que passa de um vídeo em pé para um deitado, Linux.
