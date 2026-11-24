<#
.SYNOPSIS
  Moves obsMix to another OBS version: applies patches/obs/*.patch on top of the new OBS tag and
  builds. See docs/08-base-obs.md.

.EXAMPLE
  .\scripts\obs-update.ps1 -Tag 33.0.1
  # conflicts? resolve them in obs-studio/, then:  git -C obs-studio am --continue
  .\scripts\obs-update.ps1 -Tag 33.0.1 -Continue

.DESCRIPTION
  1. Keeps the current branch as obsmix-<old base> (to go back: git -C obs-studio checkout obsmix-<old>).
  2. Creates "obsmix" from the new tag and applies the patch series (git am -3).
  3. Updates submodules, reconfigures (preset windows-x64, VS 2022) and builds the whole tree.
  Then test (docs/08-base-obs.md, "Depois de atualizar") and record the new base:
     .\scripts\obs-export-patches.ps1 -Base <tag>
#>
param(
	[Parameter(Mandatory = $true)][string]$Tag,
	[switch]$Continue,
	[switch]$NoBuild
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$obs = Join-Path $root 'obs-studio'
$patches = Join-Path $root 'patches\obs'
$oldBase = (Get-Content (Join-Path $patches 'BASE') -Raw).Trim()
$cmake = Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Links\cmake.exe'
if (-not (Test-Path $cmake)) { $cmake = 'cmake' }

function Git { git -C $obs @args; if ($LASTEXITCODE -ne 0) { throw "git $args failed" } }

if (-not $Continue) {
	if (git -C $obs status --porcelain --untracked-files=no) { throw 'obs-studio has uncommitted changes.' }
	Write-Host "Fetching OBS $Tag..."
	Git fetch --quiet origin tag $Tag --no-tags

	$backup = "obsmix-$oldBase"
	if (git -C $obs branch --list $backup) { $backup = "obsmix-$oldBase-$(Get-Date -Format yyyyMMddHHmm)" }
	Git branch -m obsmix $backup
	Write-Host "Previous version kept as branch $backup"
	Git checkout --quiet -b obsmix $Tag

	Write-Host "Applying $((Get-ChildItem $patches -Filter '*.patch').Count) obsMix patch(es)..."
	$files = (Get-ChildItem $patches -Filter '*.patch' | Sort-Object Name).FullName
	git -C $obs -c user.name=rafalau -c user.email=rafa.lau@me.com am --3way --keep-cr @files
	if ($LASTEXITCODE -ne 0) {
		Write-Host ''
		Write-Host 'CONFLICT while applying a patch. Files to fix:' -ForegroundColor Yellow
		git -C $obs diff --name-only --diff-filter=U
		Write-Host @"

Fix them in obs-studio/ (keep OBS's new code and re-add obsMix's change; docs/08-base-obs.md
explains what each patch does), then:
   git -C obs-studio add <files>
   git -C obs-studio am --continue
   .\scripts\obs-update.ps1 -Tag $Tag -Continue
To give up and go back:  git -C obs-studio am --abort; git -C obs-studio checkout $backup
"@
		exit 1
	}
}

if (Test-Path (Join-Path $obs '.git\rebase-apply')) { throw 'A patch is still being applied (git am). Finish it first.' }

Write-Host 'Updating submodules...'
Git submodule update --init --recursive --quiet

if ($NoBuild) { return }
Push-Location $obs
try {
	Write-Host 'Configuring (preset windows-x64; downloads the dependencies of this OBS version)...'
	& $cmake --preset windows-x64 -G 'Visual Studio 17 2022'
	if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
	Write-Host 'Building the whole tree (RelWithDebInfo; libobs changed, so plugins must be rebuilt too)...'
	& $cmake --build build_x64 --config RelWithDebInfo --parallel
	if ($LASTEXITCODE -ne 0) { throw 'Build failed: see the errors above (OBS API changes are usually in app/src).' }
} finally { Pop-Location }

Write-Host ''
Write-Host "OBS $Tag + obsMix patches built." -ForegroundColor Green
Write-Host "Now test (docs/08-base-obs.md) and then:  .\scripts\obs-export-patches.ps1 -Base $Tag"
