#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifndef VK_USE_64_BIT_PTR_DEFINES
#define VK_USE_64_BIT_PTR_DEFINES 0
#endif
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include "vulkan_core.h"
#include "gilberta_shared.h"
#include "valor_ls_state.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Valor Longsword x Gilberta VFX — Self-Contained Vulkan Renderer
 *
 * Designed to plug cleanly into gilberta_backend.c with ZERO invasive rewrites:
 *   - Uses the host's VkPhysicalDevice, VkDevice, and resolved Vk function ptrs.
 *   - Compiles its own GLSL 460 shader pair via libshaderc_shared.dll.
 *   - Clones the active pass's VkGraphicsPipelineCreateInfo into 2 lightweight
 *     depth-tested, depth-write-off pipelines:
 *       [0] Alpha Blend  (translucent shells, ribbons, crescent core)
 *       [1] Additive Glow (SDR soft halo, needle sparks, contour rings, blade glow)
 *   - Draws right after ef_draw() inside inject_actor(), inheriting viewport,
 *     scissor, MSAA, and depth buffer for true occlusion behind monsters/player.
 * ============================================================================ */

#define VALOR_VFX_MAX_VERTS      4096U
#define VALOR_VFX_MAX_INDICES    12288U
#define VALOR_VFX_RING_SLOTS     64U

/* Interleaved 48-byte VFX vertex */
typedef struct ValorVfxVertex {
    float pos[3];    /* location = 0: World-space position */
    float normal[3]; /* location = 1: World-space normal / view-facing hint */
    float uv[2];     /* location = 2: Procedural UV (u=along ribbon/angle, v=across/radius) */
    float params[4]; /* location = 3: x=effect_id, y=progress/age(0..1), z=alpha/intensity, w=seed */
} ValorVfxVertex;

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(ValorVfxVertex) == 48, "ValorVfxVertex must be 48 bytes");
#endif

/* std140 UBO (set = 0, binding = 0) */
typedef struct ValorVfxSceneUbo {
    float view_proj[16];     /* Column-major clip = view_proj * vec4(world_pos, 1) */
    float camera_pos[4];     /* xyz = camera world pos, w = elapsed_time_sec */
    float cyan_color[4];     /* rgb = Gilberta mint cyan (#5CF2E8), w = global_intensity */
    float core_color[4];     /* rgb = ice white (#E0FFFC), w = exposure */
} ValorVfxSceneUbo;

/* Vulkan function pointer table supplied by host backend */
typedef struct ValorVfxVkTable {
    PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties;
    PFN_vkCreateBuffer                      vkCreateBuffer;
    PFN_vkDestroyBuffer                     vkDestroyBuffer;
    PFN_vkGetBufferMemoryRequirements       vkGetBufferMemoryRequirements;
    PFN_vkAllocateMemory                    vkAllocateMemory;
    PFN_vkFreeMemory                        vkFreeMemory;
    PFN_vkBindBufferMemory                  vkBindBufferMemory;
    PFN_vkMapMemory                         vkMapMemory;
    PFN_vkCreateDescriptorSetLayout         vkCreateDescriptorSetLayout;
    PFN_vkDestroyDescriptorSetLayout        vkDestroyDescriptorSetLayout;
    PFN_vkCreateDescriptorPool              vkCreateDescriptorPool;
    PFN_vkDestroyDescriptorPool             vkDestroyDescriptorPool;
    PFN_vkAllocateDescriptorSets            vkAllocateDescriptorSets;
    PFN_vkUpdateDescriptorSets              vkUpdateDescriptorSets;
    PFN_vkCreatePipelineLayout              vkCreatePipelineLayout;
    PFN_vkDestroyPipelineLayout             vkDestroyPipelineLayout;
    PFN_vkCreateShaderModule                vkCreateShaderModule;
    PFN_vkDestroyShaderModule               vkDestroyShaderModule;
    PFN_vkCreateGraphicsPipelines           vkCreateGraphicsPipelines;
    PFN_vkDestroyPipeline                   vkDestroyPipeline;
    PFN_vkCmdBindPipeline                   vkCmdBindPipeline;
    PFN_vkCmdBindDescriptorSets             vkCmdBindDescriptorSets;
    PFN_vkCmdBindVertexBuffers              vkCmdBindVertexBuffers;
    PFN_vkCmdBindIndexBuffer                vkCmdBindIndexBuffer;
    PFN_vkCmdDrawIndexed                    vkCmdDrawIndexed;
} ValorVfxVkTable;

/* Per-RenderPass pipeline pair (stored inside GilbertaPassPipeline) */
typedef struct ValorVfxPassPipes {
    VkPipeline alpha_pipe;
    VkPipeline add_pipe;
    bool       failed;
    int32_t    last_vk_result;
} ValorVfxPassPipes;

/* Frame draw input supplied by inject_actor() */
typedef struct ValorVfxFrameInput {
    VkCommandBuffer          cmd;
    const ValorVfxPassPipes *pipes;
    const float             *view_proj;      /* 16 floats */
    const float             *camera_pos;     /* 3 floats */
    const float             *player_root;    /* 3 floats (feet/root world pos) */
    const float             *player_chest;   /* 3 floats (chest world pos) */
    const float             *weapon_r_mat;   /* 16 floats (GILB_BONE_WEAPON_R), nullable */
    float                    elapsed_sec;
    float                    exposure;
    const float             *player_forward; /* 3 floats (unit horizontal forward dir), nullable */
    uint64_t                 pending_seq;    /* Host submit sequence (0 = legacy unguarded) */
    uint64_t                 completed_seq;  /* Host GPU completed sequence */
} ValorVfxFrameInput;

/* Persistent Vulkan context for Valor VFX */
typedef struct ValorVfxContext {
    bool                  initialized;
    VkPhysicalDevice      phys_dev;
    VkDevice              device;
    ValorVfxVkTable       vk;

    VkShaderModule        vs_mod;
    VkShaderModule        fs_mod;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout      pipe_layout;
    VkDescriptorPool      desc_pool;
    VkDescriptorSet       desc_set;

    VkBuffer              ubo_buf;
    VkDeviceMemory        ubo_mem;
    uint8_t              *ubo_map;
    uint32_t              ubo_stride;

    VkBuffer              vb_buf;
    VkDeviceMemory        vb_mem;
    ValorVfxVertex       *vb_map;

    VkBuffer              ib_buf;
    VkDeviceMemory        ib_mem;
    uint32_t             *ib_map;

    uint32_t              ring_slot;
    uint64_t              slot_seq[VALOR_VFX_RING_SLOTS];
    uint32_t              last_vert_count;
    uint32_t              last_draw_calls;
} ValorVfxContext;

/* Lifecycle */
bool valor_vfx_init(ValorVfxContext *ctx,
                    VkPhysicalDevice phys_dev,
                    VkDevice device,
                    const ValorVfxVkTable *vk_table);
void valor_vfx_destroy(ValorVfxContext *ctx);

/* Pipeline creation for a host RenderPass (call inside get_or_create_pass_pipeline) */
bool valor_vfx_create_pass_pipelines(ValorVfxContext *ctx,
                                     const VkGraphicsPipelineCreateInfo *base,
                                     ValorVfxPassPipes *out_pipes);
void valor_vfx_destroy_pass_pipelines(ValorVfxContext *ctx, ValorVfxPassPipes *pipes);

/* Pass masks for zero-latency split rendering (Actor in inject_actor, Weapon after snap_weapon) */
#define VALOR_DRAW_PASS_ACTOR   1U
#define VALOR_DRAW_PASS_WEAPON  2U
#define VALOR_DRAW_PASS_ALL     3U

/* Emit & draw selected 3D Valor Longsword effects for the current frame */
void valor_vfx_draw_ex(ValorVfxContext *ctx,
                       const ValorLsParams *params,
                       const ValorLsRuntime *rt,
                       const ValorVfxFrameInput *in,
                       uint32_t pass_mask);

/* Emit & draw all active 3D Valor Longsword effects for the current frame */
void valor_vfx_draw(ValorVfxContext *ctx,
                    const ValorLsParams *params,
                    const ValorLsRuntime *rt,
                    const ValorVfxFrameInput *in);

/* Render ImGui tuning, manual test triggers, and live memory probe section */
void valor_vfx_render_imgui(const GilbertaImGuiApi *ig,
                            ValorLsParams *params,
                            ValorLsRuntime *rt,
                            const ValorVfxContext *ctx);

#ifdef __cplusplus
}
#endif
