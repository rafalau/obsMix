; Installer of one obsMix plugin (docs/47). Do not compile by hand: run scripts\plugin-installer.ps1 -Name <plugin>.
; It goes into obsmix-plugins of the obsMix installed by its own setup, beside bin: an obsMix update replaces bin
; whole and leaves the plugins.

#ifndef Plugin
  #error Run scripts\plugin-installer.ps1
#endif

#define ObsMixKey "Software\Microsoft\Windows\CurrentVersion\Uninstall\{6E2C1F0A-6B5D-4C55-9A57-0B1D7A3F6E21}_is1"

[Setup]
AppId=obsMix-plugin-{#Plugin}
AppName={#Title} (obsMix)
AppVersion={#Version}
AppVerName={#Title} {#Version} (obsMix)
AppPublisher=obsMix
DefaultDirName={code:ObsMixDir}
DisableDirPage=yes
DisableProgramGroupPage=yes
CreateUninstallRegKey=yes
Uninstallable=yes
UninstallFilesDir={app}\obsmix-plugins\uninstall-{#Plugin}
UninstallDisplayIcon={app}\bin\64bit\obsmix.exe
; obsMix open: asks to close it, never closes it by itself (it may be on air).
AppMutex=obsMixRunning
LicenseFile={#Repo}\LICENSE
OutputDir={#Out}
OutputBaseFilename=obsMix-plugin-{#FileTitle}-{#Version}-setup
SetupIconFile={#Repo}\app\resources\obsmix.ico
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=admin
CloseApplications=no
WizardStyle=modern

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "ptbr"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"

[CustomMessages]
en.NoObsMix=obsMix is not installed on this computer. Install obsMix first, then this plugin.
ptbr.NoObsMix=O obsMix não está instalado neste computador. Instale o obsMix antes, depois este plugin.
en.OldObsMix=This plugin needs obsMix {#Since} or newer. Update obsMix first (the UPDATE button).
en.OldPlugin=This obsMix needs a newer version of this plugin.
ptbr.OldObsMix=Este plugin precisa do obsMix {#Since} ou mais novo. Atualize o obsMix antes (botão UPDATE).
ptbr.OldPlugin=Este obsMix precisa de uma versão mais nova deste plugin.

[Files]
Source: "{#Dll}"; DestDir: "{app}\obsmix-plugins"; Flags: ignoreversion

[Code]
function ObsMixDir(Param: String): String;
begin
  if not RegQueryStringValue(HKLM, '{#ObsMixKey}', 'InstallLocation', Result) then
    Result := '';
  if (Result <> '') and (Result[Length(Result)] = '\') then
    Result := Copy(Result, 1, Length(Result) - 1);
end;

function InitializeSetup(): Boolean;
var
  Api: AnsiString;
begin
  Result := (ObsMixDir('') <> '') and FileExists(ObsMixDir('') + '\bin\64bit\obsmix.exe');
  if not Result then begin
    SuppressibleMsgBox(CustomMessage('NoObsMix'), mbError, MB_OK, IDOK);
    Exit;
  end;
  // The plugin interface of the obsMix installed (windows-installer.ps1 writes it).
  Result := LoadStringFromFile(ObsMixDir('') + '\bin\64bit\plugin-api.txt', Api) and (Trim(String(Api)) = '{#Api}');
  if Result then
    Exit;
  if StrToIntDef(Trim(String(Api)), 0) > {#Api} then
    SuppressibleMsgBox(CustomMessage('OldPlugin'), mbError, MB_OK, IDOK)
  else
    SuppressibleMsgBox(CustomMessage('OldObsMix'), mbError, MB_OK, IDOK);
end;
