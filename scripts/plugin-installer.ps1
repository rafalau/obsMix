# Builds the installer of one obsMix plugin (docs/47): it puts the plugin into the plugins folder of the
# obsMix already installed (found by its setup's entry), nothing else.
#   .\scripts\plugin-installer.ps1 -Name gado  ->  obs-studio\build_x64\installer\obsMix-plugin-gado-<obsMix version>-setup.exe
# A plugin is built for one obsMix version: make its installer again with each obsMix release.
param([Parameter(Mandatory)][string]$Name, [string]$Config = 'RelWithDebInfo')
$ErrorActionPreference = 'Stop'

$repo = Split-Path -Parent $PSScriptRoot
$dll = Join-Path $repo "obs-studio\build_x64\rundir\$Config\obsmix-plugins\obsmix-plugin-$Name.dll"
if (-not (Test-Path $dll)) { throw "No $dll (build the obsmix-plugin-$Name target first)" }
$work = Join-Path $repo 'obs-studio\build_x64\installer'
New-Item -ItemType Directory -Force $work | Out-Null

$version = ([regex]'OBSMIX_VERSION "([^"]+)"').Match((Get-Content "$repo\app\src\Version.hpp" -Raw)).Groups[1].Value
$api = ([regex]'com\.obsmix\.Plugin/(\d+)').Match((Get-Content "$repo\app\src\PluginApi.hpp" -Raw)).Groups[1].Value
$fileVersion = $version -replace '\s+', '-'

$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 not found: winget install JRSoftware.InnoSetup' }
& $iscc /Q "/DPlugin=$Name" "/DDll=$dll" "/DOut=$work" "/DRepo=$repo" "/DVersion=$version" "/DFileVersion=$fileVersion" "/DApi=$api" "$PSScriptRoot\plugin-installer.iss"
if ($LASTEXITCODE -ne 0) { throw "ISCC failed ($LASTEXITCODE)" }
Write-Host "$work\obsMix-plugin-$Name-$fileVersion-setup.exe"
