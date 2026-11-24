<#
.SYNOPSIS
  Saves obsMix's changes to OBS (branch "obsmix" in obs-studio/) as a patch series in patches/obs/.

.DESCRIPTION
  Run after committing any change inside obs-studio/ (branch "obsmix"). Writes one numbered
  .patch file per commit since the base OBS version (patches/obs/BASE), replacing the old ones.
  Commit the result in the obsMix repository.

.PARAMETER Base
  Records a new base OBS version (a tag such as 33.0.1) - used by obs-update.ps1 after an update.
#>
param([string]$Base)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$obs = Join-Path $root 'obs-studio'
$dir = Join-Path $root 'patches\obs'
$baseFile = Join-Path $dir 'BASE'

if ($Base) {
	Set-Content -Path $baseFile -Value $Base -Encoding ascii -NoNewline
}
$tag = (Get-Content $baseFile -Raw).Trim()

$branch = (git -C $obs rev-parse --abbrev-ref HEAD).Trim()
if ($branch -ne 'obsmix') { throw "obs-studio is on branch '$branch'; the obsMix changes live on 'obsmix'." }
$dirty = git -C $obs status --porcelain --untracked-files=no
if ($dirty) { throw "obs-studio has uncommitted changes: commit them on 'obsmix' first.`n$dirty" }

Get-ChildItem $dir -Filter '*.patch' | Remove-Item
git -C $obs format-patch --quiet --no-signature --zero-commit --no-numbered "$tag..obsmix" -o $dir
if ($LASTEXITCODE -ne 0) { throw 'git format-patch failed' }

$count = (Get-ChildItem $dir -Filter '*.patch').Count
Write-Host "patches/obs: $count patch(es) on top of OBS $tag"
Get-ChildItem $dir -Filter '*.patch' | ForEach-Object { Write-Host "  $($_.Name)" }
