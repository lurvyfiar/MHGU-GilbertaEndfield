param(
    [string]$Version  = 'v1.0',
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
if (!(Test-Path -LiteralPath $srcDll -PathType Leaf)) {
    $srcDll = Join-Path $GameRoot 'engine_modules\GilbertaEndfield\GilbertaEndfield.dll'
}
$srcValorNro = Join-Path $repoRoot 'valor_ls_vfx\build\gilberta_valor_vfx.nro'
if (!(Test-Path -LiteralPath $srcValorNro -PathType Leaf)) {
    $srcValorNro = Join-Path $GameRoot 'mods\Gilberta_Valor_VFX\romfs\nativeNX\plugins\gilberta_valor_vfx.nro'
}
$srcGpk       = Join-Path $GameRoot 'engine_modules\GilbertaEndfield\gilberta_ef2.gpk'
$srcVoiceIni  = Join-Path $GameRoot 'engine_modules\GilbertaEndfield\gilberta_voice.ini'
$srcVoicesDir = Join-Path $GameRoot 'engine_modules\GilbertaEndfield\voices'

foreach ($f in @($srcDll, $srcGpk, $srcValorNro)) {
    if (!(Test-Path -LiteralPath $f -PathType Leaf)) { throw "Missing required file: $f" }
}
$wavFiles = @(Get-ChildItem -LiteralPath $srcVoicesDir -Filter '*.wav' -File -ErrorAction SilentlyContinue)
if ($wavFiles.Count -lt 20) {
    throw "Expected >= 20 voice wav files in $srcVoicesDir, found $($wavFiles.Count)"
}
$arcNames = @('helm.arc', 'body.arc', 'arm.arc', 'wst.arc', 'leg.arc')
foreach ($a in $arcNames) {
    $ap = Join-Path $ArcDir $a
    if (!(Test-Path -LiteralPath $ap -PathType Leaf)) { throw "Missing Jaggi 003 ARC: $ap" }
}

$stamp    = Get-Date -Format 'yyyyMMdd_HHmmss'
$stageDir = Join-Path $env:TEMP ("gilberta_stage_" + $Version + "_" + $stamp)
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$zipPath  = Join-Path $OutDir ("Gilberta-Endfield-FullPack-$Version.zip")
if (Test-Path -LiteralPath $zipPath) {
    Remove-Item -LiteralPath $zipPath -Force
}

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
Copy-Item -LiteralPath $srcGpk      -Destination (Join-Path $dstEngine 'gilberta_ef2.gpk')     -Force
if (Test-Path -LiteralPath $srcVoiceIni -PathType Leaf) {
    Copy-Item -LiteralPath $srcVoiceIni -Destination (Join-Path $dstEngine 'gilberta_voice.ini') -Force
}
foreach ($w in $wavFiles) {
    Copy-Item -LiteralPath $w.FullName -Destination (Join-Path $dstVoices $w.Name) -Force
}
Copy-Item -LiteralPath $srcValorNro -Destination (Join-Path $dstValor 'gilberta_valor_vfx.nro') -Force
foreach ($a in $arcNames) {
    Copy-Item -LiteralPath (Join-Path $ArcDir $a) -Destination (Join-Path $dstSkinArc $a) -Force
}
[System.IO.File]::WriteAllText((Join-Path $dstSkinRoot 'name.txt'), '洁尔佩塔', $utf8NoBom)

$helperPs1 = @'
param(
    [switch]$Uninstall,
    [string]$GameDir = '',
    [switch]$NonInteractive
)

$ErrorActionPreference = 'Stop'
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$packRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$payload  = Join-Path $packRoot 'payload'

function Pick-GameDirectory {
    param([string]$Initial)
    if ($Initial -and $Initial.Trim() -ne '') {
        return $Initial.Trim().Trim('"')
    }
    try {
        Add-Type -AssemblyName System.Windows.Forms | Out-Null
        $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
        $dlg.Description = '请选择 mhgurecomp 游戏根目录（包含 mods 和 runtime 文件夹的目录）'
        $dlg.ShowNewFolderButton = $false
        if ($dlg.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) {
            return $dlg.SelectedPath
        }
    } catch {}
    $inputPath = Read-Host '请输入 mhgurecomp 游戏根目录路径（例如 D:\Games\V0.20.0）'
    return $inputPath.Trim().Trim('"')
}

function Copy-Tree {
    param([string]$Src, [string]$Dst)
    New-Item -ItemType Directory -Force -Path $Dst | Out-Null
    Copy-Item -Path (Join-Path $Src '*') -Destination $Dst -Recurse -Force
}

function Update-EnabledTxt {
    param([string]$EngineDir, [string]$ModuleName, [bool]$Enable)
    New-Item -ItemType Directory -Force -Path $EngineDir | Out-Null
    $enFile = Join-Path $EngineDir 'enabled.txt'
    $lines = New-Object System.Collections.Generic.List[string]
    if (Test-Path -LiteralPath $enFile -PathType Leaf) {
        $bak = Join-Path $EngineDir 'enabled.txt.bak_gilberta'
        if (!(Test-Path -LiteralPath $bak)) {
            Copy-Item -LiteralPath $enFile -Destination $bak -Force
        }
        foreach ($raw in [System.IO.File]::ReadAllLines($enFile)) {
            $t = $raw.Trim()
            if ($t -ne '') { [void]$lines.Add($t) }
        }
    }
    if ($Enable) {
        if (-not ($lines -contains $ModuleName)) { [void]$lines.Add($ModuleName) }
        [System.IO.File]::WriteAllLines($enFile, $lines.ToArray(), $utf8NoBom)
    } elseif (Test-Path -LiteralPath $enFile -PathType Leaf) {
        $kept = @($lines | Where-Object { $_ -ne $ModuleName })
        [System.IO.File]::WriteAllLines($enFile, $kept, $utf8NoBom)
    }
}

function Fail-And-Stop {
    param([string]$Reason)
    Write-Host ''
    Write-Host '[不合格 / 已中止] 未满足安装条件，未对游戏目录做任何修改：' -ForegroundColor Red
    Write-Host "  原因：$Reason" -ForegroundColor Yellow
    Write-Host ''
    if (!$NonInteractive) { Pause }
    exit 1
}

function Test-WritableDir {
    param([string]$DirPath)
    try {
        if (!(Test-Path -LiteralPath $DirPath -PathType Container)) {
            New-Item -ItemType Directory -Force -Path $DirPath | Out-Null
        }
        $probe = Join-Path $DirPath ('.gilberta_write_test_' + [guid]::NewGuid().ToString('N'))
        [System.IO.File]::WriteAllText($probe, 'ok')
        Remove-Item -LiteralPath $probe -Force
        return $true
    } catch {
        return $false
    }
}

Write-Host '============================================================' -ForegroundColor Cyan
if ($Uninstall) {
    Write-Host '          洁尔佩塔（Gilberta）MHGU Mod 一键卸载工具' -ForegroundColor Yellow
} else {
    Write-Host '          洁尔佩塔（Gilberta）MHGU Mod 一键安装工具' -ForegroundColor Green
}
Write-Host '============================================================' -ForegroundColor Cyan
Write-Host ''

if (-not [Environment]::Is64BitOperatingSystem) {
    Fail-And-Stop '当前系统不是 64 位 Windows，GilbertaEndfield.dll 仅支持 64 位 Windows PC 版 mhgurecomp。'
}

if (-not $Uninstall) {
    $reqPayload = @(
        'engine_modules\GilbertaEndfield\GilbertaEndfield.dll',
        'engine_modules\GilbertaEndfield\gilberta_ef2.gpk',
        'mods_valor_vfx\Gilberta_Valor_VFX\romfs\nativeNX\plugins\gilberta_valor_vfx.nro',
        'mods_skin_003\romfs\nativeNX\arc\player\com\f\003\helm.arc',
        'mods_skin_003\romfs\nativeNX\arc\player\com\f\003\body.arc',
        'mods_skin_003\romfs\nativeNX\arc\player\com\f\003\arm.arc',
        'mods_skin_003\romfs\nativeNX\arc\player\com\f\003\wst.arc',
        'mods_skin_003\romfs\nativeNX\arc\player\com\f\003\leg.arc'
    )
    foreach ($rel in $reqPayload) {
        if (!(Test-Path -LiteralPath (Join-Path $payload $rel) -PathType Leaf)) {
            Fail-And-Stop "安装包文件不完整（缺少 payload\$rel）。请先将整个 ZIP 完整解压到文件夹后再双击运行，不要在压缩软件内直接双击！"
        }
    }
    $wavCnt = @(Get-ChildItem -LiteralPath (Join-Path $payload 'engine_modules\GilbertaEndfield\voices') -Filter '*.wav' -File -ErrorAction SilentlyContinue).Count
    if ($wavCnt -lt 20) {
        Fail-And-Stop "安装包语音文件不完整（仅发现 $wavCnt 条，应为 26 条）。请重新完整解压压缩包。"
    }
}

$running = @(Get-Process -Name 'mhgurecomp' -ErrorAction SilentlyContinue)
if ($running.Count -gt 0) {
    Fail-And-Stop '检测到 mhgurecomp.exe 正在运行！请先完全关闭游戏后再执行安装/卸载，避免文件被占用。'
}

$target = Pick-GameDirectory -Initial $GameDir
if ([string]::IsNullOrWhiteSpace($target) -or !(Test-Path -LiteralPath $target -PathType Container)) {
    Fail-And-Stop '未选择有效的游戏根目录。'
}

$modsDir   = Join-Path $target 'mods'
$engineDir = Join-Path $target 'engine_modules'
$exeCheck  = Join-Path $target 'runtime\mhgurecomp.exe'

if (!(Test-Path -LiteralPath $exeCheck -PathType Leaf)) {
    $leaf = Split-Path -Leaf $target
    if ($leaf -in @('mods', 'runtime', 'engine_modules')) {
        Fail-And-Stop "你选中的是子目录「$leaf」，请选择它的上一级游戏根目录（包含 runtime\mhgurecomp.exe 的文件夹）。"
    }
    Fail-And-Stop "所选目录不是有效的 PC 版 mhgurecomp 游戏根目录（缺少 runtime\mhgurecomp.exe）：$target"
}

if (-not $Uninstall) {
    Write-Host '[预检] 正在检测 mhgurecomp.exe 是否支持引擎模块与 Forge 桥接...'
    try {
        $exeBytes = [System.IO.File]::ReadAllBytes($exeCheck)
        $exeAscii = [System.Text.Encoding]::ASCII.GetString($exeBytes)
        if ($exeAscii.IndexOf('mhgu_engine_module_api', [System.StringComparison]::Ordinal) -lt 0 -or
            $exeAscii.IndexOf('engine_modules', [System.StringComparison]::Ordinal) -lt 0) {
            Fail-And-Stop '当前 runtime\mhgurecomp.exe 不支持 engine_modules 扩展模块接口，无法加载洁尔佩塔核心模块。'
        }
        if ($exeAscii.IndexOf('loader_find_symbol', [System.StringComparison]::Ordinal) -lt 0) {
            Fail-And-Stop '当前 runtime\mhgurecomp.exe 未导出 loader_find_symbol，无法与勇气太刀刀光/语音伴侣插件通信。'
        }
    } catch {
        Fail-And-Stop "无法读取 runtime\mhgurecomp.exe 进行兼容性检测：$($_.Exception.Message)"
    }
}

if (-not (Test-WritableDir -DirPath $modsDir) -or -not (Test-WritableDir -DirPath $engineDir)) {
    Fail-And-Stop "对游戏目录没有写入权限（$target）。请右键以管理员身份运行，或将游戏移出受保护目录（如 Program Files）。"
}
Write-Host '[预检通过] 环境、游戏目录、mhgurecomp 引擎模块支持与写权限全部合格！' -ForegroundColor Green
Write-Host ''

$wardrobeRoot  = Join-Path $modsDir 'MHGU_Wardrobe_Forge'
$wardrobeSkin  = Join-Path $wardrobeRoot 'romfs\nativeNX\skin\mods\Gilberta'
$standaloneMod = Join-Path $modsDir 'Gilberta'
$valorMod      = Join-Path $modsDir 'Gilberta_Valor_VFX'
$engineMod     = Join-Path $engineDir 'GilbertaEndfield'

if ($Uninstall) {
    Write-Host '[1/3] 清理引擎模块与 enabled.txt...'
    if (Test-Path -LiteralPath $engineMod) {
        Remove-Item -LiteralPath $engineMod -Recurse -Force
        Write-Host "  - 已删除 $engineMod"
    }
    Update-EnabledTxt -EngineDir $engineDir -ModuleName 'GilbertaEndfield' -Enable:$false
    Write-Host '  - 已从 engine_modules\enabled.txt 移除 GilbertaEndfield'

    Write-Host '[2/3] 清理 Mod 文件...'
    foreach ($p in @($valorMod, $standaloneMod, $wardrobeSkin)) {
        if (Test-Path -LiteralPath $p) {
            Remove-Item -LiteralPath $p -Recurse -Force
            Write-Host "  - 已删除 $p"
        }
    }

    Write-Host '[3/3] 卸载完成！' -ForegroundColor Green
    Write-Host '（注：已保留你的猎人衣橱本体、其他 Mod 与 enabled.txt 中的其他模块。）'
    if (!$NonInteractive) { Pause }
    exit 0
}

New-Item -ItemType Directory -Force -Path $modsDir   | Out-Null
New-Item -ItemType Directory -Force -Path $engineDir | Out-Null

Write-Host '[1/3] 部署核心引擎模块（高清模型 / 物理 / 刀光 / 26条语音）...'
$keepIni = $null
$existingIni = Join-Path $engineMod 'gilberta_voice.ini'
if (Test-Path -LiteralPath $existingIni -PathType Leaf) {
    $keepIni = [System.IO.File]::ReadAllBytes($existingIni)
}
Copy-Tree -Src (Join-Path $payload 'engine_modules\GilbertaEndfield') -Dst $engineMod
if ($null -ne $keepIni) {
    [System.IO.File]::WriteAllBytes($existingIni, $keepIni)
    Write-Host '  - 检测到已有 gilberta_voice.ini，已保留你的自定义语音设置'
}
Update-EnabledTxt -EngineDir $engineDir -ModuleName 'GilbertaEndfield' -Enable:$true
Write-Host "  - 已安装至 $engineMod 并自动写入 enabled.txt"

$hasWardrobe = Test-Path -LiteralPath $wardrobeRoot -PathType Container
if ($hasWardrobe) {
    Write-Host '[2/3] 检测到猎人衣橱（MHGU_Wardrobe_Forge），自动启用【衣橱联动模式】...' -ForegroundColor Cyan
    if (Test-Path -LiteralPath $standaloneMod) {
        Remove-Item -LiteralPath $standaloneMod -Recurse -Force
        Write-Host "  - 已清理旧的独立直装目录 $standaloneMod，避免与衣橱重复加载"
    }
    Copy-Tree -Src (Join-Path $payload 'mods_skin_003') -Dst $wardrobeSkin
    Copy-Tree -Src (Join-Path $payload 'mods_valor_vfx\Gilberta_Valor_VFX') -Dst $valorMod
    Write-Host "  - 皮肤已安装至 $wardrobeSkin（未改动衣橱本体与 choices.bin）"
    Write-Host "  - 伴侣插件已安装至 $valorMod"
    Write-Host ''
    Write-Host '[3/3] 安装完成！使用方法：' -ForegroundColor Green
    Write-Host '  1. 启动游戏进入村庄，打开「选项 -> Mod 选项 -> 猎人衣橱」（或按 Insert -> Plugin UI -> Hunter Wardrobe）；'
    Write-Host '  2. 在玩家外观中选择「洁尔佩塔」即可生效（不挑身上装备）；'
    Write-Host '  3. 游戏内按 F9 可呼出洁尔佩塔实时调试面板（在 V0.20.0 上可用）。'
} else {
    Write-Host '[2/3] 未检测到猎人衣橱，自动启用【零前置直装模式（替换女狗龙套 003）】...' -ForegroundColor Cyan
    if (Test-Path -LiteralPath $valorMod) { Remove-Item -LiteralPath $valorMod -Recurse -Force }
    if (Test-Path -LiteralPath $standaloneMod) { Remove-Item -LiteralPath $standaloneMod -Recurse -Force }
    Copy-Tree -Src (Join-Path $payload 'mods_skin_003\romfs') -Dst (Join-Path $standaloneMod 'romfs')
    Copy-Tree -Src (Join-Path $payload 'mods_valor_vfx\Gilberta_Valor_VFX\romfs') -Dst (Join-Path $standaloneMod 'romfs')
    Write-Host "  - 已合并安装至单文件夹 $standaloneMod"
    Write-Host ''
    Write-Host '[3/3] 安装完成！使用方法：' -ForegroundColor Green
    Write-Host '  1. 启动游戏，穿戴或幻化女性【狗龙套（剑士 003）】：狗龙头盔 / 铠甲 / 腕甲 / 腰甲 / 重靴（下位与上位 S 同号）；'
    Write-Host '  2. 穿上后将自动激活终末地高清模型、139 骨原生物理、薄荷青勇气太刀特效与 26 条洁尔佩塔战斗语音；'
    Write-Host '  3. 游戏内按 F9 可呼出洁尔佩塔实时调试面板（在 V0.20.0 上可用）。'
}

Write-Host ''
if (!$NonInteractive) { Pause }
exit 0
'@

[System.IO.File]::WriteAllText((Join-Path $dstScripts 'install_helper.ps1'), $helperPs1, $utf8Bom)
[System.IO.File]::WriteAllText((Join-Path $stageDir '安装洁尔佩塔Mod.bat'), "@echo off`r`npowershell -NoProfile -ExecutionPolicy Bypass -File `"%~dp0payload\scripts\install_helper.ps1`" %*`r`n", $ascii)
[System.IO.File]::WriteAllText((Join-Path $stageDir '卸载洁尔佩塔Mod.bat'), "@echo off`r`npowershell -NoProfile -ExecutionPolicy Bypass -File `"%~dp0payload\scripts\install_helper.ps1`" -Uninstall %*`r`n", $ascii)

$readme = @"
============================================================
  洁尔佩塔（Gilberta）MHGU PC 完整合集包 ($Version)
============================================================

【包含功能】
1. 终末地无损高清角色模型 + 二次元着色器（双层虹膜视差 / 角膜焦散 / 双侧冷暖边缘光）
2. 139 根原生 CTC 物理骨骼 + 11 个身体碰撞胶囊
3. 勇气太刀薄荷青自定义 3D 刀光 + 原版刀身染色（支持高面数扩展武器，保护原版 GP 反击特效）
4. 26 条洁尔佩塔中文战斗语音（随皮肤动态静音本地原版语音，换回原版自动恢复）

【环境与兼容说明】
- 适用平台：Windows PC 版 mhgurecomp + MHGU 1.4.0 游戏本体
- 在 mhgurecomp V0.20.0 上支持全部功能 + CPU 镜像加速 + F9 面板；
- 在其他支持 engine_modules (API v1) 的 PC 版 mhgurecomp 上可自动安全降级为原生 Vulkan 映射模式运行。

【一键安装（推荐）】
1. 将本压缩包完整解压到任意临时文件夹；
2. 双击运行「安装洁尔佩塔Mod.bat」，选择 mhgurecomp 游戏根目录；
3. 若已安装「猎人衣橱（MHGU_Wardrobe_Forge）」，会自动安装为衣橱皮肤；
   未安装猎人衣橱时，会自动以零前置模式替换女性狗龙套（剑士 003）。

【卸载方法】
双击运行「卸载洁尔佩塔Mod.bat」并选择游戏根目录即可一键清理。
"@
[System.IO.File]::WriteAllText((Join-Path $stageDir '使用说明_README.txt'), $readme, $utf8Bom)

Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory($stageDir, $zipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)

$zipInfo = Get-Item -LiteralPath $zipPath
$zipHash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash
Write-Host "[OK] Built release pack: $($zipInfo.FullName) ($([math]::Round($zipInfo.Length / 1MB, 2)) MB)" -ForegroundColor Green
Write-Host "     SHA256: $zipHash"

Remove-Item -LiteralPath $stageDir -Recurse -Force
