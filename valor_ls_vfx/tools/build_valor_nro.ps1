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
$bld  = Join-Path $root 'valor_ls_vfx\build'
$zigCache = Join-Path $bld 'zig_cache'
New-Item -ItemType Directory -Force -Path $bld, $zigCache | Out-Null
$env:ZIG_LOCAL_CACHE_DIR  = $zigCache
$env:ZIG_GLOBAL_CACHE_DIR = $zigCache
$env:TEMP                 = $zigCache
$env:TMP                  = $zigCache

$cflags = @(
    '-target', 'arm-freestanding-eabi', '-mcpu=cortex_a57', '-mfloat-abi=softfp', '-mfpu=neon', '-marm',
    '-O2', '-fPIC', '-fvisibility=hidden', '-ffreestanding', '-fno-exceptions',
    '-fno-asynchronous-unwind-tables', '-fno-unwind-tables', '-fno-stack-protector',
    '-Wall', '-Wextra', '-I', (Join-Path $root 'src')
)
$ldflags = @(
    'ld.lld', '-m', 'armelf_linux_eabi', '-shared', '--hash-style=sysv',
    '--allow-shlib-undefined', '--build-id=none', '-z', 'max-page-size=0x1000',
    '-Bsymbolic', '-T', (Join-Path $root 'tools\nro.ld')
)
$crt0 = Join-Path $bld 'nro_crt0.o'
$obj  = Join-Path $bld 'gilberta_valor_vfx_nro.o'
$elf  = Join-Path $bld 'gilberta_valor_vfx.elf'
$nro  = Join-Path $bld 'gilberta_valor_vfx.nro'

& $ZigExe cc @cflags -c (Join-Path $root 'tools\nro_crt0.S') -o $crt0
if ($LASTEXITCODE -ne 0) { throw 'nro_crt0.S failed' }
& $ZigExe cc @cflags -c (Join-Path $root 'valor_ls_vfx\nro\gilberta_valor_vfx_nro.c') -o $obj
if ($LASTEXITCODE -ne 0) { throw 'gilberta_valor_vfx_nro.c failed' }
& $ZigExe @ldflags $crt0 $obj -o $elf
if ($LASTEXITCODE -ne 0) { throw 'Link failed' }
& node (Join-Path $root 'tools\elf2nro.js') $elf $nro
if ($LASTEXITCODE -ne 0) { throw 'elf2nro failed' }
Write-Host "[build] Built $nro ($((Get-Item -LiteralPath $nro).Length) bytes)"

if ($Deploy) {
    if ([string]::IsNullOrWhiteSpace($GameRoot)) { throw 'Please pass -GameRoot <path> when using -Deploy' }
    $modDir = Join-Path $GameRoot 'mods\Gilberta_Valor_VFX\romfs\nativeNX\plugins'
    New-Item -ItemType Directory -Force -Path $modDir | Out-Null
    Copy-Item -LiteralPath $nro -Destination (Join-Path $modDir 'gilberta_valor_vfx.nro') -Force
    Write-Host "[DEPLOY] Installed to $modDir\gilberta_valor_vfx.nro"
}