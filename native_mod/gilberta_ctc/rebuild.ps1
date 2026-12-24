param([switch]$Install,[switch]$Wardrobe)
$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
    $w=$PSScriptRoot
    $d=(Get-Item $w).Parent.Parent.FullName
    $a=Join-Path $d 'mt_tools\mhgu-mod-workflow-skill\mhgu-mod-workflow\scripts\arc_workflow.py'
    $b=Join-Path $d 'tools\blender-3.0.1-windows-x64\blender.exe'
    $p=Join-Path $env:USERPROFILE '.cache\codex-runtimes\codex-primary-runtime\dependencies\python\python.exe'
    if(!(Test-Path 'mt\MT_Framework_Tools\__init__.py')){Expand-Archive "$d\mt_tools\MT_Framework_Tools_1.4.31.zip" .\mt}
    & $p textures.py
    if($LASTEXITCODE){throw 'Texture conversion failed'}
    & $b -b --factory-startup --python-exit-code 1 --python gpk_to_blend.py
    if($LASTEXITCODE){throw 'Source conversion failed'}
    # v58 --overwrite applies to the ZIP only. Preserve previous intermediate ARCs.
    $exports=@('helm','body','arm','wst','leg') | ForEach-Object {Join-Path "$w\work" "$_.arc"}
    $previous=Join-Path $w ('backup_work_'+(Get-Date -Format 'yyyyMMdd_HHmmss_fff'))
    foreach($file in $exports){
        if(Test-Path -LiteralPath $file -PathType Leaf){
            if(!(Test-Path -LiteralPath $previous)){New-Item -ItemType Directory -Path $previous | Out-Null}
            Move-Item -LiteralPath $file -Destination $previous
        }
    }
    & $p -X utf8 $a build "$w\gilberta.blend" "$w\work" "$w\Gilberta198.zip" --tools "$d\mt_tools" --blender $b --overwrite -- --gender f --set 198 --grip --physics --ccl --atlas-limit 2048 --fold-plan "$w\folds.json" --physics-regions "$w\regions.json" --fringe hair_base_M_c_01_jnt --translucent-material hair2 --translucent-material vfx --translucent-material hairshadow --translucent-material eyeshadow --normals off --toon-mask off
    if($LASTEXITCODE){throw 'v58 build failed'}
    & $p mod_bounds.py work @exports
    if($LASTEXITCODE){throw 'MOD weight bounds rebuild failed'}
    & $p fit.py
    if($LASTEXITCODE){throw 'CCL fit failed'}
    & $b -b --factory-startup --python-exit-code 1 --python mixed.py
    if($LASTEXITCODE){throw 'Mixed-set export failed'}
    $dest=Join-Path $w 'mixed'
    $slots=@('198\helm.arc','390\body.arc','390\arm.arc','390\wst.arc','223\leg.arc')
    $files=$slots | ForEach-Object {Join-Path $dest $_}
    & $p mod_bounds.py mixed @files
    if($LASTEXITCODE){throw 'Mixed-set MOD weight bounds rebuild failed'}
    foreach($mode in @('stage','installed')){
        if($mode -eq 'installed'){
            if(!$Install){break}
            if($Wardrobe){
                & $p install.py --wardrobe
                if($LASTEXITCODE){throw 'Wardrobe install failed'}
                $dest='D:\Games\V0.20.0\mods\MHGU_Wardrobe_Forge\romfs\nativeNX\skin\mods\Gilberta\romfs\nativeNX\arc\player\com\f'
                $slots=@('198\helm.arc','198\body.arc','198\arm.arc','198\wst.arc','198\leg.arc')
            } else {
                & $p install.py
                if($LASTEXITCODE){throw 'Install failed'}
                $dest='D:\Games\V0.20.0\mods\Gilberta_Native_CTC\romfs\nativeNX\arc\player\com\f'
            }
        }
        $log="$mode-check.log"
        $files=$slots | ForEach-Object {Join-Path $dest $_}
        & $p mod_bounds.py check @files
        if($LASTEXITCODE){throw 'MOD layout validation failed'}
        & $p -X utf8 $a check @files --tools "$d\mt_tools" --shared-rig --physics-on $files[0] --require-ccl --show-ccl --show-chains --show-material-bindings --min-capsules 11 | Tee-Object -FilePath $log; "check exit=$LASTEXITCODE"
        if($LASTEXITCODE){throw 'ARC validation failed'}
        & $p -X utf8 $a check $files[0] --tools "$d\mt_tools" --physics-on $files[0] --require-ccl --show-ccl --show-chains --bone-map mixed\physics_map.json | Set-Content "$mode-chains.log" -Encoding utf8
        if($LASTEXITCODE){throw 'Chain validation failed'}
        & $p verify_atlas.py $files[0]
        if($LASTEXITCODE){throw 'TEX validation failed'}
    }
} finally {
    Pop-Location
}
