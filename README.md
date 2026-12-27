# 洁尔佩塔完整包（MHGU-GilbertaEndfield）

适用于《怪物猎人GU》PC 移植版（MHGURecomp）的洁尔佩塔角色完整 Mod 源码与工程脚本库。

## 仓库内容
- `gilberta/`：终末地高清角色渲染、139 骨物理桥接与语音引擎模块源码（产出 `GilbertaEndfield.dll`）
- `valor_ls_vfx/`：勇气太刀薄荷青自定义 3D 刀光着色器、状态机与 Forge 伴侣插件源码（产出 `gilberta_valor_vfx.nro`）
- `native_mod/gilberta_ctc/`：Blender 模型转换、CTC 物理绑定、贴图打包与女狗龙套 003 导出脚本
- `tools/`：语音 ARC 构建脚本、部署脚本及通用 NRO 链接工具
- `build.ps1`：一键独立编译脚本（同时构建 DLL 与 NRO）
- `build_release_pack.ps1`：一键发布包打包脚本

## 下载与安装（普通玩家）
1. 前往本页面右侧 **Releases（发行版）** 下载 `Gilberta-Endfield-FullPack-v1.0.zip`（如需修改模型可另行下载同页附件 `gilberta.blend`）。
2. 将压缩包完整解压到任意文件夹后，双击运行 `安装洁尔佩塔Mod.bat` 并选择游戏根目录即可（自动识别是否安装猎人衣橱；未安装时自动以零前置模式替换女性狗龙套 003）。

## 主要特性（v1.0）
- 终末地高清角色模型与二次元着色器（含双层虹膜视差、角膜焦散与双侧冷暖边缘光）
- 139 根原生 CTC 物理骨骼与身体碰撞胶囊
- 勇气太刀薄荷青自定义 3D 刀光特效（支持高面数扩展武器指纹识别）
- 26 条中文战斗语音（`waveOut` 实时播放 + 本地玩家原版语音动态静音，切换皮肤自动恢复）

## 独立编译（开发者）
依赖 **Zig 0.14.0** 与 **Node.js**：
```powershell
.\build.ps1 -ZigExe "C:\path\to\zig.exe"
```
编译产物输出至 `build\GilbertaEndfield.dll` 与 `valor_ls_vfx\build\gilberta_valor_vfx.nro`。
