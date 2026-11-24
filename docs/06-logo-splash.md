# Etapa 6 — Logo e splash

## Logo (`app/resources/obsmix-logo.svg`)

Arte original (inspirada na ideia de juntar um estúdio de transmissão com uma mesa de corte, sem usar elementos dos logos do OBS ou do programa de referência):

- emblema redondo escuro com anel, como uma lente;
- um **V** feito de dois traços que se encontram: **laranja** (Preview) e **verde** (Output), as cores de estado da interface;
- um ponto branco onde os traços se juntam (a mixagem) e um ponto **vermelho** de "no ar".

Nome escrito como **obs**Mix: "obs" leve, "Mix" forte.

O SVG é a única fonte:
- ícone das janelas: renderizado em tempo de execução (`SplashScreen::appIcon`);
- ícone do `.exe` (Explorer, barra de tarefas, atalhos): `app/resources/obsmix.ico`, com 9 tamanhos (16 a 256 px), gerado pelo próprio app:

```powershell
obsmix.exe --write-icon app\resources\obsmix.ico
```

Depois de mudar o SVG, gere o `.ico` de novo e recompile.

## Splash (`app/src/SplashScreen.cpp`)

Aparece enquanto o app carrega: logo, nome, "Mesa de corte ao vivo", versão do obsMix e da libobs, e uma barra de progresso (degradê laranja → verde) com a etapa atual:

| % | Etapa |
|---|---|
| 2 | Iniciando a libobs |
| 6 | Iniciando o vídeo na GPU (mostra o nome da placa) |
| 12 | Iniciando o áudio |
| 15–85 | Carregando plugins — um passo por plugin, com o nome do arquivo |
| 86 | Finalizando plugins |
| 90 | Preparando o mixer de áudio |
| 95 | Preparando transições e saídas |
| 98 → 100 | Abrindo a janela → Pronto |

O avanço dos plugins vem das linhas "Loading module: …" do log da libobs (`Engine::observeLog`), contadas contra o total encontrado por `obs_find_modules2`.

Testado (2026-11-10): splash centralizado na tela principal, barra em 6% (vídeo na RTX 5070) e 39% (plugin `obs-qsv11.dll`), janela principal abre em ~3 s.
