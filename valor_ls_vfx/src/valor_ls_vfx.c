#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <math.h>
#include <string.h>
#include "valor_ls_vfx.h"
#include "valor_ls_shaders.h"

_Static_assert(sizeof(ValorVfxSceneUbo) == 112, "ValorSceneUBO std140 layout");

/* Acquire one DLL reference for both compilations. No shared compiler or
 * device dispatch state survives the call. */
static bool compile_shaders(ValorVfxContext *ctx) {
    HMODULE dll = LoadLibraryA("libshaderc_shared.dll");
    if (!dll) return false;
#define SHADERC(name, result, args) \
    result (*name) args = (void *)GetProcAddress(dll, "shaderc_" #name)
    SHADERC(compiler_initialize, void *, (void));
    SHADERC(compiler_release, void, (void *));
    SHADERC(compile_into_spv, void *, (void *, const char *, size_t, int,
                                       const char *, const char *, void *));
    SHADERC(result_get_compilation_status, int, (void *));
    SHADERC(result_get_length, size_t, (void *));
    SHADERC(result_get_bytes, const char *, (void *));
    SHADERC(result_get_error_message, const char *, (void *));
    SHADERC(result_release, void, (void *));
#undef SHADERC
    bool ok = false;
    if (!compiler_initialize || !compiler_release || !compile_into_spv ||
        !result_get_compilation_status || !result_get_length ||
        !result_get_bytes || !result_release) goto done;

    void *compiler = compiler_initialize();
    if (!compiler) goto done;
    for (int kind = 0; kind < 2; ++kind) {
        const char *src = kind ? valor_ls_get_vfx_frag_glsl() : valor_ls_get_vfx_vert_glsl();
        const char *name = kind ? "valor_ls.frag" : "valor_ls.vert";
        void *res = src ? compile_into_spv(compiler, src, strlen(src), kind, name, "main", NULL) : NULL;
        if (!res) break;
        VkShaderModule mod = VK_NULL_HANDLE;
        if (result_get_compilation_status(res) == 0) {
            VkShaderModuleCreateInfo ci = {
                .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                .codeSize = result_get_length(res),
                .pCode = (const uint32_t *)result_get_bytes(res)
            };
            if (!ci.pCode || !ci.codeSize || (ci.codeSize & 3u) ||
                ctx->vk.vkCreateShaderModule(ctx->device, &ci, NULL, &mod) != VK_SUCCESS)
                mod = VK_NULL_HANDLE;
        } else if (result_get_error_message) {
            const char *error = result_get_error_message(res);
            if (error) OutputDebugStringA(error);
        }
        result_release(res);
        if (!mod) break;
        if (kind == 0) ctx->vs_mod = mod;
        else ctx->fs_mod = mod;
    }
    compiler_release(compiler);
    ok = ctx->vs_mod && ctx->fs_mod;
done:
    FreeLibrary(dll);
    return ok;
}

static bool complete_dispatch(const ValorVfxVkTable *vk) {
    return vk && vk->vkGetPhysicalDeviceMemoryProperties &&
        vk->vkCreateBuffer && vk->vkDestroyBuffer && vk->vkGetBufferMemoryRequirements &&
        vk->vkAllocateMemory && vk->vkFreeMemory && vk->vkBindBufferMemory && vk->vkMapMemory &&
        vk->vkCreateDescriptorSetLayout && vk->vkDestroyDescriptorSetLayout &&
        vk->vkCreateDescriptorPool && vk->vkDestroyDescriptorPool &&
        vk->vkAllocateDescriptorSets && vk->vkUpdateDescriptorSets &&
        vk->vkCreatePipelineLayout && vk->vkDestroyPipelineLayout &&
        vk->vkCreateShaderModule && vk->vkDestroyShaderModule &&
        vk->vkCreateGraphicsPipelines && vk->vkDestroyPipeline &&
        vk->vkCmdBindPipeline && vk->vkCmdBindDescriptorSets &&
        vk->vkCmdBindVertexBuffers && vk->vkCmdBindIndexBuffer && vk->vkCmdDrawIndexed;
}

static void release_buffer(ValorVfxContext *ctx, VkBuffer buf, VkDeviceMemory mem) {
    if (buf) ctx->vk.vkDestroyBuffer(ctx->device, buf, NULL);
    /* vkFreeMemory implicitly unmaps persistent mappings. */
    if (mem) ctx->vk.vkFreeMemory(ctx->device, mem, NULL);
}

static void *map_ring(ValorVfxContext *ctx, const VkPhysicalDeviceMemoryProperties *props,
                      VkDeviceSize slot_size, VkBufferUsageFlags usage,
                      VkBuffer *buf, VkDeviceMemory *mem) {
    const ValorVfxVkTable *vk = &ctx->vk;
    VkBufferCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = slot_size * VALOR_VFX_RING_SLOTS, .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE
    };
    VkBuffer buffer;
    if (vk->vkCreateBuffer(ctx->device, &ci, NULL, &buffer) != VK_SUCCESS) return NULL;
    *buf = buffer;

    VkMemoryRequirements req;
    vk->vkGetBufferMemoryRequirements(ctx->device, buffer, &req);
    const VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t i;
    for (i = 0; i < props->memoryTypeCount; ++i) {
        if ((req.memoryTypeBits & (1u << i)) &&
            (props->memoryTypes[i].propertyFlags & flags) == flags) break;
    }
    if (i == props->memoryTypeCount) return NULL;
    VkMemoryAllocateInfo ai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size, .memoryTypeIndex = i
    };
    VkDeviceMemory memory;
    if (vk->vkAllocateMemory(ctx->device, &ai, NULL, &memory) != VK_SUCCESS) return NULL;
    *mem = memory;
    void *map = NULL;
    if (vk->vkBindBufferMemory(ctx->device, buffer, memory, 0) != VK_SUCCESS ||
        vk->vkMapMemory(ctx->device, memory, 0, ci.size, 0, &map) != VK_SUCCESS) return NULL;
    return map;
}

void valor_vfx_destroy(ValorVfxContext *ctx) {
    if (!ctx) return;
    /* The host retires pass pipelines and outstanding GPU work first. */
    if (ctx->desc_pool) ctx->vk.vkDestroyDescriptorPool(ctx->device, ctx->desc_pool, NULL);
    release_buffer(ctx, ctx->ib_buf, ctx->ib_mem);
    release_buffer(ctx, ctx->vb_buf, ctx->vb_mem);
    release_buffer(ctx, ctx->ubo_buf, ctx->ubo_mem);
    if (ctx->pipe_layout) ctx->vk.vkDestroyPipelineLayout(ctx->device, ctx->pipe_layout, NULL);
    if (ctx->dsl) ctx->vk.vkDestroyDescriptorSetLayout(ctx->device, ctx->dsl, NULL);
    if (ctx->fs_mod) ctx->vk.vkDestroyShaderModule(ctx->device, ctx->fs_mod, NULL);
    if (ctx->vs_mod) ctx->vk.vkDestroyShaderModule(ctx->device, ctx->vs_mod, NULL);
    *ctx = (ValorVfxContext){0};
}

bool valor_vfx_init(ValorVfxContext *ctx, VkPhysicalDevice phys_dev, VkDevice device,
                    const ValorVfxVkTable *vk_table) {
    if (!ctx || !phys_dev || !device || !complete_dispatch(vk_table)) return false;
    if (ctx->initialized) return ctx->device == device && ctx->phys_dev == phys_dev;
    *ctx = (ValorVfxContext){.phys_dev = phys_dev, .device = device, .vk = *vk_table};
    const ValorVfxVkTable *vk = &ctx->vk;
    if (!compile_shaders(ctx)) goto fail;

    const VkDescriptorType type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    VkDescriptorSetLayoutBinding binding = {
        .binding = 0, .descriptorType = type, .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT
    };
    VkDescriptorSetLayoutCreateInfo dsl = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1, .pBindings = &binding
    };
    VkDescriptorSetLayout set_layout;
    if (vk->vkCreateDescriptorSetLayout(device, &dsl, NULL, &set_layout) != VK_SUCCESS) goto fail;
    ctx->dsl = set_layout;
    VkPipelineLayoutCreateInfo layout = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &ctx->dsl
    };
    VkPipelineLayout pipe_layout;
    if (vk->vkCreatePipelineLayout(device, &layout, NULL, &pipe_layout) != VK_SUCCESS) goto fail;
    ctx->pipe_layout = pipe_layout;
    VkDescriptorPoolSize pool_size = {type, 1};
    VkDescriptorPoolCreateInfo pool = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &pool_size
    };
    VkDescriptorPool desc_pool;
    if (vk->vkCreateDescriptorPool(device, &pool, NULL, &desc_pool) != VK_SUCCESS) goto fail;
    ctx->desc_pool = desc_pool;
    VkDescriptorSetAllocateInfo alloc = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = desc_pool,
        .descriptorSetCount = 1, .pSetLayouts = &ctx->dsl
    };
    if (vk->vkAllocateDescriptorSets(device, &alloc, &ctx->desc_set) != VK_SUCCESS) goto fail;

    VkPhysicalDeviceMemoryProperties props;
    vk->vkGetPhysicalDeviceMemoryProperties(phys_dev, &props);
    /* Vulkan guarantees minUniformBufferOffsetAlignment <= 256 and power of two. */
    ctx->ubo_stride = 256;
    ctx->ubo_map = map_ring(ctx, &props, ctx->ubo_stride, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                            &ctx->ubo_buf, &ctx->ubo_mem);
    if (!ctx->ubo_map) goto fail;
    ctx->vb_map = map_ring(ctx, &props, VALOR_VFX_MAX_VERTS * sizeof(ValorVfxVertex),
                           VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &ctx->vb_buf, &ctx->vb_mem);
    if (!ctx->vb_map) goto fail;
    ctx->ib_map = map_ring(ctx, &props, VALOR_VFX_MAX_INDICES * sizeof(uint32_t),
                           VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &ctx->ib_buf, &ctx->ib_mem);
    if (!ctx->ib_map) goto fail;
    VkDescriptorBufferInfo info = {ctx->ubo_buf, 0, sizeof(ValorVfxSceneUbo)};
    VkWriteDescriptorSet write = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ctx->desc_set,
        .dstBinding = 0, .descriptorCount = 1, .descriptorType = type, .pBufferInfo = &info
    };
    vk->vkUpdateDescriptorSets(device, 1, &write, 0, NULL);
    ctx->initialized = true;
    return true;
fail:
    valor_vfx_destroy(ctx);
    return false;
}

void valor_vfx_destroy_pass_pipelines(ValorVfxContext *ctx, ValorVfxPassPipes *pipes) {
    if (!ctx || !pipes) return;
    if (pipes->alpha_pipe) ctx->vk.vkDestroyPipeline(ctx->device, pipes->alpha_pipe, NULL);
    if (pipes->add_pipe) ctx->vk.vkDestroyPipeline(ctx->device, pipes->add_pipe, NULL);
    *pipes = (ValorVfxPassPipes){0};
}

bool valor_vfx_create_pass_pipelines(ValorVfxContext *ctx,
                                     const VkGraphicsPipelineCreateInfo *base,
                                     ValorVfxPassPipes *out_pipes) {
    if (!out_pipes) return false;
    *out_pipes = (ValorVfxPassPipes){.failed = true};
    if (!ctx || !ctx->initialized || !base || !base->pRasterizationState ||
        !base->pDepthStencilState || !base->pColorBlendState ||
        !base->pColorBlendState->attachmentCount ||
        base->pColorBlendState->attachmentCount > 8) return false;

    VkGraphicsPipelineCreateInfo ci = *base;
    VkPipelineShaderStageCreateInfo stages[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = ctx->vs_mod, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = ctx->fs_mod, .pName = "main"}
    };
    ci.pStages = stages;
    ci.stageCount = 2;
    ci.layout = ctx->pipe_layout;
    VkVertexInputBindingDescription binding = {0, sizeof(ValorVfxVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(ValorVfxVertex, pos)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(ValorVfxVertex, normal)},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ValorVfxVertex, uv)},
        {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(ValorVfxVertex, params)}
    };
    VkPipelineVertexInputStateCreateInfo vi = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &binding,
        .vertexAttributeDescriptionCount = 4, .pVertexAttributeDescriptions = attrs
    };
    VkPipelineInputAssemblyStateCreateInfo ia = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
    };
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    VkPipelineRasterizationStateCreateInfo rs = *base->pRasterizationState;
    rs.cullMode = VK_CULL_MODE_NONE;
    ci.pRasterizationState = &rs;
    VkPipelineDepthStencilStateCreateInfo ds = *base->pDepthStencilState;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_FALSE;
    ci.pDepthStencilState = &ds;
    VkPipelineColorBlendStateCreateInfo cb = *base->pColorBlendState;
    if (cb.attachmentCount == 0U || cb.attachmentCount > 8U) {
        out_pipes->failed = true;
        return false;
    }
    VkPipelineColorBlendAttachmentState att[8];
    cb.logicOpEnable = VK_FALSE;
    cb.pAttachments = att;
    ci.pColorBlendState = &cb;
    for (int add = 0; add < 2; ++add) {
        for (uint32_t j = 0; j < cb.attachmentCount; ++j) {
            att[j] = (VkPipelineColorBlendAttachmentState){
                .blendEnable = VK_TRUE, .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
                .dstColorBlendFactor = add ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                .colorBlendOp = VK_BLEND_OP_ADD,
                .srcAlphaBlendFactor = add ? VK_BLEND_FACTOR_ZERO : VK_BLEND_FACTOR_ONE,
                .dstAlphaBlendFactor = add ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                .alphaBlendOp = VK_BLEND_OP_ADD, .colorWriteMask = 0xf
            };
        }
        VkPipeline *pipe = add ? &out_pipes->add_pipe : &out_pipes->alpha_pipe;
        VkResult vr = ctx->vk.vkCreateGraphicsPipelines(ctx->device, 0, 1, &ci, NULL, pipe);
        if (vr != VK_SUCCESS) {
            valor_vfx_destroy_pass_pipelines(ctx, out_pipes);
            out_pipes->failed = true;
            out_pipes->last_vk_result = (int32_t)vr;
            return false;
        }
    }
    out_pipes->failed = false;
    out_pipes->last_vk_result = 0;
    return true;
}

/* Single render thread, one CPU mesh per draw. Never read or scatter-write
 * the write-combined Vulkan mappings. All indices are local to the ring slot. */
static ValorVfxVertex s_stage_vb[VALOR_VFX_MAX_VERTS];
static uint32_t s_stage_ib[VALOR_VFX_MAX_INDICES];

#define TAU_F 6.28318530718f
enum { CIRCLE = 40, RING_ROWS = 4, GP_SPANS = 28 };
typedef struct { float x, y, z; } Vec3;
typedef struct { float id, progress, alpha, seed; } Effect;
typedef struct { uint32_t nv, ni; Vec3 camera; } Mesh;
static const Vec3 up = {0,1,0};

static Vec3 vec(const float *p) { return (Vec3){p[0], p[1], p[2]}; }
static Vec3 plus(Vec3 a, Vec3 b) { return (Vec3){a.x+b.x, a.y+b.y, a.z+b.z}; }
static Vec3 minus(Vec3 a, Vec3 b) { return (Vec3){a.x-b.x, a.y-b.y, a.z-b.z}; }
static Vec3 mul(Vec3 a, float k) { return (Vec3){a.x*k, a.y*k, a.z*k}; }
static Vec3 offset(Vec3 p, Vec3 v, float k) { return plus(p, mul(v, k)); }
static Vec3 cross(Vec3 a, Vec3 b) {
    return (Vec3){a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
static Vec3 unit(Vec3 v, Vec3 fallback) {
    float d = v.x*v.x + v.y*v.y + v.z*v.z;
    return d > 1e-10f ? mul(v, 1.0f / sqrtf(d)) : fallback;
}
static Vec3 perpendicular(Vec3 n) {
    Vec3 axis = fabsf(n.y) < 0.98f ? (Vec3){0,1,0} : (Vec3){1,0,0};
    return unit(cross(axis, n), (Vec3){1,0,0});
}
static float saturate(float x) { return fminf(1.0f, fmaxf(0.0f, x)); }
static float smooth(float lo, float hi, float x) {
    float t = saturate((x-lo) / (hi-lo));
    return t*t*(3.0f-2.0f*t);
}

static ValorVfxVertex vertex(Vec3 p, Vec3 n, float u, float v, Effect fx) {
    return (ValorVfxVertex){{p.x,p.y,p.z}, {n.x,n.y,n.z}, {u,v},
                            {fx.id,fx.progress,fx.alpha,fx.seed}};
}

/* Reserve a complete patch before writing either stream. Adjacent rows
 * share vertices, so a ribbon with n spans is just a grid(n, 1). */
static ValorVfxVertex *grid(Mesh *m, uint32_t spans, uint32_t across) {
    uint32_t stride = across + 1;
    uint32_t nv = (spans + 1) * stride, ni = spans * across * 6;
    if (nv > VALOR_VFX_MAX_VERTS - m->nv || ni > VALOR_VFX_MAX_INDICES - m->ni)
        return NULL;
    ValorVfxVertex *start = s_stage_vb + m->nv;
    uint32_t *dst = s_stage_ib + m->ni;
    for (uint32_t i = 0; i < spans; ++i) {
        for (uint32_t j = 0; j < across; ++j) {
            uint32_t a = m->nv + i * stride + j, b = a + stride;
            *dst++ = a; *dst++ = b; *dst++ = a+1;
            *dst++ = a+1; *dst++ = b; *dst++ = b+1;
        }
    }
    m->nv += nv;
    m->ni += ni;
    return start;
}

static void strip_pair(ValorVfxVertex *dst, Vec3 a, Vec3 b, Vec3 normal, float u, Effect fx) {
    dst[0] = vertex(a, normal, u, 0, fx);
    dst[1] = vertex(b, normal, u, 1, fx);
}

static void quad(Mesh *m, Vec3 center, Vec3 half_u, Vec3 half_v, Vec3 n, Effect fx) {
    ValorVfxVertex *v = grid(m, 1, 1);
    if (!v) return;
    Vec3 a = minus(center, half_u), b = plus(center, half_u);
    strip_pair(v, minus(a, half_v), plus(a, half_v), n, 0, fx);
    strip_pair(v+2, minus(b, half_v), plus(b, half_v), n, 1, fx);
}

static Vec3 radial(float a) { return (Vec3){cosf(a),0,sinf(a)}; }
static float length2(Vec3 v) { return v.x*v.x + v.y*v.y + v.z*v.z; }
static float envelope(float t, float rise, float fall) {
    return smooth(0,rise,t) * (1-smooth(fall,1,t));
}

/* Reuse the same closed circle for the field, glass and three wind rings. */
static Vec3 circle_point(int i) {
    static Vec3 points[CIRCLE+1];
    if (points[0].x == 0) {
        for (int j = 0; j < CIRCLE; ++j) points[j] = radial(TAU_F*j/CIRCLE);
        points[CIRCLE] = points[0];
    }
    return points[i];
}

static void billboard(Mesh *m, Vec3 center, float radius, Effect fx) {
    Vec3 view = unit(minus(m->camera,center),(Vec3){0,0,1});
    Vec3 right = perpendicular(view);
    quad(m,center,mul(right,radius),mul(cross(view,right),radius),view,fx);
}

static void horizontal(Mesh *m, Vec3 p, float radius, Effect fx) {
    quad(m,p,(Vec3){radius,0,0},(Vec3){0,0,-radius},up,fx);
}

/* Match the CPU backing exactly, including UVs and per-sample trail age. */
static ValorVfxVertex *highlight(Mesh *m, const ValorVfxVertex *back, int spans,
                                 int rows, ValorEffectId id, float seed) {
    ValorVfxVertex *v = grid(m,spans,rows);
    if (!v) return NULL;
    for (int i = 0; i < (spans+1)*(rows+1); ++i) {
        v[i] = back[i];
        v[i].params[0] = (float)id;
        v[i].params[3] = seed;
    }
    return v;
}

static float ring_radius(float t) { return 105+100*t; }

/* A physical inner cut keeps even the first dotted rays outside the flared
 * glass lip. The extra 2 cm covers chord sag at 40 segments. */
static void radial_field(Mesh *m, Vec3 feet, float scale, float t, float ring_t) {
    ValorVfxVertex *v = grid(m,CIRCLE,1);
    if (!v) return;
    Vec3 center = offset(feet,up,3);
    float outer = (235+175*t)*scale;
    float inner = (ring_radius(ring_t)+16+2)*scale;
    Effect fx = {VALOR_EFX_L2_RADIAL_FIELD,t,envelope(t,0.07f,0.71f),0};
    for (int i = 0; i <= CIRCLE; ++i) {
        Vec3 n = circle_point(i);
        float k = 0.5f*inner/outer;
        *v++ = vertex(offset(center,n,inner),up,0.5f+n.x*k,0.5f-n.z*k,fx);
        *v++ = vertex(offset(center,n,outer),up,0.5f+n.x*0.5f,0.5f-n.z*0.5f,fx);
    }
}

static ValorVfxVertex *ring_glass(Mesh *m, Vec3 feet, float scale, float t) {
    ValorVfxVertex *v = grid(m,CIRCLE,RING_ROWS);
    if (!v) return NULL;
    float height = 85+20*(4*t*(1-t));
    Effect fx = {VALOR_EFX_L3_RING_GLASS,t,envelope(t,0.08f,0.72f),0};
    for (int i = 0; i <= CIRCLE; ++i) {
        Vec3 n = circle_point(i);
        for (int j = 0; j <= RING_ROWS; ++j) {
            float h = (float)j/RING_ROWS;
            Vec3 p = offset(feet,n,scale*(ring_radius(t)+16*h*h));
            p.y += 4+height*h*scale;
            /* The glass shader normalizes the analytic normal for Fresnel. */
            Vec3 normal = {n.x,-32*h/height,n.z};
            v[i*(RING_ROWS+1)+j] = vertex(p,normal,(float)i/CIRCLE,h,fx);
        }
    }
    return v;
}

static void crown(Mesh *m, Vec3 feet, float scale, float t) {
    /* Halved vertical ice-spire height per approved v3.5 spec */
    float alpha = envelope(t,0.12f,0.50f);
    for (int i = 0; i < 15; ++i) {
        bool shard = i >= 12;
        float seed = (float)((i*7)%12)/11;
        Vec3 n = radial(TAU_F*(shard ? (i-12)/3.0f : i/12.0f)+0.13f);
        float r = shard ? 20 : 135+40*t;
        float h = shard ? 80+13*(i-12) : 78+40*seed;
        float tilt = (18+12*((i*5)%12)/11.0f)*TAU_F/360;
        Vec3 axis = {0,h*scale,0};
        if (!shard) axis = offset(axis,n,axis.y*tanf(tilt));
        Vec3 base = offset(offset(feet,up,4),n,r*scale);
        Vec3 center = offset(base,axis,0.5f);
        Vec3 side = unit(cross(minus(m->camera,center),axis),cross(up,n));
        float width = shard ? 10 : 20+8*seed;
        quad(m,center,mul(axis,0.5f),mul(side,width*0.5f*scale),n,
             (Effect){VALOR_EFX_L4_CROWN_SPIKE,t,alpha,seed});
    }
}

/* L7 follows four specific clouds even when L6 is hidden in the inspector. */
static Vec3 dust_center(Vec3 feet, float scale, float t, int i) {
    float phase = i < 6 ? i/6.0f : (i-6+0.5f)/8;
    float radius = i < 6 ? 125+40*t : 185+60*t;
    float seed = (float)((i*9)%14)/13;
    Vec3 p = offset(feet,radial(TAU_F*phase+0.12f*t),radius*scale);
    p.y += (20+12*seed+(23+14*seed)*t)*scale;
    return p;
}

static void dust(Mesh *m, Vec3 feet, float scale, float t) {
    typedef struct { Vec3 p; float distance2, size, seed; } Puff;
    Puff sorted[14];
    for (int i = 0; i < 14; ++i) {
        float seed = (float)((i*9)%14)/13;
        Vec3 p = dust_center(feet,scale,t,i);
        Puff puff = {p,length2(minus(m->camera,p)),(55+25*seed+12*t)*scale,seed};
        /* Stable descending insertion sort, at most 91 comparisons. */
        int j = i;
        while (j && sorted[j-1].distance2 < puff.distance2) {
            sorted[j] = sorted[j-1];
            --j;
        }
        sorted[j] = puff;
    }
    float alpha = envelope(t,0.18f,0.56f);
    for (int i = 0; i < 14; ++i) {
        Puff p = sorted[i];
        billboard(m,p.p,p.size*0.5f,(Effect){VALOR_EFX_L6_DUST_CLOUD,t,alpha,p.seed});
    }
}

static void orbs(Mesh *m, Vec3 feet, float scale, float t, float dust_t) {
    static const int clouds[] = {0,8,3,12};
    float alpha = envelope(t,0.12f,0.68f);
    for (int i = 0; i < 4; ++i) {
        float breath = sinf(15*t+i*2.1f);
        Vec3 p = dust_center(feet,scale,dust_t,clouds[i]);
        p.y += 4*breath*scale;
        billboard(m,p,(33+5*breath)*0.5f*scale,
                  (Effect){VALOR_EFX_L7_ORB_EMBER,t,alpha*(0.85f+0.15f*breath),0.2f});
    }
    for (int i = 0; i < 16; ++i) {
        float seed = (float)((i*7)%16)/15;
        Vec3 p = offset(feet,radial(i*2.39996323f+0.25f*t),(90+114*seed+22*t)*scale);
        p.y += (18+(94+105*seed)*t)*scale;
        billboard(m,p,(4+3*seed)*scale,(Effect){VALOR_EFX_L7_ORB_EMBER,t,alpha,0.8f});
    }
}

static void needle(Mesh *m, Vec3 p, Vec3 velocity, float length, float width,
                   float age, float alpha, float seed) {
    Vec3 view = unit(minus(m->camera, p), (Vec3){0,0,1});
    Vec3 side = unit(cross(view, velocity), perpendicular(view));
    Vec3 along = cross(side, view);
    quad(m, p, mul(along, length*0.5f), mul(side, width*0.5f),view,
         (Effect){VALOR_EFX_NEEDLE_SPARK, age, alpha, seed});
}

/* At 2x subdivision the only non-knot sample is Catmull-Rom at t=1/2.
 * Use differences to preserve precision at large world coordinates. */
static Vec3 catmull_mid(Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
    Vec3 mid = offset(b,minus(c,b),0.5f);
    return offset(mid,plus(minus(b,a),minus(c,d)),1.0f/16);
}

static Vec3 lerp3(Vec3 a, Vec3 b, float t) {
    return (Vec3){a.x + (b.x - a.x)*t, a.y + (b.y - a.y)*t, a.z + (b.z - a.z)*t};
}

static ValorVfxVertex *slash_back(Mesh *m, const ValorSlashSample *trail, int count, float gain) {
    /* Narrow near-tip band (~26% width near tip, tapered to point at tail) x full vanilla arc length */
    int spans = 2*(count-1);
    ValorVfxVertex *v = grid(m,spans,1);
    if (!v) return NULL;
    for (int j = 0; j <= spans; ++j) {
        int i = j/2;
        const ValorSlashSample *b = trail+i;
        Vec3 hilt = vec(b->hilt), tip = vec(b->tip);
        float age = b->age;
        float mask = (b->flags & VALOR_SLASH_FLAG_VALOR) ? 1.0f : 0.0f;
        if (j&1) {
            const ValorSlashSample *a = i ? b-1 : b, *c = b+1, *d = i+2 < count ? c+1 : c;
            hilt = catmull_mid(vec(a->hilt),hilt,vec(c->hilt),vec(d->hilt));
            tip = catmull_mid(vec(a->tip),tip,vec(c->tip),vec(d->tip));
            age = (age+c->age)*0.5f;
            float mc = (c->flags & VALOR_SLASH_FLAG_VALOR) ? 1.0f : 0.0f;
            mask = (mask + mc) * 0.5f;
        }
        float u = (float)j / spans; /* 0 = feathered tail .. 1 = leading blade tip */
        age = saturate(age / 0.42f);
        float width_frac = (0.26f + 0.04f * sinf(u * 3.14159265f)) * smooth(0.0f, 0.28f, u);
        Vec3 inner = lerp3(tip, hilt, width_frac);
        Effect fx = {VALOR_EFX_SLASH_ARC, age, gain*mask*(1.0f - smooth(0.32f, 1.0f, age)), 0};
        strip_pair(v+2*j, inner, tip, unit(minus(tip, hilt), up), u, fx);
    }
    return v;
}

/* Effect 8: Ultra-narrow (~0.64x of Valor slash width) non-crossing pinch-and-fan S-wave
 * beaded cyan contour slash for Hold-Y attacks & follow-up chains (solo non-Valor / stacked Valor). */
static void y_contour_slash(Mesh *m, const ValorSlashSample *trail, int count,
                            float gain, bool alpha_pass, bool stacked) {
    int spans = 2*(count-1);
    ValorVfxVertex *v = grid(m, spans, 1);
    if (!v) return;
    float seed = alpha_pass ? (stacked ? 0.25f : 0.10f) : (stacked ? 0.85f : 0.65f);
    for (int j = 0; j <= spans; ++j) {
        int i = j/2;
        const ValorSlashSample *b = trail + i;
        Vec3 hilt = vec(b->hilt), tip = vec(b->tip);
        float age = b->age;
        float mask = (b->flags & VALOR_SLASH_FLAG_Y_CONTOUR) ? 1.0f : 0.0f;
        if (j&1) {
            const ValorSlashSample *a = i ? b-1 : b, *c = b+1, *d = i+2 < count ? c+1 : c;
            hilt = catmull_mid(vec(a->hilt), hilt, vec(c->hilt), vec(d->hilt));
            tip = catmull_mid(vec(a->tip), tip, vec(c->tip), vec(d->tip));
            age = (age + c->age) * 0.5f;
            float mc = (c->flags & VALOR_SLASH_FLAG_Y_CONTOUR) ? 1.0f : 0.0f;
            mask = (mask + mc) * 0.5f;
        }
        float u = (float)j / spans; /* 0 = feathered tail .. 1 = leading blade tip */
        age = saturate(age / 0.42f);
        /* Clearly narrower/shorter radial width than #3 Valor slash (~16.5% vs ~26%!) */
        float width_frac = (0.165f + 0.024f * sinf(u * 3.14159265f)) * smooth(0.0f, 0.18f, u);
        Vec3 axis = unit(minus(tip, hilt), up);
        Vec3 outer = offset(tip, axis, 3.0f);
        Vec3 inner = lerp3(tip, hilt, width_frac);
        Effect fx = {VALOR_EFX_Y_CONTOUR_SLASH, age, gain*mask*(1.0f - smooth(0.32f, 1.0f, age)), seed};
        /* v_uv.y = 0 at outer tip, 1 at inner narrow edge (matches shader monotonic pinch/fan field) */
        strip_pair(v + 2*j, outer, inner, axis, u, fx);
    }
}

static void slash_edge(Mesh *m, const ValorVfxVertex *back, int spans) {
    highlight(m,back,spans,1,VALOR_EFX_SLASH_ARC,1);
    /* Sleek detached outer airflow filament just outside blade tip */
    ValorVfxVertex *v = grid(m,spans,1);
    if (!v) return;
    for (int j = 0; j <= spans; ++j) {
        const ValorVfxVertex *outer = back+2*j+1;
        Vec3 tip = vec(outer->pos), axis = vec(outer->normal);
        Effect fx = {VALOR_EFX_SLASH_ARC, outer->params[1], 0.50f*outer->params[2], 1};
        strip_pair(v+2*j, offset(tip, axis, 3.0f), offset(tip, axis, 12.0f), axis, outer->uv[0], fx);
    }
}

static void slash_sparks(Mesh *m, const ValorSlashSample *latest, float pulse, float intensity) {
    Vec3 tip = vec(latest->tip);
    Vec3 tangent = unit(minus(tip,vec((latest-1)->tip)), (Vec3){1,0,0});
    Vec3 side = perpendicular(tangent), upv = cross(tangent,side);
    float age = 1-saturate(pulse);
    for (int i = 0; i < 10; ++i) {
        float seed = (float)((i*7)%13)/13;
        float a = i*2.39996323f;
        Vec3 spread = plus(mul(side,cosf(a)), mul(upv,sinf(a)));
        Vec3 dir = unit(offset(tangent,spread,0.15f+0.68f*seed), tangent);
        Vec3 p = offset(tip,dir,5+seed*22+age*(28+seed*40));
        needle(m,p,dir,13+seed*20,2.4f+seed*1.4f,age,pulse*intensity,seed);
    }
}

/* Effect 4: Sleek 3-Strand Blade-Hugging Braided Light Flow (ZERO floating green bar, ZERO dots!) */
static void blade_aura(Mesh *m, const ValorLsRuntime *rt, float time_sec, float alpha) {
    unsigned n = rt->weapon_curve_count;
    if (!rt->weapon_live_valid || n < 2 || n > VALOR_BLADE_CURVE_MAX) return;
    Vec3 pts[VALOR_BLADE_CURVE_MAX], dirs[VALOR_BLADE_CURVE_MAX];
    float arc[VALOR_BLADE_CURVE_MAX] = {0};
    for (unsigned i = 0; i < n; ++i) pts[i] = vec(rt->weapon_curve[i]);
    for (unsigned i = 1; i < n; ++i) {
        Vec3 d = minus(pts[i], pts[i-1]);
        float len = sqrtf(length2(d));
        dirs[i-1] = len > 1e-5f ? mul(d, 1.0f / len) : vec(rt->weapon_axis);
        arc[i] = arc[i-1] + len;
    }
    float total_len = arc[n-1];
    if (total_len < 15.0f) return;

    /* Parallel-transport frames along the skinned curved blade */
    Vec3 fx_f[VALOR_BLADE_CURVE_MAX], fy_f[VALOR_BLADE_CURVE_MAX], ft_f[VALOR_BLADE_CURVE_MAX];
    Vec3 bx = perpendicular(dirs[0]);
    for (unsigned i = 0; i < n; ++i) {
        Vec3 ax = (i == 0) ? dirs[0] : (i == n-1 ? dirs[i-1] : unit(plus(dirs[i-1], dirs[i]), dirs[i]));
        Vec3 by = unit(cross(ax, bx), perpendicular(ax));
        bx = cross(by, ax);
        ft_f[i] = ax; fx_f[i] = bx; fy_f[i] = by;
    }

    static const struct { float turns, rad, hw, phase, dir, seed; } strands[3] = {
        { 1.55f, 11.0f, 4.6f, 0.00f,  1.00f, 0.12f }, /* Core crisp pure-white flowing vein (clears blade mesh!) */
        { 1.85f, 13.0f, 3.8f, 2.09f, -1.10f, 0.62f }, /* Translucent mint braided secondary vein A */
        { 1.35f, 12.2f, 3.6f, 4.19f,  0.85f, 0.86f }  /* Translucent mint braided secondary vein B */
    };
    enum { STRAND_SPANS = 28 };
    float flow_phase = time_sec * 3.8f;

    for (int s = 0; s < 3; ++s) {
        ValorVfxVertex *v = grid(m, STRAND_SPANS, 1);
        if (!v) return;
        Effect fx = {VALOR_EFX_BLADE_AURA, 0.0f, alpha, strands[s].seed};
        for (int k = 0; k <= STRAND_SPANS; ++k) {
            float u = (float)k / STRAND_SPANS;
            float target_d = u * total_len;
            unsigned seg = 0;
            while (seg + 1 < n - 1 && arc[seg + 1] < target_d) ++seg;
            float seg_len = arc[seg + 1] - arc[seg];
            float frac = (seg_len > 1e-4f) ? saturate((target_d - arc[seg]) / seg_len) : 0.0f;

            Vec3 c = lerp3(pts[seg], pts[seg + 1], frac);
            Vec3 ax = unit(lerp3(ft_f[seg], ft_f[seg + 1], frac), ft_f[seg]);
            Vec3 ux = unit(lerp3(fx_f[seg], fx_f[seg + 1], frac), fx_f[seg]);
            Vec3 vy = unit(cross(ax, ux), fy_f[seg]);

            float env_r = sinf(u * 3.14159265f);
            float rad = strands[s].rad * (0.45f + 0.55f * env_r);
            float a = u * strands[s].turns * TAU_F - flow_phase * strands[s].dir + strands[s].phase;
            Vec3 radial_v = plus(mul(ux, cosf(a)), mul(vy, sinf(a)));
            Vec3 p = offset(c, radial_v, rad);

            /* Camera-facing ribbon width perpendicular to strand direction */
            Vec3 view = unit(minus(m->camera, p), (Vec3){0,0,1});
            Vec3 side = unit(cross(view, ax), radial_v);
            float hw = strands[s].hw * (0.55f + 0.45f * env_r);
            v[2*k]   = vertex(offset(p, side, -hw), view, 0.0f, u, fx);
            v[2*k+1] = vertex(offset(p, side,  hw), view, 1.0f, u, fx);
        }
    }
}

/* Effect 5: 5 Long Flowing Gently-Wavy Ribbons Radiating from Vanilla GP Parry Point
 * and Sweeping Past Hunter's Flanks (Dispersed Rear Endpoints, Vanilla GP 100% Preserved!) */
typedef struct GpRibbonSpec {
    float p1[3], p2[3], p3[3]; /* Local coords in cm: X=right, Y=up, Z=forward */
    float wob_f, wob_a, phase, half_w;
} GpRibbonSpec;

static const GpRibbonSpec k_gp_ribbons[5] = {
    { {-125,  50,  82}, {-185,  22, -45}, {-125, -36, -185}, 1.55f, 16.0f, 0.4f, 10.5f },
    { { 122,  36,  78}, { 178, -10, -56}, { 105, -66, -172}, 1.75f, 17.0f, 1.8f, 11.0f },
    { { -94, -30, 102}, {-145, -56, -16}, { -64, -82, -142}, 1.45f, 13.0f, 3.1f,  9.0f },
    { {  98,  84,  50}, { 142,  70, -70}, {  48,  24, -200}, 1.65f, 15.0f, 4.3f,  9.8f },
    { { -48,  88,  58}, { -96,  74, -60}, { -36,  46, -184}, 1.35f, 14.0f, 5.4f,  8.6f }
};

static Vec3 eval_gp_curve(const GpRibbonSpec *c, Vec3 origin, Vec3 right, Vec3 fwd, float s, float t) {
    float om = 1.0f - s;
    float b1 = 3.0f*om*om*s, b2 = 3.0f*om*s*s, b3 = s*s*s;
    float lx = b1*c->p1[0] + b2*c->p2[0] + b3*c->p3[0];
    float ly = b1*c->p1[1] + b2*c->p2[1] + b3*c->p3[1];
    float lz = b1*c->p1[2] + b2*c->p2[2] + b3*c->p3[2];
    float w_env = sinf(s * 3.14159265f) * (0.55f + 0.45f * s);
    lx += sinf(s * c->wob_f * 3.14159265f + c->phase + t * 2.2f) * c->wob_a * w_env;
    ly += cosf(s * (c->wob_f * 0.85f) * 3.14159265f - c->phase + t * 1.8f) * c->wob_a * 0.72f * w_env;
    lz += sinf(s * (c->wob_f * 1.10f) * 3.14159265f + c->phase * 0.6f) * c->wob_a * 0.55f * w_env;
    return plus(origin, plus(mul(right, lx), plus(mul(up, ly), mul(fwd, lz))));
}

static void gp_back(Mesh *m, Vec3 chest, Vec3 fwd, float scale, float t, ValorVfxVertex *back[5]) {
    float env = envelope(t, 0.08f, 0.74f);
    float head_s = smooth(0.0f, 0.62f, t);
    float tail_s = smooth(0.32f, 1.0f, t) * 0.78f;
    if (env <= 0.005f || head_s <= tail_s + 0.01f) return;

    Vec3 right = unit(cross(up, fwd), (Vec3){1,0,0});
    /* Anchor right at vanilla GP parry point in front of guard/blade */
    Vec3 gp_origin = plus(offset(chest, fwd, 56.0f), (Vec3){0, 12.0f, 0});
    Effect fx = {VALOR_EFX_GP_RIBBON, t, env, 0.0f};

    for (int i = 0; i < 5; ++i) {
        ValorVfxVertex *v = back[i] = grid(m, GP_SPANS, 1);
        if (!v) return;
        const GpRibbonSpec *c = &k_gp_ribbons[i];
        for (int j = 0; j <= GP_SPANS; ++j) {
            float u = (float)j / GP_SPANS;
            float s = tail_s + (head_s - tail_s) * u;
            Vec3 p = eval_gp_curve(c, gp_origin, right, fwd, s, t);
            Vec3 p_next = eval_gp_curve(c, gp_origin, right, fwd, fminf(1.0f, s + 0.02f), t);
            Vec3 tang = unit(minus(p_next, p), fwd);
            float twist = s * 2.4f + i * 0.9f;
            Vec3 tw_up = unit((Vec3){sinf(twist)*0.4f, cosf(twist), sinf(twist)*0.4f}, up);
            Vec3 nrm = unit(cross(tang, tw_up), up);
            float taper = sinf(u * 3.14159265f) * (0.55f + 0.45f * (1.0f - u * 0.25f));
            float hw = c->half_w * scale * taper;
            strip_pair(v + 2*j, offset(p, nrm, -hw), offset(p, nrm, hw), nrm, u, fx);
        }
    }
}

static void gp_glow(Mesh *m, const ValorVfxVertex *back) {
    highlight(m, back, GP_SPANS, 1, VALOR_EFX_GP_RIBBON, 1.0f);
}

static void sheath_spiral(Mesh *m, Vec3 feet, float time, float alpha) {
    static const float heights[] = {45,85,120};
    for (int i = 0; i < 3; ++i) {
        ValorVfxVertex *v = grid(m,CIRCLE,1);
        if (!v) return;
        Effect fx = {VALOR_EFX_SHEATH_RING,0,alpha,0.1f*(i+1)};
        Vec3 tilt = radial(TAU_F*i/3+time*1.25f);
        for (int j = 0; j <= CIRCLE; ++j) {
            Vec3 n = circle_point(j);
            Vec3 p = offset(feet,n,95+20*i);
            p.y += heights[i]+(14+3*i)*(n.x*tilt.x+n.z*tilt.z);
            strip_pair(v+2*j,offset(p,up,-10),offset(p,up,10),n,(float)j/CIRCLE,fx);
        }
    }
    horizontal(m,offset(feet,up,3),165,(Effect){VALOR_EFX_SHEATH_RING,0,0.42f*alpha,0.8f});
    for (int i = 0; i < 16; ++i) {
        float seed = (float)((i*7)%16)/16;
        float t = time*0.42f+seed;
        t -= floorf(t);
        Vec3 p = offset(feet,radial(i*2.39996323f+time*0.66f),60+70*seed);
        p.y += 7+166*t;
        billboard(m,p,4+2*seed,(Effect){VALOR_EFX_L7_ORB_EMBER,t,alpha*envelope(t,0.16f,0.68f),0.8f});
    }
}

/* Effect 7: True 3D Volumetric Astral Contour Impact (NOT a flat 2D screen billboard!)
 *   - Alpha pass: 3 staggered-height tilted 3D curved silk-wind ribbon shells with gaps
 *   - Add pass  : 3D shallow curved bowl topographic contour wave mesh (hollow center)
 *                 + 2 pure-white 3D orbital wind filaments + 10 true 3D radial needles + brief 3D star */
static Vec3 contour_basis_pt(Vec3 center, Vec3 b_right, Vec3 b_up, Vec3 b_fwd, float x, float y, float z) {
    return plus(center, plus(mul(b_right, x), plus(mul(b_up, y), mul(b_fwd, z))));
}

static void contour_build_frame(Vec3 fwd, bool is_evade, Vec3 *out_r, Vec3 *out_u, Vec3 *out_f) {
    Vec3 r0 = unit(cross(up, fwd), (Vec3){1,0,0});
    float tx = is_evade ? 0.08f : 0.34f;
    float tz = is_evade ? 0.04f : -0.36f;
    /* Rotate local frame around right (tx) then forward (tz) for genuine 3D inclined shell */
    Vec3 f1 = plus(mul(fwd, cosf(tx)), mul(up, sinf(tx)));
    Vec3 u1 = plus(mul(up, cosf(tx)), mul(fwd, -sinf(tx)));
    *out_r = plus(mul(r0, cosf(tz)), mul(u1, sinf(tz)));
    *out_u = plus(mul(u1, cosf(tz)), mul(r0, -sinf(tz)));
    *out_f = f1;
}

static void contour_silk_back(Mesh *m, const ValorLsRuntime *rt, const ValorLsParams *p, Vec3 fwd) {
    float dur = p->contour_duration > 0.15f ? p->contour_duration : 0.62f;
    float t = saturate(rt->contour_elapsed / dur);
    float env = p->contour_intensity * envelope(t, 0.08f, 0.64f);
    if (env <= 0.005f) return;

    bool is_evade = (rt->contour_kind == 2);
    Vec3 anchor = vec(rt->contour_anchor);
    Vec3 center = offset(anchor, up, is_evade ? 74.0f : 102.0f);
    Vec3 br, bu, bf;
    contour_build_frame(fwd, is_evade, &br, &bu, &bf);

    float expand = smooth(0.0f, 0.84f, t);
    float r_in  = 56.0f + 52.0f * smooth(0.06f, 0.95f, t);
    float r_out = 96.0f + 118.0f * expand;
    int shells = is_evade ? 4 : 3;
    enum { SHELL_SPANS = 18 };
    Vec3 floor_hint = {0, anchor.y, 0};

    for (int s = 0; s < shells; ++s) {
        ValorVfxVertex *v = grid(m, SHELL_SPANS, 1);
        if (!v) return;
        Effect fx = {VALOR_EFX_YBURST_CONTOUR, t, env, 0.05f + 0.05f * s};
        float a0 = ((float)s / shells) * TAU_F + (is_evade ? 0.2f : -0.3f) + t * (is_evade ? -1.4f : 2.2f);
        float span = is_evade ? 1.38f : 1.52f;
        float elev = ((float)s - 1.0f) * (is_evade ? 9.0f : 14.0f);
        float r_mid = r_in + (r_out - r_in) * (0.52f + 0.12f * sinf(s * 2.1f));
        for (int k = 0; k <= SHELL_SPANS; ++k) {
            float u = (float)k / SHELL_SPANS;
            float a = a0 + u * span;
            float taper = sinf(u * 3.14159265f);
            float rip = sinf(a * 4.0f - t * 8.0f) * 7.0f;
            float bw = (r_out - r_in) * 0.28f * taper;
            float h_lift = (12.0f + 18.0f * u) * taper;
            float ra = r_mid + rip + bw;
            float rb = fmaxf(r_in, r_mid + rip - bw);
            Vec3 pa = contour_basis_pt(center, br, bu, bf, cosf(a)*ra, elev + h_lift, sinf(a)*ra);
            Vec3 pb = contour_basis_pt(center, br, bu, bf, cosf(a)*rb, elev - h_lift*0.6f, sinf(a)*rb);
            strip_pair(v + 2*k, pb, pa, floor_hint, u, fx);
        }
    }
}

static void contour_add(Mesh *m, const ValorLsRuntime *rt, const ValorLsParams *p, Vec3 fwd) {
    float dur = p->contour_duration > 0.15f ? p->contour_duration : 0.62f;
    float t = saturate(rt->contour_elapsed / dur);
    float env = p->contour_intensity * envelope(t, 0.08f, 0.64f);
    if (env <= 0.005f) return;

    bool is_evade = (rt->contour_kind == 2);
    Vec3 anchor = vec(rt->contour_anchor);
    Vec3 center = offset(anchor, up, is_evade ? 74.0f : 102.0f);
    Vec3 br, bu, bf;
    contour_build_frame(fwd, is_evade, &br, &bu, &bf);

    float expand = smooth(0.0f, 0.84f, t);
    float r_in  = 56.0f + 52.0f * smooth(0.06f, 0.95f, t);
    float r_out = 96.0f + 118.0f * expand;
    Vec3 floor_hint = {0, anchor.y, 0};

    /* 7A. 3D Shallow Curved Bowl Topographic Contour Wave Mesh (4 radial rings x CIRCLE) */
    {
        ValorVfxVertex *v = grid(m, CIRCLE, RING_ROWS);
        if (v) {
            Effect fx = {VALOR_EFX_YBURST_CONTOUR, t, env, is_evade ? 0.52f : 0.36f};
            for (int i = 0; i <= CIRCLE; ++i) {
                Vec3 cn = circle_point(i);
                float u_ang = (float)i / CIRCLE;
                for (int j = 0; j <= RING_ROWS; ++j) {
                    float f = (float)j / RING_ROWS;
                    float rad = r_in + (r_out - r_in) * f;
                    /* Shallow 3D curved funnel/bowl: inner lower, outer sweeping up in 3D space */
                    float y_bowl = (f * f - 0.35f) * (is_evade ? 32.0f : 44.0f);
                    Vec3 pos = contour_basis_pt(center, br, bu, bf, cn.x * rad, y_bowl, cn.z * rad);
                    v[i * (RING_ROWS + 1) + j] = vertex(pos, floor_hint, u_ang, f, fx);
                }
            }
        }
    }

    /* 7B. Two Crisp Pure-White 3D Orbital Wind Filaments Sweeping Outer Rim */
    float w_env = p->contour_intensity * smooth(0.05f, 0.20f, t) * (1.0f - smooth(0.56f, 0.94f, t));
    if (w_env > 0.01f) {
        enum { WISP_SPANS = 20 };
        for (int b = 0; b < 2; ++b) {
            ValorVfxVertex *v = grid(m, WISP_SPANS, 1);
            if (!v) break;
            Effect fx = {VALOR_EFX_YBURST_CONTOUR, t, w_env, 0.80f + 0.10f * b};
            float a0 = (b == 0 ? -0.6f : 2.5f) + t * (is_evade ? 2.1f : 3.2f);
            float rad = r_out * (0.86f + 0.14f * b);
            float hw = (b == 0) ? 4.2f : 2.8f;
            for (int k = 0; k <= WISP_SPANS; ++k) {
                float u = (float)k / WISP_SPANS;
                float a = a0 + u * 1.65f;
                float y_off = (b == 0 ? 14.0f : -10.0f) + sinf(u * 3.14159265f) * 12.0f;
                Vec3 pt = contour_basis_pt(center, br, bu, bf, cosf(a)*rad, y_off, sinf(a)*rad);
                Vec3 tang = unit(contour_basis_pt((Vec3){0,0,0}, br, bu, bf, -sinf(a), 0, cosf(a)), bf);
                Vec3 view = unit(minus(m->camera, pt), (Vec3){0,0,1});
                Vec3 side = unit(cross(view, tang), bu);
                strip_pair(v + 2*k, offset(pt, side, -hw), offset(pt, side, hw), floor_hint, u, fx);
            }
        }
    }

    /* 7C. 10 True 3D Radial Velocity-Stretched White Needle Sparks */
    float n_env = p->contour_intensity * smooth(0.04f, 0.16f, t) * (1.0f - smooth(0.54f, 0.92f, t));
    if (n_env > 0.01f) {
        for (int i = 0; i < 10; ++i) {
            float a = ((float)i / 10.0f) * TAU_F + (is_evade ? 0.6f : 0.25f);
            float elev = (float)((i % 3) - 1) * 0.28f;
            float d0 = 58.0f + 125.0f * expand * (0.78f + 0.22f * ((float)(i % 3) / 2.0f));
            float len = (26.0f + (float)(i % 3) * 10.0f) * (1.0f - 0.45f * t);
            Vec3 p0 = contour_basis_pt(center, br, bu, bf, cosf(a)*d0, elev*d0*0.45f, sinf(a)*d0);
            Vec3 dir = unit(contour_basis_pt((Vec3){0,0,0}, br, bu, bf, cosf(a), elev*0.45f, sinf(a)), br);
            needle(m, offset(p0, dir, len * 0.5f), dir, len, 3.0f, t, n_env, (float)i * 0.1f);
        }
    }

    /* 7D. Brief Instant 3D Cross-Star Contact Flash (0.00..0.34 prog) */
    float star_env = p->contour_intensity * smooth(0.0f, 0.07f, t) * (1.0f - smooth(0.14f, 0.36f, t));
    if (star_env > 0.01f) {
        float sr = (65.0f + 55.0f * t);
        Vec3 view = unit(minus(m->camera, center), (Vec3){0,0,1});
        Vec3 right = perpendicular(view);
        Vec3 cam_up = cross(view, right);
        quad(m, center, mul(right, sr), mul(cam_up, sr), view,
             (Effect){VALOR_EFX_L1_STAR_FLASH, t * 2.5f, star_env * 0.85f, 0.4f});
    }
}

static float burst_duration(const ValorLsParams *p) {
    return p->burst_time_mode == 1 ? 4.0f : (p->burst_duration > 0.2f ? p->burst_duration : 2.70f);
}

void valor_vfx_draw_ex(ValorVfxContext *ctx, const ValorLsParams *p,
                       const ValorLsRuntime *rt, const ValorVfxFrameInput *in,
                       uint32_t pass_mask) {
    if (!ctx) return;
    bool draw_actor  = (pass_mask & VALOR_DRAW_PASS_ACTOR) != 0U;
    bool draw_weapon = (pass_mask & VALOR_DRAW_PASS_WEAPON) != 0U;
    if (draw_actor) {
        ctx->last_vert_count = 0;
        ctx->last_draw_calls = 0;
    }
    if (!ctx->initialized || !p || !p->master_enabled || p->global_intensity <= 0 ||
        !rt || !in || !in->cmd || !in->pipes || in->pipes->failed ||
        !in->pipes->alpha_pipe || !in->pipes->add_pipe || !in->view_proj || !in->camera_pos)
        return;

    Mesh mesh = {.camera = vec(in->camera_pos)};
    Vec3 feet = rt->cur.valid ? vec(rt->cur.world_pos) :
                (in->player_root ? offset(vec(in->player_root),up,-105) : vec(rt->burst_anchor));
    Vec3 anchor = rt->cur.valid ? vec(rt->burst_anchor) : feet;
    float scale = p->burst_scale;
    uint8_t layers = (draw_actor && p->fx_burst_enabled && rt->burst_playing && scale > 0) ? p->burst_layer_mask : 0;
    float t = p->burst_time_mode == 1 ? rt->burst_elapsed : rt->burst_elapsed*(2.0f/burst_duration(p));
    float ring_t = saturate((t-0.14f)/1.24f);
    int count = rt->trail_count;
    if (count > VALOR_SLASH_TRAIL_MAX) count = VALOR_SLASH_TRAIL_MAX;
    bool has_valor_slash = false;
    bool has_y_contour_slash = false;
    if (draw_weapon && p->fx_slash_ribbon_enabled && count >= 2 && p->slash_intensity > 0) {
        for (int i = 0; i < count; ++i) {
            if (rt->trail[i].flags & VALOR_SLASH_FLAG_VALOR) has_valor_slash = true;
            if (rt->trail[i].flags & VALOR_SLASH_FLAG_Y_CONTOUR) has_y_contour_slash = true;
        }
    }
    Vec3 player_fwd = (in->player_forward && (in->player_forward[0]*in->player_forward[0] + in->player_forward[2]*in->player_forward[2]) > 1e-4f)
                      ? unit((Vec3){in->player_forward[0], 0.0f, in->player_forward[2]}, (Vec3){0,0,1})
                      : unit((Vec3){feet.x - mesh.camera.x, 0.0f, feet.z - mesh.camera.z}, (Vec3){0,0,1});
    ValorVfxVertex *glass = NULL, *slash = NULL, *gp[5] = {0};

    /* 1. Additive ground light under all translucent geometry. */
    if ((layers & VALOR_BURST_LAYER_L2_FIELD) && t >= 0.08f && t < 1.25f)
        radial_field(&mesh,anchor,scale,(t-0.08f)/1.17f,ring_t);
    if ((layers & VALOR_BURST_LAYER_L1_STAR) && t >= 0 && t < 0.38f) {
        float age = t/0.38f;
        horizontal(&mesh,offset(anchor,up,4),(85+130*age)*scale,
                   (Effect){VALOR_EFX_L1_STAR_FLASH,age,1-smooth(0.46f,1,age),0});
    }
    uint32_t bottom_end = mesh.ni;

    /* 2. Alpha blend. Only the 14 dust sprites need camera-distance sorting. */
    if ((layers & VALOR_BURST_LAYER_L5_MIST) && t >= 0.15f && t < 0.85f) {
        float age = (t-0.15f)/0.70f;
        horizontal(&mesh,offset(anchor,up,5),(140+140*age)*scale,
                   (Effect){VALOR_EFX_L5_GROUND_MIST,age,envelope(age,0.12f,0.55f),0});
    }
    float dust_t = (t-0.52f)/1.48f;
    if ((layers & VALOR_BURST_LAYER_L6_DUST) && t >= 0.52f && t < 2.0f)
        dust(&mesh,anchor,scale,dust_t);
    if ((layers & VALOR_BURST_LAYER_L3_RING) && t >= 0.14f && t < 1.38f)
        glass = ring_glass(&mesh,anchor,scale,ring_t);
    if (has_valor_slash)
        slash = slash_back(&mesh,rt->trail,count,p->slash_intensity);
    if (has_y_contour_slash)
        y_contour_slash(&mesh,rt->trail,count,p->slash_intensity,true,has_valor_slash);
    if (draw_actor && p->fx_gp_ribbon_enabled && rt->gp_playing) {
        Vec3 chest = in->player_chest ? vec(in->player_chest) : offset(feet,up,105);
        float dur = p->gp_ribbon_duration > 0.2f ? p->gp_ribbon_duration : 0.90f;
        float gp_scale = (p->gp_ribbon_radius > 20.0f) ? (p->gp_ribbon_radius / 118.0f) : 1.0f;
        gp_back(&mesh,chest,player_fwd,gp_scale,saturate(rt->gp_elapsed/dur),gp);
    }
    if (draw_actor && p->fx_body_contour_enabled && rt->contour_playing && p->contour_intensity > 0)
        contour_silk_back(&mesh,rt,p,player_fwd);
    uint32_t middle_end = mesh.ni;

    /* 3. Additive highlights, wind, sparks, braided weapon light & 3D volumetric Y contour. */
    if (glass) highlight(&mesh,glass,CIRCLE,RING_ROWS,VALOR_EFX_L3_RING_GLOW,0);
    if ((layers & VALOR_BURST_LAYER_L4_SPIKES) && t >= 0.18f && t < 0.82f)
        crown(&mesh,anchor,scale,(t-0.18f)/0.64f);
    if ((layers & VALOR_BURST_LAYER_L7_ORBS) && t >= 0.68f && t < 1.90f)
        orbs(&mesh,anchor,scale,(t-0.68f)/1.22f,dust_t);
    if (slash) {
        slash_edge(&mesh,slash,2*(count-1));
        if (rt->slash_spark_pulse > 0.01f)
            slash_sparks(&mesh,rt->trail+count-1,rt->slash_spark_pulse,p->slash_intensity);
    }
    if (has_y_contour_slash)
        y_contour_slash(&mesh,rt->trail,count,p->slash_intensity,false,has_valor_slash);
    float aura = rt->blade_aura_alpha*p->blade_aura_intensity;
    if (draw_weapon && p->fx_blade_aura_enabled && aura > 0.004f)
        blade_aura(&mesh,rt,in->elapsed_sec,aura);
    for (int i = 0; i < 5 && gp[i]; ++i) gp_glow(&mesh,gp[i]);
    float sheath = rt->sheath_alpha*p->sheath_intensity;
    if (draw_actor && p->fx_sheath_spiral_enabled && sheath > 0.004f)
        sheath_spiral(&mesh,feet,rt->sheath_time,sheath);
    if (draw_actor && p->fx_body_contour_enabled && rt->contour_playing && p->contour_intensity > 0)
        contour_add(&mesh,rt,p,player_fwd);
    if (!mesh.ni) return;

    /* Never overwrite a ring slot still in flight on the GPU. */
    uint32_t slot = ctx->ring_slot % VALOR_VFX_RING_SLOTS;
    if (in->pending_seq != 0ULL) {
        uint32_t found = VALOR_VFX_RING_SLOTS;
        for (uint32_t probe = 0; probe < VALOR_VFX_RING_SLOTS; ++probe) {
            uint32_t cand = (slot + probe) % VALOR_VFX_RING_SLOTS;
            if (ctx->slot_seq[cand] == 0ULL || ctx->slot_seq[cand] <= in->completed_seq) {
                found = cand;
                break;
            }
        }
        if (found == VALOR_VFX_RING_SLOTS) return;
        slot = found;
        ctx->slot_seq[slot] = in->pending_seq;
    }
    memcpy(ctx->vb_map + slot*VALOR_VFX_MAX_VERTS,s_stage_vb,mesh.nv*sizeof(*s_stage_vb));
    memcpy(ctx->ib_map + slot*VALOR_VFX_MAX_INDICES,s_stage_ib,mesh.ni*sizeof(*s_stage_ib));
    uint32_t offset_bytes = slot * ctx->ubo_stride;
    ValorVfxSceneUbo scene;
    memcpy(scene.view_proj,in->view_proj,sizeof(scene.view_proj));
    memcpy(scene.camera_pos,in->camera_pos,3*sizeof(float));
    memcpy(scene.cyan_color,p->cyan_color,sizeof(p->cyan_color));
    memcpy(scene.core_color,p->core_color,sizeof(p->core_color));
    scene.camera_pos[3] = in->elapsed_sec;
    scene.cyan_color[3] = p->global_intensity;
    scene.core_color[3] = in->exposure;
    memcpy(ctx->ubo_map + offset_bytes,&scene,sizeof(scene));

    const ValorVfxVkTable *vk = &ctx->vk;
    VkDeviceSize vb_offset = slot * VALOR_VFX_MAX_VERTS * sizeof(ValorVfxVertex);
    VkDeviceSize ib_offset = slot * VALOR_VFX_MAX_INDICES * sizeof(uint32_t);
    vk->vkCmdBindVertexBuffers(in->cmd,0,1,&ctx->vb_buf,&vb_offset);
    vk->vkCmdBindIndexBuffer(in->cmd,ctx->ib_buf,ib_offset,VK_INDEX_TYPE_UINT32);
    vk->vkCmdBindDescriptorSets(in->cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,ctx->pipe_layout,
                                0,1,&ctx->desc_set,1,&offset_bytes);
    const uint32_t ends[] = {bottom_end,middle_end,mesh.ni};
    uint32_t first = 0;
    VkPipeline bound = VK_NULL_HANDLE;
    for (int i = 0; i < 3; ++i) {
        if (ends[i] == first) continue;
        VkPipeline pipe = i == 1 ? in->pipes->alpha_pipe : in->pipes->add_pipe;
        if (pipe != bound) vk->vkCmdBindPipeline(in->cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipe);
        bound = pipe;
        vk->vkCmdDrawIndexed(in->cmd,ends[i]-first,1,first,0,0);
        ++ctx->last_draw_calls;
        first = ends[i];
    }
    ctx->last_vert_count += mesh.nv;
    ctx->ring_slot = (slot+1) % VALOR_VFX_RING_SLOTS;
}

void valor_vfx_draw(ValorVfxContext *ctx, const ValorLsParams *p,
                    const ValorLsRuntime *rt, const ValorVfxFrameInput *in) {
    valor_vfx_draw_ex(ctx, p, rt, in, VALOR_DRAW_PASS_ALL);
}

static void memory_probe(const GilbertaImGuiApi *ig, const ValorLsRuntime *rt) {
    if (!ig->igText) return;
    const ValorLsRawState *r = &rt->cur;
    if (!r->valid) ig->igText("No live player snapshot. Values may be stale.");
    ig->igText("Weapon %u  Style %u  Vtable 0x%08X  Valor LS %s",
               (unsigned)r->weapon_type,(unsigned)r->hunting_style,(unsigned)r->vtable,
               r->is_valor_longsword ? "yes" : "no");
    ig->igText("Valor gauge %d  Active %s  Spirit gauge %d  Level %d",
               (int)r->valor_gauge,r->valor_active ? "yes" : "no",
               (int)r->spirit_gauge,(int)r->spirit_level);
    ig->igText("Group 0x%02X  Action 0x%03X  Prev 0x%02X/0x%03X",
               (unsigned)r->action_group,(unsigned)r->action_id,
               (unsigned)r->prev_action_group,(unsigned)r->prev_action_id);
    ig->igText("HP %d/%d  Red %d",r->hp_cur,r->hp_max,r->hp_red);
    ig->igText("Latest events (newest first)");
    for (int i = 0; i < 16 && i < rt->probe_count; ++i) {
        int index = (rt->probe_head + VALOR_PROBE_LOG_MAX - 1 - i) % VALOR_PROBE_LOG_MAX;
        const ValorProbeEntry *e = &rt->probe_log[index];
        ig->igText("%.2f %.24s  %02X/%03X <- %03X  V%d%s  S%d/L%d  HP%d",
                   e->timestamp_sec,e->event_tag,(unsigned)e->group,(unsigned)e->action_id,
                   (unsigned)e->prev_action_id,(int)e->valor_gauge,e->valor_active ? "*" : "",
                   (int)e->spirit_gauge,(int)e->spirit_level,e->hp_cur);
    }
}

static void burst_controls(const GilbertaImGuiApi *ig, ValorLsParams *p) {
    static const char *const modes[] = {"勇气分段 2.70s", "原版 4.00s"};
    static const char *const labels[] = {
        "L1 Contact flash", "L2 Radial dots", "L3 Glass and glow", "L4 Crown",
        "L5 Ground mist", "L6 Dust clouds", "L7 Orbs and embers", "L8 Point light"
    };
    if (ig->igCheckbox) {
        for (int i = 0; i < 8; ++i) {
            uint8_t bit = (uint8_t)(1u << i);
            bool enabled = (p->burst_layer_mask & bit) != 0;
            if (ig->igCheckbox(labels[i],&enabled)) {
                if (enabled) p->burst_layer_mask |= bit;
                else p->burst_layer_mask &= (uint8_t)~bit;
            }
        }
        ig->igCheckbox("Loop burst",&p->debug_burst_loop);
        ig->igCheckbox("Scrub burst timeline",&p->debug_burst_scrub_enabled);
    }
    /* The runtime stores playback seconds, the inspector shows canonical seconds. */
    float timeline = p->debug_burst_scrub_t*(2.0f/burst_duration(p));
    bool changed = false;
    if (ig->igCombo_Str_arr)
        changed = ig->igCombo_Str_arr("Burst timing",&p->burst_time_mode,modes,2,-1);
    else if (ig->igCheckbox) {
        bool full = p->burst_time_mode == 1;
        changed = ig->igCheckbox("Full 2.00s (off: Valor 1.35s)",&full);
        if (changed) p->burst_time_mode = full ? 1 : 0;
    }
    if (changed && p->burst_time_mode == 0) p->burst_duration = 2.70f;
    if (ig->igSliderFloat && ig->igSliderFloat("Burst timeline",&timeline,0,2,"%.3f s",0)) {
        p->debug_burst_scrub_enabled = true;
        changed = true;
    }
    if (changed) p->debug_burst_scrub_t = saturate(timeline*0.5f)*burst_duration(p);
}

void valor_vfx_render_imgui(const GilbertaImGuiApi *ig, ValorLsParams *p,
                            ValorLsRuntime *rt, const ValorVfxContext *ctx) {
    if (!ig || !p || !rt) return;
    /* Embedded in the host's existing window, before its igEnd(). */
    if (ig->igSeparator) ig->igSeparator();
    if (ig->igCollapsingHeader_TreeNodeFlags &&
        !ig->igCollapsingHeader_TreeNodeFlags("Valor Longsword VFX",0)) {
        p->show_memory_probe = false;
        return;
    }
    if (ig->igTextColored) {
        GilbertaImVec4 color = {p->cyan_color[0],p->cyan_color[1],p->cyan_color[2],1};
        if (ctx && ctx->initialized)
            ig->igTextColored(color,"Valor VFX | %u vertices | %u draws | WeaponLive=%s",
                              (unsigned)ctx->last_vert_count,(unsigned)ctx->last_draw_calls,
                              rt->weapon_live_valid ? "YES" : "NO");
        else ig->igTextColored((GilbertaImVec4){1,0.72f,0.3f,1},"Valor VFX renderer offline");
    }
    if (ig->igCheckbox) {
        ig->igCheckbox("Enable Valor Longsword VFX",&p->master_enabled);
        ig->igCheckbox("Require Valor style and Longsword",&p->require_valor_ls);
        ig->igCheckbox("1. Valor Burst",&p->fx_burst_enabled);
        ig->igCheckbox("2. Skirt Lattice",&p->fx_skirt_lattice_enabled);
        ig->igCheckbox("3. Slash Crescent and Sparks",&p->fx_slash_ribbon_enabled);
        ig->igCheckbox("4. Mint Blade Aura",&p->fx_blade_aura_enabled);
        ig->igCheckbox("5. GP Ribbon",&p->fx_gp_ribbon_enabled);
        ig->igCheckbox("6. Hold-Y Sheath Spiral",&p->fx_sheath_spiral_enabled);
        ig->igCheckbox("7. Hold-Y Contour",&p->fx_body_contour_enabled);
        ig->igCheckbox("Include sheath lead-in",&p->include_sheath_leadin);
        ig->igCheckbox("Contour on Y follow-up",&p->contour_on_attack_hit);
        ig->igCheckbox("Contour on Y-evade",&p->contour_on_hurt);
    }
    burst_controls(ig,p);
    if (ig->igButton) {
        GilbertaImVec2 size = {0,0};
        if (ig->igButton("Test Burst",size)) {
            p->debug_burst_loop = false;
            p->debug_burst_scrub_enabled = false;
            valor_ls_trigger_test_burst(rt,rt->cur.world_pos);
        }
        if (ig->igSameLine) ig->igSameLine(0,-1);
        if (ig->igButton("Test GP Ribbon",size)) valor_ls_trigger_test_gp(rt);
        if (ig->igSameLine) ig->igSameLine(0,-1);
        if (ig->igButton("Test Y Contour",size))
            valor_ls_trigger_test_contour(rt,1,rt->cur.world_pos);
    }
    if (!ig->igCollapsingHeader_TreeNodeFlags ||
        ig->igCollapsingHeader_TreeNodeFlags("Valor tuning and palette",0)) {
        if (ig->igSliderFloat) {
            ig->igSliderFloat("Global intensity##valor",&p->global_intensity,0,3,"%.2f",0);
            ig->igSliderFloat("Burst scale",&p->burst_scale,0.2f,2.5f,"%.2f",0);
            ig->igSliderFloat("Skirt intensity",&p->skirt_intensity,0,3,"%.2f",0);
            ig->igSliderFloat("Slash intensity",&p->slash_intensity,0,2,"%.2f",0);
            ig->igSliderFloat("Blade length",&p->slash_blade_length,40,320,"%.1f cm",0);
            ig->igSliderFloat("Hilt offset",&p->slash_blade_hilt_offset,-60,100,"%.1f cm",0);
            ig->igSliderFloat("Blade aura intensity",&p->blade_aura_intensity,0,2,"%.2f",0);
            ig->igSliderFloat("GP duration",&p->gp_ribbon_duration,0.25f,3,"%.2f s",0);
            ig->igSliderFloat("GP radius",&p->gp_ribbon_radius,35,200,"%.1f cm",0);
            ig->igSliderFloat("Sheath intensity",&p->sheath_intensity,0,2,"%.2f",0);
            ig->igSliderFloat("Contour duration",&p->contour_duration,0.16f,2,"%.2f s",0);
            ig->igSliderFloat("Contour intensity",&p->contour_intensity,0,3,"%.2f",0);
        }
        if (ig->igColorEdit3 || ig->igSliderFloat3) {
            float *colors[] = {p->cyan_color,p->core_color,p->skirt_gold_color,p->skirt_orange_color};
            const char *labels[] = {"Mint cyan","Ice white","Skirt gold","Skirt orange"};
            for (int i = 0; i < 4; ++i) {
                if (i == 2 && ig->igText) ig->igText("Skirt colors require EF2 palette bindings.");
                if (ig->igColorEdit3) ig->igColorEdit3(labels[i],colors[i],0);
                else if (ig->igSliderFloat3) ig->igSliderFloat3(labels[i],colors[i],0,1,"%.2f",0);
            }
        }
    }
    if (ig->igCollapsingHeader_TreeNodeFlags)
        p->show_memory_probe = ig->igCollapsingHeader_TreeNodeFlags("Live Memory Probe",0);
    else if (ig->igCheckbox) ig->igCheckbox("Live Memory Probe",&p->show_memory_probe);
    if (p->show_memory_probe) memory_probe(ig,rt);
}
