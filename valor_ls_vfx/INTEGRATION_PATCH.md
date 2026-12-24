# 勇气太刀 × 洁尔佩塔（GilbertaEndfield）独立特效模块 — 无冲突接入指南

本目录 `D:\Games\mhgu_mod_dev\valor_ls_vfx\` 为**完全独立、零侵入**的即插即用模块，当前未对 `D:\Games\mhgu_mod_dev\gilberta\` 或 `D:\Games\V0.20.0\` 做任何修改。

待另一侧正在进行的 `GilbertaEndfield` Mod 修改完成后，只需按以下 **5 个极简接入点**（约 40 行胶水代码）即可直接合入生效，且严格绑定在洁尔佩塔皮肤开关上。

---

## 一、7 项特效完整覆盖对照

| # | 特效 | 实现文件 | 触发条件（已静态逆向验证） |
|---|---|---|---|
| 1 | **勇气爆发瞬间**（去灰尘青白引力球 + 极坐标等高线环 + 膨胀双边球壳 + 36 条径向光针 + SDR 软光晕） | `valor_ls_vfx.c` + `valor_ls_shaders.c` | `weapon==7 && style==5 && vtable==main+0x174CF64` 且 `uPlayer+0x274A & 0x40` `0 → 1` 边沿（时长 0.52s） |
| 2 | **勇气常驻红裙三角晶格流光**（底端金黄 → 中段暖橘红，100% 跟随 XPBD 裙摆物理） | `valor_ls_shaders.c` (`eval_valor_skirt_lattice`) | 勇气状态激活时平滑渐入，退出时平滑熄灭 |
| 3 | **勇气态斩击月牙刀光 + 短光针**（普通态保持原版刀光） | `valor_ls_vfx.c` + `valor_ls_shaders.c` | 勇气激活 + `group==0x10` 太刀斩击动作 + 刀尖挥砍速度阈值 |
| 4 | **勇气态武器蓝光 → 薄荷青光**（`#5CF2E8` 十字流光刃 + 浮尘） | `valor_ls_vfx.c` + `valor_ls_shaders.c` | 勇气激活 + `uPlayer+0x3330 == 4`（勇气蓝刃等级） |
| 5 | **GP 成功周身青白飘带**（保留原特效，额外 3 条交错旋转丝带渐入渐出） | `valor_ls_vfx.c` + `valor_ls_shaders.c` | 严格判定 `0x6B/82/83/84/97/98/99 → 0x6D` 或 `0x85/94/95/96 → 0x6C`（挥空绝不误触发） |
| 6 | **长按 Y 纳刀继续简化版**（轻盈双青白螺旋带 + 柔和地面等高线漩涡） | `valor_ls_vfx.c` + `valor_ls_shaders.c` | `group==1 && (action==0x115 || action==0x122)` |
| 7 | **攻击命中 / 玩家受击身体青色等高线扫光** | `valor_ls_shaders.c` (`eval_valor_body_contour`) | 受击：`HP(0x13D6)` 下降；攻击命中：练气增加 / 勇气衰减计时器重置至 60s / `0x333C,0x333D` 命中清零（另预留 `valor_ls_notify_attack_hit()` 供可选 Hook 回调） |

---

## 二、5 步无冲突接入清单

### 步骤 1：构建脚本追加 3 个 `.c`（`gilberta\tools\build_gilberta.ps1`）
在 `$cflags` 中加 `-I (Join-Path $root 'valor_ls_vfx\include')`，并把以下 3 个文件编成 `.o` 一并链入 `GilbertaEndfield.dll`：
- `valor_ls_vfx\src\valor_ls_state.c`
- `valor_ls_vfx\src\valor_ls_shaders.c`
- `valor_ls_vfx\src\valor_ls_vfx.c`

### 步骤 2：`GilbertaGpuSceneUbo` 尾部追加 1 个 `vec4` 并声明后端访问接口（`gilberta\include\gilberta_shared.h`）
1. 在 `GilbertaGpuSceneUbo` 末尾追加（保持 16 字节 std140 对齐）：
   ```c
   float valor_vfx[4]; /* x=skirt_lattice, y=body_contour_alpha, z=body_contour_phase, w=valor_active */
   ```
2. 在底部 Backend Functions 区域追加 3 个跨文件访问声明（供 `gilberta_frontend.c` 挂载 ImGui 面板）：
   ```c
   struct ValorLsParams;
   struct ValorLsRuntime;
   struct ValorVfxContext;
   struct ValorLsParams         *gilberta_be_get_valor_params_mut(void);
   struct ValorLsRuntime        *gilberta_be_get_valor_runtime_mut(void);
   const struct ValorVfxContext *gilberta_be_get_valor_vfx(void);
   ```

### 步骤 3：角色片元着色器接入效果 2 & 效果 7（`gilberta\frontend\gilberta_ef2_shaders.c`）
1. 在 `SceneUBO` 末尾追加 `vec4 u_valor_vfx;`；
2. 把 `valor_ls_shaders.c` 中 `k_valor_ef2_character_snippet_glsl` 里的 `valor_tri_hash`、`eval_valor_skirt_lattice`、`eval_valor_body_contour` 三个函数粘贴到 `void main()` 之前；
3. 在 `else { // Mode 4: Cloth }` 末尾（自发光之后）加 1 行：
   ```glsl
   col += eval_valor_skirt_lattice(v_world_pos, v_uv0, albedo, u_camera_pos.w, u_valor_vfx.x);
   ```
4. 在 `col = soft_shoulder_tonemap(col);` 之前加 1 行：
   ```glsl
   col += eval_valor_body_contour(v_world_pos, ndv, u_camera_pos.w, u_valor_vfx.y, u_valor_vfx.z);
   ```

### 步骤 4：后端生命周期与绘制挂载（`gilberta\backend\gilberta_backend.c`）
1. 顶部 `#include "valor_ls_vfx.h"`，新增静态实例与访问器：
   ```c
   static ValorLsParams   g_valor_params;
   static ValorLsRuntime  g_valor_rt;
   static ValorVfxContext g_valor_vfx;

   struct ValorLsParams         *gilberta_be_get_valor_params_mut(void)  { return &g_valor_params; }
   struct ValorLsRuntime        *gilberta_be_get_valor_runtime_mut(void) { return &g_valor_rt; }
   const struct ValorVfxContext *gilberta_be_get_valor_vfx(void)         { return &g_valor_vfx; }
   ```
   并在 `GilbertaPassPipeline` 结构体中增加 `ValorVfxPassPipes valor;` 字段。
2. 提供 3 行回调适配器连接现有 `safe_read_guest`：
   ```c
   static bool valor_guest_read_cb(uint32_t addr, void *dst, size_t size, void *user) {
       (void)user;
       return safe_read_guest(addr, dst, size);
   }
   ```
3. 初始化/销毁：
   - 在 DLL 初始化处调 `valor_ls_params_init_defaults(&g_valor_params); valor_ls_runtime_reset(&g_valor_rt);`；
   - 在 `ensure_gpu_resources()` 末尾填充 `ValorVfxVkTable` 并调 `valor_vfx_init(&g_valor_vfx, g_phys_dev, g_device, &vkt)`；
   - 在 `get_or_create_pass_pipeline()` 中调 `valor_vfx_create_pass_pipelines(&g_valor_vfx, &ci, &gp->valor)`；
   - 在 `destroy_pass()` 中调 `valor_vfx_destroy_pass_pipelines(&g_valor_vfx, &p->valor)`，在模块退出时调 `valor_vfx_destroy(&g_valor_vfx)`。
4. 在 `inject_actor()` 中（注意：当 `g_params.enabled` 关闭时也调用 `valor_ls_runtime_reset(&g_valor_rt)` 防止重新开启后重播旧特效）：
   - `memcpy(g_scene_main_map + offsets[0], main, sizeof(*main));` **之前**，读取并更新状态机：
     ```c
     ValorLsRawState vraw;
     const float *weap_mat = real ? ef_joint(GILB_BONE_WEAPON_R) : skin->bones[GILB_BONE_WEAPON_R];
     bool ok_raw = valor_ls_read_raw_state(valor_guest_read_cb, NULL, &vraw);
     valor_ls_runtime_update(&g_valor_rt, &g_valor_params, ok_raw ? &vraw : NULL, weap_mat, root + 12, elapsed);
     memcpy(main->valor_vfx, g_valor_rt.ef2_shader_vec4, sizeof(main->valor_vfx));
     ```
   - `ef_draw(cmd, gp, slot);` **之后**（恢复原版管线之前），追加 1 次 3D 特效绘制：
     ```c
     if (meta->color_attachments && g_valor_params.master_enabled) {
         ValorVfxFrameInput vin = {
             .cmd          = cmd,
             .pipes        = &gp->valor,
             .view_proj    = src->vp,
             .camera_pos   = main->camera_pos,
             .player_root  = root + 12,
             .player_chest = st->actor_chest,
             .weapon_r_mat = weap_mat,
             .elapsed_sec  = elapsed,
             .exposure     = exposure,
         };
         valor_vfx_draw(&g_valor_vfx, &g_valor_params, &g_valor_rt, &vin);
     }
     ```

### 步骤 5：ImGui 面板挂载（`gilberta\frontend\gilberta_frontend.c`）
顶部 `#include "valor_ls_vfx.h"`，在 `gilberta_fe_render_imgui()` 末尾（`igEnd()` 之前）调用：
```c
valor_vfx_render_imgui(ig,
                       gilberta_be_get_valor_params_mut(),
                       gilberta_be_get_valor_runtime_mut(),
                       gilberta_be_get_valor_vfx());
```
即可在现有洁尔佩塔 ImGui 面板内直接展开 **Valor Longsword VFX** 折叠栏：包含 7 项独立开关、配色/强度/刀长滑块、3 个一键预览按钮（`Test Burst` / `Test GP Ribbon` / `Test Body Contour`）以及实机内存偏移观察器。
