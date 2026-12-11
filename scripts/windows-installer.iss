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
en.TaskDesktopController=Create a desktop shortcut for the obsMix Controller
ptbr.TaskDesktopController=Criar atalho do obsMix Controller na área de trabalho
en.TaskOffice=LibreOffice (needed by the PowerPoint input to open .pptx / .odp; PDF works without it)
ptbr.TaskOffice=LibreOffice (a entrada PowerPoint precisa dele para abrir .pptx / .odp; PDF funciona sem ele)
en.Runtime=Installing the Visual C++ runtime...
ptbr.Runtime=Instalando o runtime do Visual C++...
en.Office=Installing LibreOffice (a few minutes)...
ptbr.Office=Instalando o LibreOffice (alguns minutos)...
en.OfficeFailed=LibreOffice could not be downloaded (%1). obsMix is installed without it; PDF still works in the PowerPoint input.
ptbr.OfficeFailed=Não foi possível baixar o LibreOffice (%1). O obsMix será instalado sem ele; PDF continua funcionando na entrada PowerPoint.
en.StillOpen=obsMix is still open. Close it and run the update again.
ptbr.StillOpen=O obsMix ainda está aberto. Feche-o e rode a atualização de novo.
en.Launch=Open obsMix
ptbr.Launch=Abrir o obsMix

[Tasks]
Name: "desktopicon"; Description: "{cm:TaskDesktop}"
Name: "desktopcontroller"; Description: "{cm:TaskDesktopController}"; Flags: unchecked
Name: "libreoffice"; Description: "{cm:TaskOffice}"; Check: not OfficeInstalled

[InstallDelete]
; A new version replaces the old files completely (no leftover plugin of an older build).
Type: filesandordirs; Name: "{app}\bin"
Type: filesandordirs; Name: "{app}\obs-plugins"
Type: filesandordirs; Name: "{app}\data"

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Deps}\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall
; The Stream Deck plugin (obsMix and obsMix Controller keys, docs/27 and docs/44): always, so it is there even when the
; Stream Deck app comes later. A running Stream Deck app is closed before and opened again after (it reads plugins at start).
Source: "{#Repo}\streamdeck\com.obsmix.control.sdPlugin\*"; DestDir: "{userappdata}\Elgato\StreamDeck\Plugins\com.obsmix.control.sdPlugin"; Excludes: "*.log"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
; libobs finds its effects relative to the working directory: always start in bin\64bit.
Name: "{group}\obsMix"; Filename: "{app}\bin\64bit\obsmix.exe"; WorkingDir: "{app}\bin\64bit"
Name: "{group}\obsMix Controller"; Filename: "{app}\bin\64bit\obsmix-controller.exe"; WorkingDir: "{app}\bin\64bit"
Name: "{group}\{cm:UninstallProgram,obsMix}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\obsMix"; Filename: "{app}\bin\64bit\obsmix.exe"; WorkingDir: "{app}\bin\64bit"; Tasks: desktopicon
Name: "{autodesktop}\obsMix Controller"; Filename: "{app}\bin\64bit\obsmix-controller.exe"; WorkingDir: "{app}\bin\64bit"; Tasks: desktopcontroller

[Run]
; obsMix receives on the network (API 8088/8099, obsMix Link 9799 and its SRT, NDI, SRT inputs, Video Call): allow it
; in the Windows firewall on every network type (a ZeroTier network is often "Public"), once, without a prompt.
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""obsMix"""; Flags: runhidden
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall add rule name=""obsMix"" dir=in action=allow program=""{app}\bin\64bit\obsmix.exe"" enable=yes profile=any"; Flags: runhidden
; obsMix Controller: its returns receive NDI / SRT (docs/44).
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""obsMix Controller"""; Flags: runhidden
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall add rule name=""obsMix Controller"" dir=in action=allow program=""{app}\bin\64bit\obsmix-controller.exe"" enable=yes profile=any"; Flags: runhidden
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "{cm:Runtime}"; Flags: waituntilterminated
Filename: "msiexec.exe"; Parameters: "/i ""{tmp}\libreoffice.msi"" /qn /norestart"; StatusMsg: "{cm:Office}"; Flags: waituntilterminated; Tasks: libreoffice; Check: OfficeDownloaded
Filename: "{app}\bin\64bit\obsmix.exe"; WorkingDir: "{app}\bin\64bit"; Description: "{cm:Launch}"; Flags: postinstall nowait skipifsilent unchecked; Check: not Relaunch
; An update started from obsMix (/RELAUNCH, silent): obsMix opens again by itself, as the operator, not as admin.
Filename: "{app}\bin\64bit\obsmix.exe"; WorkingDir: "{app}\bin\64bit"; Flags: postinstall nowait runasoriginaluser; Check: Relaunch

[UninstallRun]
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""obsMix"""; Flags: runhidden; RunOnceId: "obsMixFirewall"
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""obsMix Controller"""; Flags: runhidden; RunOnceId: "obsMixControllerFirewall"

[Code]
var
  DownloadPage: TDownloadWizardPage;
  OfficeReady: Boolean;

function Relaunch: Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 1 to ParamCount do
    if CompareText(ParamStr(I), '/RELAUNCH') = 0 then
      Result := True;
end;

function OfficeDownloaded: Boolean;
begin
  Result := OfficeReady;
end;

// An update started from obsMix: wait until that obsMix has closed (its files are in use until then).
function InitializeSetup: Boolean;
var
  Waited: Integer;
begin
  Result := True;
  if not Relaunch then
    Exit;
  Waited := 0;
  while CheckForMutexes('obsMixRunning') and (Waited < 120000) do begin
    Sleep(500);
    Waited := Waited + 500;
  end;
  if CheckForMutexes('obsMixRunning') then begin
    SuppressibleMsgBox(CustomMessage('StillOpen'), mbError, MB_OK, IDOK);
    Result := False;
  end;
end;

procedure InitializeWizard;
begin
  DownloadPage := CreateDownloadPage(SetupMessage(msgWizardPreparing), SetupMessage(msgPreparingDesc), nil);
end;

// LibreOffice is downloaded only when its task is chosen (it would make every installer ~360 MB bigger).
function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if (CurPageID <> wpReady) or not WizardIsTaskSelected('libreoffice') then
    Exit;
  DownloadPage.Clear;
  DownloadPage.Add('{#OfficeUrl}', 'libreoffice.msi', '');
  DownloadPage.Show;
  try
    try
      DownloadPage.Download;
      OfficeReady := True;
    except
      SuppressibleMsgBox(FmtMessage(CustomMessage('OfficeFailed'), [GetExceptionMessage]), mbError, MB_OK, IDOK);
    end;
  finally
    DownloadPage.Hide;
  end;
end;

function OfficeInstalled: Boolean;
begin
  Result := FileExists(ExpandConstant('{commonpf64}\LibreOffice\program\soffice.exe'));
end;

var
  DeckWasRunning: Boolean;

function StreamDeckExe: String;
begin
  Result := ExpandConstant('{commonpf64}\Elgato\StreamDeck\StreamDeck.exe');
end;

// The Stream Deck app loads its plugins when it starts: close it while the plugin is copied, open it again after.
procedure CurStepChanged(CurStep: TSetupStep);
var
  Code: Integer;
begin
  if CurStep = ssInstall then begin
    DeckWasRunning := Exec(ExpandConstant('{sys}\cmd.exe'), '/C tasklist /FI "IMAGENAME eq StreamDeck.exe" | find /I "StreamDeck.exe"', '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
    if DeckWasRunning then begin
      Exec(ExpandConstant('{sys}\taskkill.exe'), '/IM StreamDeck.exe /T /F', '', SW_HIDE, ewWaitUntilTerminated, Code);
      Sleep(1000);
    end;
  end;
  if (CurStep = ssPostInstall) and DeckWasRunning and FileExists(StreamDeckExe) then
    ExecAsOriginalUser(StreamDeckExe, '--runinbk', '', SW_SHOWMINNOACTIVE, ewNoWait, Code);
end;
