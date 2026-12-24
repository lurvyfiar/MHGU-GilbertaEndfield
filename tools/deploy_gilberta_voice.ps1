param(
    [string]$ZigExe = '',
    [string]$GameRoot = ''
)
$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($GameRoot)) { throw 'Please pass -GameRoot <mhgurecomp game root>' }
$repoRoot = Split-Path -Parent $PSScriptRoot

Write-Host '=== [1/3] Building Gilberta Native Voice Packs ===' -ForegroundColor Cyan
& python (Join-Path $repoRoot 'tools\build_gilberta_vo_arc.py')
if ($LASTEXITCODE -ne 0) { throw 'build_gilberta_vo_arc.py failed' }

$staleGlobal = Join-Path $GameRoot 'mods\Gilberta_Valor_VFX\romfs\nativeNX\arc\player\com\f\vo\01.arc'
if (Test-Path -LiteralPath $staleGlobal) {
    $bakPath = $staleGlobal + '.bak_' + (Get-Date -Format 'yyyyMMdd_HHmmss')
    Move-Item -LiteralPath $staleGlobal -Destination $bakPath
    Write-Host "[BACKUP] Moved stale global 01.arc to $bakPath" -ForegroundColor Yellow
}

Write-Host '=== [2/3] Building & Deploying gilberta_valor_vfx.nro ===' -ForegroundColor Cyan
& (Join-Path $repoRoot 'valor_ls_vfx\tools\build_valor_nro.ps1') -ZigExe $ZigExe -Deploy -GameRoot $GameRoot
if ($LASTEXITCODE -ne 0) { throw 'build_valor_nro.ps1 failed' }

Write-Host '=== [3/3] Building & Deploying GilbertaEndfield.dll ===' -ForegroundColor Cyan
& (Join-Path $repoRoot 'gilberta\tools\build_gilberta.ps1') -ZigExe $ZigExe -Deploy -GameRoot $GameRoot
if ($LASTEXITCODE -ne 0) { throw 'build_gilberta.ps1 failed' }
Write-Host '[OK] Gilberta voice and binaries deployed.' -ForegroundColor Green