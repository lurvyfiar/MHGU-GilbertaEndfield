param(
    [string]$ZigExe = ''
)
$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'gilberta\tools\build_gilberta.ps1') -ZigExe $ZigExe
if ($LASTEXITCODE -ne 0) { throw 'build_gilberta.ps1 failed' }
& (Join-Path $PSScriptRoot 'valor_ls_vfx\tools\build_valor_nro.ps1') -ZigExe $ZigExe
if ($LASTEXITCODE -ne 0) { throw 'build_valor_nro.ps1 failed' }
Write-Host '[OK] Built GilbertaEndfield.dll and gilberta_valor_vfx.nro'