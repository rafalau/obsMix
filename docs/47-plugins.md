# 47 — Plugins

Recursos que nem todo mundo usa ficam fora do obsMix e se instalam à parte, como os plugins do OBS.

## Como funciona

- Um plugin é uma biblioteca Qt (`obsmix-plugins/<nome>.dll`, `.so` no Linux) numa pasta ao lado de `bin`, compilada
  com o mesmo obsMix e o mesmo Qt. O obsMix carrega todos os que acha ao abrir (`Plugins::loadAll`, antes de a
  janela aparecer; não no `--selftest`).
- A interface é `app/src/PluginApi.hpp` (`obsmix::Plugin` e `obsmix::Host`, IID `com.obsmix.Plugin/2`). O plugin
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
  - `setActions(ações, executar, tecla)` / `shortcutsPage(widget)`: atalhos só do plugin (abaixo);
  - `readTable(arquivo)`: linhas de um Excel (.xlsx) ou CSV pelo mesmo leitor das Data Sources (chamar numa thread);
  - `dataFolder()`: pasta própria (`%APPDATA%\obsMix\obsMix\plugins\<arquivo>`); `language()`: `en` ou `pt-BR`.
- Tudo roda na thread da interface: disco e rede do plugin vão em thread própria, como no resto do obsMix.
- Um plugin que não carrega (feito para outro obsMix, DLL faltando) fica de fora e aparece com o motivo.
- Settings > Plugins: a lista, cada um com sua caixa (ligado / desligado, vale ao reabrir; `plugins/disabled`).
- O plugin traduz os próprios textos (seu `i18n/pt-BR.json` num recurso), seguindo `language()`.

## Atalhos de um plugin (2026-12-18)

- O plugin diz o que sabe fazer (`PluginAction`: id, grupo, nome; `number`: cada tecla leva um número que o operador
  escolhe) e põe a página `shortcutsPage()` na janela de configurações dele (`PluginShortcuts.*`).
- É uma lista **à parte** da do obsMix: fica em `shortcuts.json` na pasta do plugin, vale em qualquer preset, não
  aparece em Shortcuts... e só tem as funções do plugin.
- As teclas vêm do mesmo lugar (`Shortcuts` as oferece a cada `ShortcutGuest`): teclado, MIDI e Stream Deck com a
  **mesma ação obsMix Shortcut** do plugin do Stream Deck (nada muda nele). A tecla do deck mostra o que o plugin diz
  (`KeyFace`: título; vermelho quando ligado).
- Uma tecla faz uma coisa só: os dois editores recusam a que já está em uso, dizendo onde. Se um preset aberto depois
  trouxer a mesma tecla, vale a do obsMix e a página do plugin a mostra em laranja ("used by obsMix").
- F1–F24 do plugin funcionam também com o cursor num campo (o painel é quase todo campos); as outras teclas, não.
- Selftest: "atalhos: os de um plugin ficam a parte" (`OBSMIX_SELFTEST_ONLY=shortcuts`).

## Instalar

- O instalador do obsMix **não** leva a pasta `obsmix-plugins` (`windows-installer.ps1`, `/XD obsmix-plugins`).
- Cada plugin tem o seu: `.\scripts\plugin-installer.ps1 -Name gado` gera
  `obsMix-plugin-leilao-de-gado-<versão do plugin>-setup.exe` (nome em `app/plugins/gado/installer.json`), que acha o obsMix instalado pelo registro do instalador dele e
  põe a DLL em `obsmix-plugins`, fora de `bin`: o instalador do obsMix apaga `bin` inteira a cada atualização, e o
  plugin fica. Ele avisa e não instala sem obsMix, com outro número de interface (`bin\64bit\plugin-api.txt`, escrito
  pelo `windows-installer.ps1`) ou com o obsMix aberto (pede para fechar, nunca fecha sozinho).
- O mesmo instalador serve para qualquer obsMix a partir do beta 17, enquanto a interface (número do IID) e o Qt forem os
  mesmos. Se a interface mudar, sobe o número do IID, e o plugin precisa ser gerado de novo (os antigos não carregam e
  dizem por quê); trocar o Qt também pede gerar de novo. Não mudar o `Host` sem subir o número.

## Fazer um plugin

Ver `app/plugins/gado/` (docs/48; não usa `run()`, só os JSONs): um `.cmake` incluído no `app/CMakeLists.txt` (`add_library(... MODULE)`, saída em
`obsmix-plugins/`), uma classe `QObject` + `obsmix::Plugin` com `Q_PLUGIN_METADATA(IID OBSMIX_PLUGIN_IID)`.

## Testado (2026-12-17, Windows)

- Carrega ao abrir (log `[plugin] obsmix-plugin-gado.dll: Leilão de Gado 1.0`), aba ao lado, Settings > Plugins.
- JSON por `curl http://127.0.0.1:8088/api/plugin/gado`.
- Instaladores rodados em silêncio (2026-12-18): o do plugin recusa o beta 14 (sem `plugin-api.txt`), instala no beta 17, e
  reinstalar o beta 17 por cima mantém o plugin; sem o plugin, nenhuma aba. Não testado: o instalador do plugin pelas
  telas, com o obsMix aberto, a desinstalação dele e o Linux.

## Versão 3 da interface (2026-12-29)

`OBSMIX_PLUGIN_IID` passou a `com.obsmix.Plugin/3`: plugins da versão 2 não carregam (Settings > Plugins avisa) e
precisam ser recompilados e instalados de novo. Novidades do `Host`:
- `startCleanRecording` / `stopCleanRecording` / `cleanRecordingNow`: grava o Output **sem nenhum overlay** (uma visão
  própria da libobs com `CleanFeed`, `Engine::startCleanClip`), ao mesmo tempo que o clipe comum.
- `setPanelAlwaysOnTop`: o painel do plugin solto numa janela acima das outras.
- `publishJson` também entrega o JSON aos Data Sources do projeto que leem aquele endereço
  (`http://127.0.0.1:<porta>/api/plugin/<nome>`): eles o recebem na hora, lido da memória, sem rede.
- Testado: `OBSMIX_SELFTEST_ONLY=output`, "gravacao do PGM limpo" (vermelho no Overlay 1 por cima do azul no ar: a
  gravação limpa sai azul, junto com um clipe).
