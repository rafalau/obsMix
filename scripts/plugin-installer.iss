; Installer of one obsMix plugin (docs/47). Do not compile by hand: run scripts\plugin-installer.ps1 -Name <plugin>.
; It goes into obsmix-plugins of the obsMix installed by its own setup, beside bin: an obsMix update replaces bin
; whole and leaves the plugins.

#ifndef Plugin
  #error Run scripts\plugin-installer.ps1
#endif

#define ObsMixKey "Software\Microsoft\Windows\CurrentVersion\Uninstall\{6E2C1F0A-6B5D-4C55-9A57-0B1D7A3F6E21}_is1"

[Setup]
AppId=obsMix-plugin-{#Plugin}
AppName=obsMix plugin {#Plugin}
AppVersion={#Version}
AppVerName=obsMix plugin {#Plugin} (obsMix {#Version})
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
OutputBaseFilename=obsMix-plugin-{#Plugin}-{#FileVersion}-setup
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
en.OtherObsMix=This plugin was made for obsMix {#Version}. Update obsMix first (the UPDATE button), or get the plugin made for yours.
ptbr.OtherObsMix=Este plugin foi feito para o obsMix {#Version}. Atualize o obsMix antes (botão UPDATE) ou pegue o plugin feito para a sua versão.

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
  if not Result then
    SuppressibleMsgBox(CustomMessage('OtherObsMix'), mbError, MB_OK, IDOK);
end;
