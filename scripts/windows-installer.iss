; obsMix Windows installer (Inno Setup 6). Do not compile by hand: run scripts\windows-installer.ps1,
; which stages the files and passes Stage, Deps, Out and Version on the command line.

#ifndef Stage
  #error Run scripts\windows-installer.ps1
#endif

[Setup]
AppId={{6E2C1F0A-6B5D-4C55-9A57-0B1D7A3F6E21}
AppName=obsMix
AppVersion={#Version}
AppVerName=obsMix {#Version}
AppPublisher=obsMix
AppPublisherURL=https://github.com/rafalau/obsMix
DefaultDirName={autopf}\obsMix
DefaultGroupName=obsMix
DisableProgramGroupPage=yes
LicenseFile={#Repo}\LICENSE
OutputDir={#Out}
OutputBaseFilename=obsMix-{#FileVersion}-setup
SetupIconFile={#Repo}\app\resources\obsmix.ico
UninstallDisplayIcon={app}\bin\64bit\obsmix.exe
Compression=lzma2/max
SolidCompression=yes
LZMAUseSeparateProcess=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=admin
UsedUserAreasWarning=no
CloseApplications=yes
WizardStyle=modern

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "ptbr"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"

[CustomMessages]
en.TaskDesktop=Create a desktop shortcut
ptbr.TaskDesktop=Criar atalho na área de trabalho
en.TaskOffice=LibreOffice (needed by the PowerPoint input to open .pptx / .odp; PDF works without it)
ptbr.TaskOffice=LibreOffice (a entrada PowerPoint precisa dele para abrir .pptx / .odp; PDF funciona sem ele)
en.TaskDeck=obsMix plugin for the Stream Deck app (restart the Stream Deck app afterwards)
ptbr.TaskDeck=Plugin do obsMix para o app do Stream Deck (reinicie o app do Stream Deck depois)
en.Runtime=Installing the Visual C++ runtime...
ptbr.Runtime=Instalando o runtime do Visual C++...
en.Office=Installing LibreOffice (a few minutes)...
ptbr.Office=Instalando o LibreOffice (alguns minutos)...
en.Launch=Open obsMix
ptbr.Launch=Abrir o obsMix

[Tasks]
Name: "desktopicon"; Description: "{cm:TaskDesktop}"
Name: "libreoffice"; Description: "{cm:TaskOffice}"; Check: not OfficeInstalled
Name: "streamdeck"; Description: "{cm:TaskDeck}"; Check: StreamDeckInstalled

[InstallDelete]
; A new version replaces the old files completely (no leftover plugin of an older build).
Type: filesandordirs; Name: "{app}\bin"
Type: filesandordirs; Name: "{app}\obs-plugins"
Type: filesandordirs; Name: "{app}\data"

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Deps}\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall
Source: "{#Deps}\libreoffice.msi"; DestDir: "{tmp}"; Flags: deleteafterinstall nocompression; Tasks: libreoffice
Source: "{#Repo}\streamdeck\com.obsmix.control.sdPlugin\*"; DestDir: "{userappdata}\Elgato\StreamDeck\Plugins\com.obsmix.control.sdPlugin"; Excludes: "*.log"; Flags: ignoreversion recursesubdirs createallsubdirs; Tasks: streamdeck

[Icons]
; libobs finds its effects relative to the working directory: always start in bin\64bit.
Name: "{group}\obsMix"; Filename: "{app}\bin\64bit\obsmix.exe"; WorkingDir: "{app}\bin\64bit"
Name: "{group}\{cm:UninstallProgram,obsMix}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\obsMix"; Filename: "{app}\bin\64bit\obsmix.exe"; WorkingDir: "{app}\bin\64bit"; Tasks: desktopicon

[Run]
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "{cm:Runtime}"; Flags: waituntilterminated
Filename: "msiexec.exe"; Parameters: "/i ""{tmp}\libreoffice.msi"" /qn /norestart"; StatusMsg: "{cm:Office}"; Flags: waituntilterminated; Tasks: libreoffice
Filename: "{app}\bin\64bit\obsmix.exe"; WorkingDir: "{app}\bin\64bit"; Description: "{cm:Launch}"; Flags: postinstall nowait skipifsilent unchecked

[Code]
function OfficeInstalled: Boolean;
begin
  Result := FileExists(ExpandConstant('{commonpf64}\LibreOffice\program\soffice.exe'));
end;

function StreamDeckInstalled: Boolean;
begin
  Result := DirExists(ExpandConstant('{userappdata}\Elgato\StreamDeck'));
end;
