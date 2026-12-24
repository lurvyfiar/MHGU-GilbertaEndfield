param(
    [string]$Version  = 'v1.2',
    [string]$GameRoot = '',
    [string]$ArcDir   = '',
    [string]$OutDir   = ''
)
$ErrorActionPreference = 'Stop'
$utf8Bom   = New-Object System.Text.UTF8Encoding($true)
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$ascii     = New-Object System.Text.ASCIIEncoding

$repoRoot = $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($OutDir)) { $OutDir = Join-Path $repoRoot 'release' }
if ([string]::IsNullOrWhiteSpace($GameRoot)) { throw 'Please pass -GameRoot <mhgurecomp game root containing voices and gpk>' }
if ([string]::IsNullOrWhiteSpace($ArcDir)) { $ArcDir = Join-Path $repoRoot 'native_mod\gilberta_ctc\jaggi003\003' }

$srcDll = Join-Path $repoRoot 'build\GilbertaEndfield.dll'
if (!(Test-Path -LiteralPath $srcDll)) { $srcDll = Join-Path $GameRoot 'engine_modules\GilbertaEndfield\GilbertaEndfield.dll' }
$srcValorNro = Join-Path $repoRoot 'valor_ls_vfx\build\gilberta_valor_vfx.nro'
if (!(Test-Path -LiteralPath $srcValorNro)) { $srcValorNro = Join-Path $GameRoot 'mods\Gilberta_Valor_VFX\romfs\nativeNX\plugins\gilberta_valor_vfx.nro' }
$srcGpk       = Join-Path $GameRoot 'engine_modules\GilbertaEndfield\gilberta_ef2.gpk'
$srcVoiceIni  = Join-Path $GameRoot 'engine_modules\GilbertaEndfield\gilberta_voice.ini'
$srcVoicesDir = Join-Path $GameRoot 'engine_modules\GilbertaEndfield\voices'

foreach ($f in @($srcDll, $srcGpk, $srcValorNro)) {
    if (!(Test-Path -LiteralPath $f -PathType Leaf)) { throw "Missing required file: $f" }
}
$wavFiles = @(Get-ChildItem -LiteralPath $srcVoicesDir -Filter '*.wav' -File)
if ($wavFiles.Count -lt 20) { throw "Expected >= 20 voice wav files in $srcVoicesDir" }
$arcNames = @('helm.arc', 'body.arc', 'arm.arc', 'wst.arc', 'leg.arc')
foreach ($a in $arcNames) {
    if (!(Test-Path -LiteralPath (Join-Path $ArcDir $a) -PathType Leaf)) { throw "Missing ARC: $(Join-Path $ArcDir $a)" }
}

$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$stageDir = Join-Path $env:TEMP ("gilberta_stage_" + $Version + "_" + $stamp)
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$zipPath = Join-Path $OutDir ("Gilberta-Endfield-FullPack-$Version-$stamp.zip")

$dstEngine   = Join-Path $stageDir 'payload\engine_modules\GilbertaEndfield'
$dstVoices   = Join-Path $dstEngine 'voices'
$dstValor    = Join-Path $stageDir 'payload\mods_valor_vfx\Gilberta_Valor_VFX\romfs\nativeNX\plugins'
$dstSkinRoot = Join-Path $stageDir 'payload\mods_skin_003'
$dstSkinArc  = Join-Path $dstSkinRoot 'romfs\nativeNX\arc\player\com\f\003'
$dstScripts  = Join-Path $stageDir 'payload\scripts'
foreach ($d in @($dstEngine, $dstVoices, $dstValor, $dstSkinArc, $dstScripts)) {
    New-Item -ItemType Directory -Force -Path $d | Out-Null
}

Copy-Item -LiteralPath $srcDll      -Destination (Join-Path $dstEngine 'GilbertaEndfield.dll') -Force
Copy-Item -LiteralPath $srcGpk      -Destination (Join-Path $dstEngine 'gilberta_ef2.gpk') -Force
if (Test-Path -LiteralPath $srcVoiceIni) { Copy-Item -LiteralPath $srcVoiceIni -Destination (Join-Path $dstEngine 'gilberta_voice.ini') -Force }
foreach ($w in $wavFiles) { Copy-Item -LiteralPath $w.FullName -Destination (Join-Path $dstVoices $w.Name) -Force }
Copy-Item -LiteralPath $srcValorNro -Destination (Join-Path $dstValor 'gilberta_valor_vfx.nro') -Force
foreach ($a in $arcNames) { Copy-Item -LiteralPath (Join-Path $ArcDir $a) -Destination (Join-Path $dstSkinArc $a) -Force }
[System.IO.File]::WriteAllText((Join-Path $dstSkinRoot 'name.txt'), '洁尔佩塔', $utf8NoBom)

Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory($stageDir, $zipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)
Write-Host "[OK] Built release pack: $zipPath"