param(
    [string]$ZigExe = '',
    [switch]$Deploy,
    [string]$GameRoot = ''
)
$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($ZigExe)) {
    if (-not [string]::IsNullOrWhiteSpace($env:ZIG_EXE) -and (Test-Path -LiteralPath $env:ZIG_EXE)) { $ZigExe = $env:ZIG_EXE } else { $ZigExe = 'zig' }
}
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$bld  = Join-Path $root 'build'
$zigCache = Join-Path $bld 'zig_cache'
New-Item -ItemType Directory -Force -Path $bld, $zigCache | Out-Null
$env:ZIG_LOCAL_CACHE_DIR  = $zigCache
$env:ZIG_GLOBAL_CACHE_DIR = $zigCache
$env:TEMP                 = $zigCache
$env:TMP                  = $zigCache

$incShared  = Join-Path $root 'gilberta\include'
$incBackend = Join-Path $root 'gilberta\backend'
$incValor   = Join-Path $root 'valor_ls_vfx\include'
$feSrc      = Join-Path $root 'gilberta\frontend\gilberta_frontend.c'
$feEf2Src   = Join-Path $root 'gilberta\frontend\gilberta_ef2_shaders.c'
$beSrc      = Join-Path $root 'gilberta\backend\gilberta_backend.c'
$voSrc      = Join-Path $root 'gilberta\backend\gilberta_voice.c'
$vStateSrc  = Join-Path $root 'valor_ls_vfx\src\valor_ls_state.c'
$vShaderSrc = Join-Path $root 'valor_ls_vfx\src\valor_ls_shaders.c'
$vVfxSrc    = Join-Path $root 'valor_ls_vfx\src\valor_ls_vfx.c'

$feObj      = Join-Path $bld 'gilberta_frontend.o'
$feEf2Obj   = Join-Path $bld 'gilberta_ef2_shaders.o'
$beObj      = Join-Path $bld 'gilberta_backend.o'
$voObj      = Join-Path $bld 'gilberta_voice.o'
$vStateObj  = Join-Path $bld 'valor_ls_state.o'
$vShaderObj = Join-Path $bld 'valor_ls_shaders.o'
$vVfxObj    = Join-Path $bld 'valor_ls_vfx.o'
$outDll     = Join-Path $bld 'GilbertaEndfield.dll'

$cflags = @('-target', 'x86_64-windows-gnu', '-O2', '-Wall', '-Wextra', '-I', $incShared, '-I', $incBackend, '-I', $incValor)

Write-Host '[1/5] Compiling Gilberta frontend...'
& $ZigExe cc @cflags -c $feSrc -o $feObj
if ($LASTEXITCODE -ne 0) { throw 'Frontend compile failed' }
& $ZigExe cc @cflags -c $feEf2Src -o $feEf2Obj
if ($LASTEXITCODE -ne 0) { throw 'Frontend EF2 shaders compile failed' }

Write-Host '[2/5] Compiling Valor Longsword VFX...'
& $ZigExe cc @cflags -c $vStateSrc -o $vStateObj
if ($LASTEXITCODE -ne 0) { throw 'Valor state compile failed' }
& $ZigExe cc @cflags -c $vShaderSrc -o $vShaderObj
if ($LASTEXITCODE -ne 0) { throw 'Valor shaders compile failed' }
& $ZigExe cc @cflags -c $vVfxSrc -o $vVfxObj
if ($LASTEXITCODE -ne 0) { throw 'Valor VFX compile failed' }

Write-Host '[3/5] Compiling Gilberta backend & voice...'
& $ZigExe cc @cflags -c $beSrc -o $beObj
if ($LASTEXITCODE -ne 0) { throw 'Backend compile failed' }
& $ZigExe cc @cflags -c $voSrc -o $voObj
if ($LASTEXITCODE -ne 0) { throw 'Voice engine compile failed' }

Write-Host "[4/5] Linking $outDll..."
& $ZigExe cc -target x86_64-windows-gnu -O2 -shared $feObj $feEf2Obj $beObj $voObj $vStateObj $vShaderObj $vVfxObj -lkernel32 -luser32 -lwinmm -o $outDll
if ($LASTEXITCODE -ne 0) { throw 'DLL link failed' }
Write-Host "[5/5] Built $outDll ($((Get-Item -LiteralPath $outDll).Length) bytes)"

if ($Deploy) {
    if ([string]::IsNullOrWhiteSpace($GameRoot)) { throw 'Please pass -GameRoot <path> when using -Deploy' }
    $modDir = Join-Path $GameRoot 'engine_modules\GilbertaEndfield'
    New-Item -ItemType Directory -Force -Path $modDir | Out-Null
    Copy-Item -LiteralPath $outDll -Destination (Join-Path $modDir 'GilbertaEndfield.dll') -Force
    Write-Host "[DEPLOY] Installed to $modDir\GilbertaEndfield.dll"
}