# 47 — Plugins

Recursos que nem todo mundo usa ficam fora do obsMix e se instalam à parte, como os plugins do OBS.

## Como funciona

- Um plugin é uma biblioteca Qt (`obsmix-plugins/<nome>.dll`, `.so` no Linux) ao lado do `obsmix.exe`, compilada
  com o mesmo obsMix e o mesmo Qt. O obsMix carrega todos os que acha ao abrir (`Plugins::loadAll`, antes de a
  janela aparecer; não no `--selftest`).
- A interface é `app/src/PluginApi.hpp` (`obsmix::Plugin` e `obsmix::Host`, IID `com.obsmix.Plugin/1`). O plugin
  recebe um `Host` e com ele:
  - `addPanel(título, widget)`: uma aba ao lado de List / Audio Mixer, que solta em janela e volta como elas (o pino);
    onde estava fica salvo (`plugin-<título>/floating`, `.../windowGeometry`);
  - `run(função, parâmetros)`: qualquer função da API (docs/15), como um atalho ou script (SetText, Cut, OverlayInput1In...);
  - `inputs()`: os inputs, com os campos de texto dos títulos;
  - `publishJson(nome, json)`: o obsMix serve esse JSON em `http://IP:8088/api/plugin/<nome>` (porta da API); fica
    na memória, a thread da rede lê sem esperar ninguém; `jsonUrl(nome)` dá o endereço;
  - `startRecording(arquivo, qualidade)` / `stopRecording(pronto)` / `recordingNow()`: uma gravação própria (clipe do
    motor, `EngineClip.cpp`), ao lado da gravação do obsMix, com Output 1–4, tamanho e bitrates próprios;
  - `folderList(pasta)`: a List do projeto feita dessa pasta, com Sync with Folder (criada se não houver);
  - `hasSettings()` / `showSettings()` no plugin: botão Settings... em Settings > Plugins;
  - `readTable(arquivo)`: linhas de um Excel (.xlsx) ou CSV pelo mesmo leitor das Data Sources (chamar numa thread);
  - `dataFolder()`: pasta própria (`%APPDATA%\obsMix\obsMix\plugins\<arquivo>`); `language()`: `en` ou `pt-BR`.
- Tudo roda na thread da interface: disco e rede do plugin vão em thread própria, como no resto do obsMix.
- Um plugin que não carrega (feito para outro obsMix, DLL faltando) fica de fora e aparece com o motivo.
- Settings > Plugins: a lista, cada um com sua caixa (ligado / desligado, vale ao reabrir; `plugins/disabled`).
- O plugin traduz os próprios textos (seu `i18n/pt-BR.json` num recurso), seguindo `language()`.

## Instalar

- O instalador do obsMix **não** leva a pasta `obsmix-plugins` (`windows-installer.ps1`, `/XD obsmix-plugins`).
- Cada plugin tem o seu: `.\scripts\plugin-installer.ps1 -Name gado` gera
  `obsMix-plugin-gado-<versão do obsMix>-setup.exe`, que acha o obsMix instalado pelo registro do instalador dele e
  põe a DLL em `bin\64bit\obsmix-plugins`. Sem obsMix instalado, avisa e não instala.
- O plugin é compilado para uma versão do obsMix (mesmo Qt e mesma interface): a cada versão nova do obsMix, gerar
  o instalador do plugin de novo. Se a interface mudar, sobe o número do IID e os antigos não carregam (dizem por quê).

## Fazer um plugin

Ver `app/plugins/gado/` (docs/48; não usa `run()`, só os JSONs): um `.cmake` incluído no `app/CMakeLists.txt` (`add_library(... MODULE)`, saída em
`obsmix-plugins/`), uma classe `QObject` + `obsmix::Plugin` com `Q_PLUGIN_METADATA(IID OBSMIX_PLUGIN_IID)`.

## Testado (2026-12-17, Windows)

- Carrega ao abrir (log `[plugin] obsmix-plugin-gado.dll: Leilão de Gado 1.0`), aba ao lado, Settings > Plugins.
- JSON por `curl http://127.0.0.1:8088/api/plugin/gado`.
- Instalador do plugin gerado; **não** rodado (o obsMix instalado é o beta 16, sem plugins). Linux: não testado.
