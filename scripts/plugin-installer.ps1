# Builds the installer of one obsMix plugin (docs/47): it puts the plugin into the plugins folder of the
# obsMix already installed (found by its setup's entry), nothing else.
#   .\scripts\plugin-installer.ps1 -Name gado  ->  obs-studio\build_x64\installer\obsMix-plugin-leilao-de-gado-<its version>-setup.exe
# Its name and file come from app\plugins\<Name>\installer.json, its version from version() in its code. It works with every
# obsMix of the same plugin interface (the number in PluginApi.hpp) and Qt: make it again when one of them changes.
# $since: the first obsMix with this interface; change it together with the number.
param([Parameter(Mandatory)][string]$Name, [string]$Config = 'RelWithDebInfo')
$ErrorActionPreference = 'Stop'

$repo = Split-Path -Parent $PSScriptRoot
$dll = Join-Path $repo "obs-studio\build_x64\rundir\$Config\obsmix-plugins\obsmix-plugin-$Name.dll"
if (-not (Test-Path $dll)) { throw "No $dll (build the obsmix-plugin-$Name target first)" }
$work = Join-Path $repo 'obs-studio\build_x64\installer'
New-Item -ItemType Directory -Force $work | Out-Null

$since = '1.0 beta 17'
$source = "$repo\app\plugins\$Name"
$about = Get-Content "$source\installer.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$code = (Get-ChildItem "$source\*.cpp" | Get-Content -Raw) -join "`n"
$version = ([regex]'version\(\) const override\s*\{\s*return QStringLiteral\("([^"]+)"\)').Match($code).Groups[1].Value
if (-not $version) { throw "No version() found in $source" }
$api = ([regex]'com\.obsmix\.Plugin/(\d+)').Match((Get-Content "$repo\app\src\PluginApi.hpp" -Raw)).Groups[1].Value

$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 not found: winget install JRSoftware.InnoSetup' }
& $iscc /Q "/DPlugin=$Name" "/DDll=$dll" "/DOut=$work" "/DRepo=$repo" "/DVersion=$version" "/DTitle=$($about.title)" "/DFileTitle=$($about.file)" "/DSince=$since" "/DApi=$api" "$PSScriptRoot\plugin-installer.iss"
if ($LASTEXITCODE -ne 0) { throw "ISCC failed ($LASTEXITCODE)" }
Write-Host "$work\obsMix-plugin-$($about.file)-$version-setup.exe"
