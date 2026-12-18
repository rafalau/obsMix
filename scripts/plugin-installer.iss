; Installer of one obsMix plugin (docs/47). Do not compile by hand: run scripts\plugin-installer.ps1 -Name <plugin>.
; It goes into obsmix-plugins next to obsmix.exe of the obsMix installed by its own setup.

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
CloseApplications=yes
WizardStyle=modern

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "ptbr"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"

[CustomMessages]
en.NoObsMix=obsMix is not installed on this computer. Install obsMix first, then this plugin.
ptbr.NoObsMix=O obsMix não está instalado neste computador. Instale o obsMix antes, depois este plugin.

[Files]
Source: "{#Dll}"; DestDir: "{app}\bin\64bit\obsmix-plugins"; Flags: ignoreversion

[Code]
function ObsMixDir(Param: String): String;
begin
  if not RegQueryStringValue(HKLM, '{#ObsMixKey}', 'InstallLocation', Result) then
    Result := '';
  if (Result <> '') and (Result[Length(Result)] = '\') then
    Result := Copy(Result, 1, Length(Result) - 1);
end;

function InitializeSetup(): Boolean;
begin
  Result := (ObsMixDir('') <> '') and FileExists(ObsMixDir('') + '\bin\64bit\obsmix.exe');
  if not Result then
    MsgBox(CustomMessage('NoObsMix'), mbError, MB_OK);
end;
