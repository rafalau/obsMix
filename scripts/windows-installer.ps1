# Builds the obsMix Windows installer (one setup .exe with everything it needs):
#   obsMix + libobs + OBS plugins (no debug symbols), Visual C++ runtime, poppler (PowerPoint input),
#   LibreOffice (optional task, downloaded while installing), the obsMix Controller, the Stream Deck plugin (always).
#   -UpdateUrl: the address of the update manifest (docs/43), written next to obsmix.exe as update-url.txt.
# Needs: a RelWithDebInfo build (see CLAUDE.md), Inno Setup 6 (winget install JRSoftware.InnoSetup),
#   Poppler (winget install oschwartz10612.Poppler). LibreOffice's MSI is downloaded once by winget.
# Output: obs-studio\build_x64\installer\obsMix-<version>-setup.exe and com.obsmix.control.streamDeckPlugin
param([string]$Config = 'RelWithDebInfo', [string]$UpdateUrl = '', [string]$AppExe = '')
$ErrorActionPreference = 'Stop'

$repo = Split-Path -Parent $PSScriptRoot
$rundir = Join-Path $repo "obs-studio\build_x64\rundir\$Config"
$work = Join-Path $repo 'obs-studio\build_x64\installer'
$stage = Join-Path $work 'stage'
$deps = Join-Path $work 'deps'
if (-not (Test-Path "$rundir\bin\64bit\obsmix.exe")) { throw "No build in $rundir (build obsmix first)" }
if (Get-Process obsmix -ErrorAction SilentlyContinue) { Write-Warning 'obsMix is open: the files copied are the ones on disk' }

$version = ([regex]'OBSMIX_VERSION "([^"]+)"').Match((Get-Content "$repo\app\src\Version.hpp" -Raw)).Groups[1].Value
$fileVersion = $version -replace '\s+', '-'

# 1. The app as it runs from rundir, without debug symbols, OBS Studio's own UI or old copies.
#    Plugins (obsmix-plugins, docs/47) stay out: each has its own installer (scripts\plugin-installer.ps1).
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
robocopy $rundir $stage /E /NFL /NDL /NJH /NJS /NP /XF *.pdb obs64.exe obsmix-*.exe /XD obsmix-plugins | Out-Null
if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE)" }
# The obsMix Controller (docs/44) goes too: "obsmix-*.exe" above is for old copies, not for it.
if (-not (Test-Path "$rundir\bin\64bit\obsmix-controller.exe")) { throw 'No obsmix-controller.exe (build obsmix-controller first)' }
Copy-Item "$rundir\bin\64bit\obsmix-controller.exe" "$stage\bin\64bit\" -Force

# 2. poppler (pdftoppm) next to obsmix.exe: the PowerPoint input looks there first.
$poppler = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\oschwartz10612.Poppler*\poppler-*\Library\bin\pdftoppm.exe" -ErrorAction SilentlyContinue |
	Sort-Object FullName | Select-Object -Last 1
if (-not $poppler) { throw 'Poppler not found: winget install oschwartz10612.Poppler' }
robocopy $poppler.DirectoryName "$stage\bin\64bit\poppler" /E /NFL /NDL /NJH /NJS /NP | Out-Null
if ($LASTEXITCODE -ge 8) { throw "robocopy poppler failed ($LASTEXITCODE)" }

# 2a. -AppExe: an obsmix.exe built while the one in rundir is open (it cannot be replaced there).
if ($AppExe) { Copy-Item $AppExe "$stage\bin\64bit\obsmix.exe" -Force }
# 2c. The plugin interface it has: a plugin's installer (plugin-installer.iss) asks for the same number.
$api = ([regex]'com\.obsmix\.Plugin/(\d+)').Match((Get-Content "$repo\app\src\PluginApi.hpp" -Raw)).Groups[1].Value
[IO.File]::WriteAllText("$stage\bin\64bit\plugin-api.txt", $api)
# 2d. Support obsMix (SupportWindow): the PIX code and the PayPal link from release.local.json (not in git), so the
#     downloaded obsMix shows them from the first start, before it reads the manifest.
$localFile = Join-Path $PSScriptRoot 'release.local.json'
if (Test-Path $localFile) {
	$support = (Get-Content $localFile -Raw -Encoding UTF8 | ConvertFrom-Json).support
	if ($support) {
		$json = [ordered]@{ pix = [string]$support.pix; paypal = [string]$support.paypal } | ConvertTo-Json
		[IO.File]::WriteAllText("$stage\bin\64bit\support.json", $json, [Text.UTF8Encoding]::new($false))
	}
}
# 2b. Where this copy looks for updates.
if ($UpdateUrl) { [IO.File]::WriteAllText("$stage\bin\64bit\update-url.txt", $UpdateUrl) }

# 3. Visual C++ runtime; LibreOffice's address (the installer downloads it only when its task is chosen). The
#    archive keeps every version for good, so an old installer still finds it.
New-Item -ItemType Directory -Force $deps | Out-Null
$redist = Get-ChildItem "${env:ProgramFiles}\Microsoft Visual Studio\2022\*\VC\Redist\MSVC\v143\vc_redist.x64.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $redist) { throw 'vc_redist.x64.exe not found (Visual Studio 2022)' }
Copy-Item $redist.FullName "$deps\vc_redist.x64.exe" -Force
$office = ((winget show --id TheDocumentFoundation.LibreOffice -e --accept-source-agreements) -match '^Version:' | Select-Object -First 1) -replace '^Version:\s*', ''
if ($office -notmatch '^\d+(\.\d+){3}$') { throw "LibreOffice version not found by winget ($office)" }
$officeUrl = "https://downloadarchive.documentfoundation.org/libreoffice/old/$office/win/x86_64/LibreOffice_${office}_Win_x86-64.msi"

# 4. The setup .exe.
$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 not found: winget install JRSoftware.InnoSetup' }
& $iscc /Q "/DStage=$stage" "/DDeps=$deps" "/DOut=$work" "/DRepo=$repo" "/DVersion=$version" "/DFileVersion=$fileVersion" "/DOfficeUrl=$officeUrl" "$PSScriptRoot\windows-installer.iss"
if ($LASTEXITCODE -ne 0) { throw "ISCC failed ($LASTEXITCODE)" }
# 5. The Stream Deck plugin on its own (double-click installs it in the Stream Deck app): a zip with the
#    plugin folder inside, named .streamDeckPlugin. Each name written with "/" (Windows PowerShell 5.1's
#    Compress-Archive and ZipFile.CreateFromDirectory write "\").
$deck = "$work\com.obsmix.control.streamDeckPlugin"
$plugin = "$repo\streamdeck\com.obsmix.control.sdPlugin"
if (Test-Path $deck) { Remove-Item -Force $deck }
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::Open($deck, [System.IO.Compression.ZipArchiveMode]::Create)
try {
	Get-ChildItem $plugin -Recurse -File | Where-Object { $_.Extension -ne '.log' } | ForEach-Object {
		$name = 'com.obsmix.control.sdPlugin/' + $_.FullName.Substring($plugin.Length + 1).Replace('\', '/')
		[System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, $name) | Out-Null
	}
} finally { $zip.Dispose() }
$deck

$setup = Get-Item "$work\obsMix-$fileVersion-setup.exe"
"{0}  {1:N0} MB" -f $setup.FullName, ($setup.Length / 1MB)
