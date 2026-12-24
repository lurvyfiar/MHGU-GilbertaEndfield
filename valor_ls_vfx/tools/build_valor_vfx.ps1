param(
    [string]$ZigExe = ''
)
$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($ZigExe)) {
    if (-not [string]::IsNullOrWhiteSpace($env:ZIG_EXE) -and (Test-Path -LiteralPath $env:ZIG_EXE)) { $ZigExe = $env:ZIG_EXE } else { $ZigExe = 'zig' }
}
$root    = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$modRoot = Join-Path $root 'valor_ls_vfx'
$bld     = Join-Path $modRoot 'build'
$zigCache = Join-Path $bld 'zig_cache'
New-Item -ItemType Directory -Force -Path $bld, $zigCache | Out-Null
$env:ZIG_LOCAL_CACHE_DIR  = $zigCache
$env:ZIG_GLOBAL_CACHE_DIR = $zigCache
$env:TEMP                 = $zigCache
$env:TMP                  = $zigCache

$cflags = @(
    '-target', 'x86_64-windows-gnu', '-O2', '-Wall', '-Wextra',
    '-I', (Join-Path $modRoot 'include'),
    '-I', (Join-Path $root 'gilberta\include'),
    '-I', (Join-Path $root 'gilberta\backend')
)
$stateObj  = Join-Path $bld 'valor_ls_state.o'
$shaderObj = Join-Path $bld 'valor_ls_shaders.o'
$vfxObj    = Join-Path $bld 'valor_ls_vfx.o'
$testExe   = Join-Path $bld 'test_valor_state.exe'

& $ZigExe cc @cflags -c (Join-Path $modRoot 'src\valor_ls_state.c') -o $stateObj
if ($LASTEXITCODE -ne 0) { throw 'valor_ls_state.c failed' }
& $ZigExe cc @cflags -c (Join-Path $modRoot 'src\valor_ls_shaders.c') -o $shaderObj
if ($LASTEXITCODE -ne 0) { throw 'valor_ls_shaders.c failed' }
& $ZigExe cc @cflags -c (Join-Path $modRoot 'src\valor_ls_vfx.c') -o $vfxObj
if ($LASTEXITCODE -ne 0) { throw 'valor_ls_vfx.c failed' }
& $ZigExe cc @cflags (Join-Path $modRoot 'tools\test_valor_state.c') $stateObj -lm -o $testExe
if ($LASTEXITCODE -ne 0) { throw 'test_valor_state.exe build failed' }
& $testExe
if ($LASTEXITCODE -ne 0) { throw 'test_valor_state.exe failed' }
Write-Host '[OK] Valor Longsword VFX standalone unit test passed.'