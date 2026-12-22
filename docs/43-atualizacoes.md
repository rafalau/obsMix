# 43 — Versões e atualização pelo próprio obsMix

Pedido do usuário (2026-12-09): o obsMix já é distribuído, e mandar instalador a cada mudança fica difícil. Agora
cada versão nova sobe a versão do beta e o app se atualiza sozinho.

## Versão

- `app/src/Version.hpp`:
  - `OBSMIX_VERSION` é o texto mostrado ("1.0 beta 2");
  - `OBSMIX_BUILD` é o número que o atualizador compara.
  - Toda publicação sobe os dois.
- `CHANGELOG.md` (raiz): o que mudou em cada versão, a mais nova em cima, no formato
  `## <versão> (build N) — AAAA-MM-DD` seguido da lista.

## Publicar uma versão (Windows)

1. Subir `OBSMIX_VERSION`/`OBSMIX_BUILD`, escrever a entrada no `CHANGELOG.md` e compilar.
2. Rodar `.\scripts\release.ps1`. Ele:
   - gera o instalador (`windows-installer.ps1 -UpdateUrl <manifest>`; o endereço vai em `bin\64bit\update-url.txt`);
   - grava na pasta sincronizada `obsMix_latest_setup.exe`, `obsMix-CHANGELOG.md` e
     `build_updates\obsmix-version.json`.
3. A pasta e os dois links compartilhados ficam em `scripts/release.local.json`, que **não vai para o git** (são
   dados do usuário):
   ```json
   { "folder": "<pasta sincronizada>", "manifestUrl": "<link do obsmix-version.json>", "setupUrl": "<link do obsMix_latest_setup.exe>" }
   ```
4. Os arquivos são regravados **no mesmo arquivo** (abre, zera, escreve), e não apagados e criados de novo. Assim o
   link compartilhado continua o mesmo; os links só se criam uma vez.

O manifesto (`obsmix-version.json`) segue o formato dos outros apps do usuário, com `build` e `history` a mais:

```json
{ "version": "1.0 beta 2", "build": 2, "date": "2026-12-09", "changelog": "...",
  "windows": { "url": "...dl=1", "sha256": "...", "version": "1.0 beta 2" },
  "history": [ { "version": "1.0 beta 2", "build": 2, "date": "2026-12-09", "notes": "- ..." } ] }
```

## No app (`Updater.*`, `UpdateWindow.*`)

- **Quando confere**: o endereço do manifesto vem do `update-url.txt` ao lado do `obsmix.exe`, ou de
  `update/url` no registro. Sem ele, o app nunca pergunta (cópias de desenvolvimento). O app confere 20 s depois
  de abrir e a cada 6 h: um pedido pequeno, assíncrono.
- **UPDATE**: aparece em cima, azul, quando `build` do manifesto é maior que `OBSMIX_BUILD`. Clicar nele (ou em
  ? > Check for Updates...) abre a janela com o que mudou desde a versão instalada.
- **Download**: numa thread própria, gravando e calculando o SHA-256 enquanto chega. O arquivo vai para
  `%TEMP%\obsMix-update`. Se o SHA não bater, o arquivo é apagado e o app pede para baixar de novo.
- **Install now**:
  - não deixa enquanto grava ou transmite;
  - pergunta antes;
  - abre o instalador com `/SILENT /SUPPRESSMSGBOXES /NORESTART /RELAUNCH` (o Windows pede permissão) e fecha o
    obsMix sem a pergunta de fechar. O projeto já está salvo pelo autosave.
- **No instalador** (`windows-installer.iss`):
  - com `/RELAUNCH`, espera até 2 min o obsMix fechar (mutex `obsMixRunning`, criado pelo `SingleInstance`);
  - instala com as mesmas opções da vez anterior;
  - no fim abre o obsMix de novo, como o usuário e não como administrador.
- **LibreOffice**: não vai mais dentro do instalador (eram +360 MB). Se a opção estiver marcada, é baixado durante
  a instalação, do arquivo permanente da Document Foundation (a versão é a do winget na hora do build).
- **Linux**: ver "Publicar uma versão (Linux)" abaixo.

## Testado (2026-12-09)

- Com um servidor local servindo um manifesto build 3 e um "instalador" de 60 MB:
  - UPDATE apareceu em cima;
  - a janela mostrou o que mudou;
  - Download baixou e conferiu o SHA-256.
- O instalador novo compila no Inno Setup.
- **Não testado**:
  - o "Install now" até o fim (pede a permissão do Windows: falta testar com o usuário);
  - a espera pelo mutex e o reabrir;
  - o download do LibreOffice durante a instalação;
  - links do Dropbox de verdade.

## Publicar com o obsMix aberto

`.\scripts\release.ps1 -AppExe obs-studio\build_x64\obsmix\RelWithDebInfo\obsmix.exe` publica com o
`obsmix.exe` compilado pelo MSBuild sem trocar o do rundir, que está em uso. O resto vem do rundir. Serve só quando
a mudança é só no `obsmix.exe`.

## Publicar uma versão (Linux) (2026-12-19)

Pedido do usuário: versionar também no Linux, sempre igual ao Windows, com o instalador no Dropbox.

- **A versão é uma só** para os dois computadores (`Version.hpp`, `CHANGELOG.md`): antes de subir, `git pull` e
  os patches novos do OBS aplicados no `obs-studio/` (`git am`), para nunca ficar atrás do Windows.
- **Publicar**: subir a versão e o CHANGELOG, `scripts/linux-build.sh`, depois `scripts/linux-release.sh`. Ele:
  - monta o instalador (`scripts/linux-package.sh --update-url <manifesto>`);
  - grava na mesma pasta sincronizada do Windows `obsMix_latest_linux.run` e `obsMix-CHANGELOG.md`, sempre no
    mesmo arquivo (o link compartilhado não muda);
  - no `obsmix-version.json` grava só a entrada `linux` e o `history`; o resto continua como o Windows deixou.
- `scripts/release.local.json` desta máquina (fora do git): `folder`, `manifestUrl` (o mesmo link do Windows) e
  `linuxUrl` (link do `obsMix_latest_linux.run`, criado uma vez no Dropbox).
- **Manifesto**: cada sistema tem o seu `build` e `version` na própria entrada (`windows`, `linux`), porque cada um é
  publicado da sua máquina. Os campos de cima continuam sendo os do Windows: os obsMix de Windows até o build 17 só
  leem esses. O app usa o `build` da entrada do seu sistema (ou o de cima, se a entrada não tiver). O `release.ps1`
  agora mantém a entrada `linux` que já estiver no manifesto.
- **Instalador** (`scripts/linux-installer.sh` + o app compactado, um arquivo `.run`, ~130 MB), feito para mandar a
  outras pessoas (pedido de 2026-12-19: "que o usuário instale e funcione"):
  - leva o app como o `linux-build.sh` instala, sem as informações de depuração (o `obsmix` cai de 190 MB para
    10 MB), a libdatachannel (compilada pelo `linux-setup.sh`), o `obsmix-run.sh` e o que põe o app no menu;
  - leva também **as bibliotecas do sistema** que o obsMix usa (~240 em `lib/bundle`: Qt 6 com os plugins em
    `lib/qt6/plugins` via `bin/qt.conf`, FFmpeg, x264, SRT, VA-API...), achadas pelo `ldd` ao montar; ficam do
    sistema só as que são da máquina, como fazem os pacotes portáteis: glibc/libstdc++, driver de vídeo (OpenGL,
    Vulkan, NVIDIA), som (PipeWire, PulseAudio, ALSA), o X11 básico, fontes e systemd;
  - abre em distribuições com glibc 2.38 ou mais nova: Debian 13, Ubuntu 24.04, Fedora 39 em diante (a glibc não
    vai junto: é o limite);
  - roda com `sh` ou `bash` (com `sh`, que no Debian é o dash, ele se reabre com bash);
  - instala em `~/obsmix` para o usuário, sem sudo (`--prefix` muda); troca a pasta de uma vez (desempacota ao
    lado e renomeia), então uma instalação interrompida deixa o obsMix antigo funcionando;
  - põe obsMix e obsMix Controller no menu (`--no-menu` não mexe);
  - se faltar alguma das bibliotecas da máquina (só acontece num sistema mínimo), lista quais e mostra o comando
    `sudo apt install ...` (ou `dnf`) com os pacotes;
  - **NDI** não vai dentro (a licença tem que ser aceita por quem instala): sem NDI, o instalador termina com um
    aviso e as instruções. `~/obsmix/scripts/install-ndi.sh` baixa o NDI SDK for Linux do site do NDI, mostra a
    licença (y para aceitar) e guarda só a `libndi.so.6` em `~/.local/share/obsMix/ndi`, fora da pasta do app (a
    atualização não apaga); o `obsmix-run.sh` procura lá. No app, a mensagem de NDI ausente diz o mesmo comando;
  - para o atualizador: `--silent --relaunch` espera o obsMix fechar (até 2 min), instala, reabre e escreve em
    `~/.local/share/obsMix/obsMix/logs/installer.log`.
- **No app** (`Updater::install` no Linux): roda o `.run` com `--silent --relaunch --prefix <pasta onde roda>` e
  fecha o obsMix.
- `obsmix-run.sh` instalado fica em `<prefix>/scripts` e usa a própria pasta; no código-fonte continua usando
  `~/obsmix`.

### Testado (2026-12-19)

- O pacote do beta 17 (9,1 MB) instalou numa pasta de teste; com `--no-menu` não mexeu no menu.
- Atualização de ponta a ponta numa cópia isolada, com um servidor local servindo um manifesto com `linux` no build 18:
  - UPDATE apareceu, a janela mostrou o que mudou e o download conferiu o SHA-256;
  - em Install now o obsMix fechou em 2 s, o instalador trocou a pasta, pôs no menu e abriu o obsMix de novo.
- Achado no teste e corrigido: o instalador herdava a pasta de trabalho do obsMix (`bin/`), apagada na troca.
- Pacote completo (130 MB):
  - nesta máquina, o obsMix instalado abriu carregando Qt, FFmpeg e o plugin de janela do próprio pacote;
  - num Ubuntu 24.04 (container): instalou sem erro de versão de biblioteca; num sistema mínimo pediu só os pacotes
    de vídeo e som, com o comando `apt` certo; com eles instalados, o obsMix abriu numa tela virtual (OpenGL do Mesa)
    com a janela completa; o aviso do NDI apareceu;
  - achado e corrigido: a `libmount` tem que ir junto (a `libgio` do Debian 13 pede uma versão que o Ubuntu 24.04
    não tem).
- **Não testado**: o `release.ps1` com a entrada `linux` (precisa do Windows); o `install-ndi.sh` até o fim (pede
  para aceitar a licença do NDI; o endereço de download responde); Fedora; uma máquina de verdade de outra pessoa.

## Apoie o obsMix (doação, 2026-12-22)

- Menu **?** > **Support obsMix...** e botão em **Settings > About** (`SupportWindow.*`): QR do PIX (qrcodegen), botão
  "Copy PIX code" (copia e cola) e "Donate with PayPal" (abre o navegador). Só aparecem quando há PIX ou PayPal.
- O código PIX e o link do PayPal **não ficam no repositório** (o PIX traz o nome de quem recebe): ficam em
  `scripts/release.local.json`, `"support": { "pix": "...", "paypal": "..." }`. O `release.ps1` põe no manifesto
  (`"support"`), o `linux-release.sh` mantém o que já está nele, e o obsMix guarda o que leu (`support/pix`,
  `support/paypal` nas configurações): mostra mesmo sem rede depois da primeira leitura. Manifesto sem `"support"`
  não apaga o que já estava.
- O instalador também leva (`support.json` ao lado do `obsmix.exe`, escrito do `release.local.json` pelo
  `windows-installer.ps1` e pelo `linux-package.sh`): o obsMix baixado mostra desde a primeira vez, sem rede. O que
  o manifesto trouxer depois vale mais. Testado: sem configurações e sem `update-url.txt`, o item aparece no menu ?.
- Trocar o PIX ou pôr o PayPal: editar o `release.local.json` e publicar (ou só reescrever o manifesto); vale para
  todos na próxima leitura (20 s depois de abrir, ou a cada 6 h), sem versão nova.
- Testado (2026-12-22): a janela pelos dois caminhos, em português; o QR lido de volta da tela dá exatamente o código;
  Copy PIX copia o código inteiro. **Não testado**: pagar de verdade com o app de um banco; o link do PayPal (ainda
  não existe).
