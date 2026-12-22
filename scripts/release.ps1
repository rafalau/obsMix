# Publishes a new obsMix version for the updater (docs/43):
#   1. raise OBSMIX_VERSION and OBSMIX_BUILD in app\src\Version.hpp and write what changed at the top of CHANGELOG.md
#      ("## <version> (build N) - YYYY-MM-DD" and a list), build obsmix (see CLAUDE.md);
#   2. .\scripts\release.ps1
# It builds the installer (scripts\windows-installer.ps1) with the manifest's address inside, then writes into the
# synced folder (scripts\release.local.json, not in git: the folder and the two shared links):
#   <folder>\obsMix_latest_setup.exe, <folder>\obsMix-CHANGELOG.md, <folder>\build_updates\obsmix-version.json
# Every file is rewritten in place (same file, new content): its shared link stays the same.
param([switch]$SkipInstaller, [string]$AppExe = '')
$ErrorActionPreference = 'Stop'

$repo = Split-Path -Parent $PSScriptRoot
$localFile = Join-Path $PSScriptRoot 'release.local.json'
if (-not (Test-Path $localFile)) {
	throw "Missing ${localFile}: { ""folder"": ""<synced folder>"", ""manifestUrl"": ""<link of build_updates\obsmix-version.json>"", ""setupUrl"": ""<link of obsMix_latest_setup.exe>"" }"
}
$local = Get-Content $localFile -Raw -Encoding UTF8 | ConvertFrom-Json
$folder = $local.folder

# Shared links open a web page; dl=1 gives the file itself.
function Direct([string]$url) {
	if (-not $url) { return '' }
	if ($url -match '[?&]dl=0') { return $url -replace '([?&])dl=0', '$1dl=1' }
	if ($url -match '[?&]dl=1') { return $url }
	return $url + $(if ($url.Contains('?')) { '&dl=1' } else { '?dl=1' })
}
$manifestUrl = Direct $local.manifestUrl
$setupUrl = Direct $local.setupUrl

$versionText = Get-Content "$repo\app\src\Version.hpp" -Raw
$version = ([regex]'OBSMIX_VERSION "([^"]+)"').Match($versionText).Groups[1].Value
$build = [int]([regex]'OBSMIX_BUILD (\d+)').Match($versionText).Groups[1].Value

# CHANGELOG.md: "## 1.0 beta 2 (build 2) - 2026-12-09" then the notes, newest first.
$history = @()
$current = $null
foreach ($line in (Get-Content "$repo\CHANGELOG.md" -Encoding UTF8)) {
	$m = [regex]::Match($line, '^## (.+?) \(build (\d+)\)\D+(\d{4}-\d{2}-\d{2})')
	if ($m.Success) {
		if ($current) { $history += $current }
		$current = [ordered]@{ version = $m.Groups[1].Value; build = [int]$m.Groups[2].Value; date = $m.Groups[3].Value; notes = '' }
	} elseif ($current) {
		$current.notes += $line + "`n"
	}
}
if ($current) { $history += $current }
foreach ($h in $history) { $h.notes = $h.notes.Trim() }
$top = $history | Select-Object -First 1
if (-not $top -or $top.build -ne $build -or $top.version -ne $version) {
	throw "CHANGELOG.md does not start with ""## $version (build $build) - <date>"""
}

# Writes over the same file (its shared link is kept).
function Write-InPlace([string]$path, [byte[]]$bytes) {
	$f = [IO.File]::Open($path, [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::Write, [IO.FileShare]::Read)
	try { $f.SetLength(0); $f.Write($bytes, 0, $bytes.Length) } finally { $f.Dispose() }
}
function Copy-InPlace([string]$from, [string]$to) {
	$in = [IO.File]::OpenRead($from)
	$out = [IO.File]::Open($to, [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::Write, [IO.FileShare]::Read)
	try { $out.SetLength(0); $in.CopyTo($out, 4MB) } finally { $in.Dispose(); $out.Dispose() }
}

# 1. The installer, with the manifest's address inside (also for this machine's own build).
$rundirBin = Join-Path $repo 'obs-studio\build_x64\rundir\RelWithDebInfo\bin\64bit'
if ($manifestUrl) { [IO.File]::WriteAllText("$rundirBin\update-url.txt", $manifestUrl) }
$fileVersion = $version -replace '\s+', '-'
$setup = Join-Path $repo "obs-studio\build_x64\installer\obsMix-$fileVersion-setup.exe"
if (-not $SkipInstaller) { & "$PSScriptRoot\windows-installer.ps1" -UpdateUrl $manifestUrl -AppExe $AppExe | Out-Host }
if (-not (Test-Path $setup)) { throw "No installer at $setup" }
$sha = (Get-FileHash $setup -Algorithm SHA256).Hash.ToLower()

# 2. Into the synced folder.
New-Item -ItemType Directory -Force "$folder\build_updates" | Out-Null
Copy-InPlace $setup "$folder\obsMix_latest_setup.exe"
Copy-InPlace "$repo\CHANGELOG.md" "$folder\obsMix-CHANGELOG.md"
# Each system's entry carries its own build (the Linux one is published from Linux, scripts/linux-release.sh):
# the Linux entry already in the manifest is kept as it is.
$manifestPath = "$folder\build_updates\obsmix-version.json"
$linux = $null
if (Test-Path $manifestPath) {
	try { $linux = (Get-Content $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json).linux } catch { $linux = $null }
}
$manifest = [ordered]@{
	version = $version
	build = $build
	date = $top.date
	changelog = $top.notes
	windows = [ordered]@{ url = $setupUrl; sha256 = $sha; version = $version; build = $build }
	history = @($history | Select-Object -First 15)
}
if ($linux) { $manifest.linux = $linux }
# Support obsMix (SupportWindow): the PIX code and the PayPal link, from release.local.json ("support": { "pix", "paypal" }).
if ($local.support) { $manifest.support = [ordered]@{ pix = [string]$local.support.pix; paypal = [string]$local.support.paypal } }
$json = $manifest | ConvertTo-Json -Depth 5
Write-InPlace $manifestPath ([Text.UTF8Encoding]::new($false).GetBytes($json))

"obsMix $version (build $build) published"
"  $folder\obsMix_latest_setup.exe  {0:N0} MB  sha256 $sha" -f ((Get-Item $setup).Length / 1MB)
"  $folder\build_updates\obsmix-version.json"
if (-not $setupUrl -or -not $manifestUrl) { Write-Warning 'release.local.json has no shared links yet: the app cannot find this update' }
