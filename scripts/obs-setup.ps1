<#
.SYNOPSIS
  Sets up obs-studio/ on a new machine: clones OBS at the base version (patches/obs/BASE),
  applies obsMix's patches and builds. See docs/08-base-obs.md.
#>
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$obs = Join-Path $root 'obs-studio'
$patches = Join-Path $root 'patches\obs'
$tag = (Get-Content (Join-Path $patches 'BASE') -Raw).Trim()
$cmake = Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Links\cmake.exe'
if (-not (Test-Path $cmake)) { $cmake = 'cmake' }

if (Test-Path $obs) { throw 'obs-studio/ already exists. To change the OBS version use scripts\obs-update.ps1.' }

Write-Host "Cloning OBS $tag..."
git clone --quiet --branch $tag --recurse-submodules https://github.com/obsproject/obs-studio.git $obs
if ($LASTEXITCODE -ne 0) { throw 'git clone failed' }
git -C $obs checkout --quiet -b obsmix
$files = (Get-ChildItem $patches -Filter '*.patch' | Sort-Object Name).FullName
git -C $obs -c user.name=rafalau -c user.email=rafa.lau@me.com am --3way --keep-cr @files
if ($LASTEXITCODE -ne 0) { throw 'A patch did not apply to a clean OBS checkout (the series is broken).' }

if ($NoBuild) { return }
Push-Location $obs
try {
	& $cmake --preset windows-x64 -G 'Visual Studio 17 2022'
	if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
	& $cmake --build build_x64 --config RelWithDebInfo --parallel
	if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
} finally { Pop-Location }
Write-Host "Done: obs-studio\build_x64\rundir\RelWithDebInfo\bin\64bit\obsmix.exe" -ForegroundColor Green
