#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Gilberta (Arknights: Endfield) Lossless Runtime Asset Pack (.gpk) Contract
 *   Compiled offline by: gilberta/tools/compile_gilberta_pak.py (Backend GPT)
 *   Loaded & skinned by: gilberta/backend/gilberta_backend.c   (Backend GPT)
 *   Shaded by          : gilberta/frontend/gilberta_ef2_shaders.c (Frontend Gemini)
 * ============================================================================ */

#define GPK_MAGIC            0x324B5047U /* "GPK2" */
#define GPK_VERSION          1U
#define GPK_MAX_SKIN_BONES   256U        /* Covers all 193 skinning bones in ch03_008_0012 */
#define GPK_MAX_TEX_SLOTS    12U

/* Endfield v2 material shader types matching ch03_008_0012.mdf2.45 */
typedef enum GpkShaderType {
    GPK_SHADER_SKIN       = 0, /* Wilds_Endfield2_Skin (body) */
    GPK_SHADER_FACE       = 1, /* Wilds_Endfield2_Skin + 2D Face SDF + Shadow LUT */
    GPK_SHADER_HAIR       = 2, /* Wilds_Endfield2_Hair (anisotropic dual-lobe angel ring) */
    GPK_SHADER_EYE        = 3, /* Wilds_Endfield2_Eye (parallax iris + MatCap + catchlight) */
    GPK_SHADER_CLOTH      = 4, /* Wilds_Endfield2_Cloth (hybrid PBR-NPR + iridescent ramp + emissive) */
    GPK_SHADER_VFX        = 5, /* Wilds_Endfield2_VFX (4-texture animated UV disturbance flow) */
    GPK_SHADER_EYESHADOW  = 6, /* Base_ATOS_Emit_VFX_ExpTransparent (eyeshadow_ATOS) */
    GPK_SHADER_HAIRSHADOW = 7, /* Base_ATOS_Emit_VFX_ExpTransparent (hairshadow_ATOS) */
    GPK_SHADER_OUTLINE    = 8  /* Base_GOLD_Push (zoutline_body/face/hair/cloth with outline_*_ALBD) */
} GpkShaderType;

/* Texture slot indices inside Set 1 (bindings 1..12) */
typedef enum GpkTexSlot {
    GPK_TEX_ALBEDO     = 0,  /* BaseDielectricMap / BaseAlphaMap / EF_MainTex / outline_*_ALBD */
    GPK_TEX_NRRO       = 1,  /* NormalRoughnessOcclusionMap / EF_MaskTex (VFX) */
    GPK_TEX_ATOS       = 2,  /* AlphaTranslucentOcclusionSSSMap / EF_BlendTex (VFX) / *_ATOS */
    GPK_TEX_SDF        = 3,  /* EF_SDFMap (face) / EF_DisturbTex (VFX) */
    GPK_TEX_DIFF_RAMP  = 4,  /* EF_DiffRamp (*_RD.tex) */
    GPK_TEX_SHADOW_LUT = 5,  /* EF_ShadowLut (*_lut_*_vf.tex) */
    GPK_TEX_SPEC_RAMP  = 6,  /* EF_SpecRamp (cloth_04_RS_vf) / EF_HairP (hair_01_P) */
    GPK_TEX_MATCAP     = 7,  /* EF_MatcapTex (matcap_08_D) / EF_SpecNormal (hair_01_SpecN) */
    GPK_TEX_EMISSIVE   = 8,  /* EF_EmissionMap (cloth_01_E) / EF_LineMap (hairline_03_M) */
    GPK_TEX_HAIR_ST    = 9,  /* EF_StrokeMap (hairst_01_ST) / EF_EmotionMap (emotion_atlas) */
    GPK_TEX_EXTRA0     = 10, /* Face cm_M / hair_01_RS */
    GPK_TEX_EXTRA1     = 11  /* Reserved / extra mask */
} GpkTexSlot;

/* Native GPU texture formats matching Vulkan VkFormat values directly */
typedef enum GpkVkFormat {
    GPK_FMT_R8G8B8A8_UNORM     = 37,
    GPK_FMT_R8G8B8A8_SRGB      = 43,
    GPK_FMT_BC1_RGBA_UNORM     = 133,
    GPK_FMT_BC1_RGBA_SRGB      = 134,
    GPK_FMT_BC3_UNORM          = 137,
    GPK_FMT_BC3_SRGB           = 138,
    GPK_FMT_BC4_UNORM          = 139,
    GPK_FMT_BC5_UNORM          = 141,
    GPK_FMT_BC7_UNORM          = 145,
    GPK_FMT_BC7_SRGB           = 146
} GpkVkFormat;

#pragma pack(push, 1)

/* 76-byte lossless vertex format (preserves 100% of ch03_008_0012 attributes) */
typedef struct GpkVertex {
    float    pos[3];          /* location = 0: Rest pose in MHGU cm (pelvis=0, feet=-105, +Z forward) */
    float    normal[3];       /* location = 1: Smooth shading normal */
    float    tangent[4];      /* location = 2: Tangent xyz + bitangent sign w */
    float    uv0[2];          /* location = 3: Primary UV */
    float    uv1[2];          /* location = 4: Secondary UV */
    uint16_t joints[4];       /* location = 5: Skinning bone indices (0..192) */
    uint16_t weights_unorm[4];/* location = 6: Normalized 16-bit weights */
    uint32_t color_rgba8;     /* location = 7: Vertex color (R8G8B8A8_UNORM) */
} GpkVertex;

typedef struct GpkSubmesh {
    uint32_t first_index;
    uint32_t index_count;
    int32_t  vertex_offset;
    uint32_t material_index;
    uint32_t shader_type;     /* GpkShaderType */
    uint8_t  is_transparent;  /* 1 = alpha blend (VFX / eyeshadow / hairshadow / alpha hair) */
    uint8_t  cull_mode;       /* 0 = none (double-sided), 1 = back, 2 = front (outline) */
    uint8_t  depth_write;     /* 1 = write depth, 0 = read-only depth */
    uint8_t  draw_order;      /* 0 = opaque base, 1 = outline, 2 = alpha shadow/vfx */
    char     name[32];
} GpkSubmesh;

/* std140-compatible per-material GPU UBO (set = 1, binding = 0) */
typedef struct GpkMaterialGpuUbo {
    float base_color[4];      /* rgb = ColorParam / EF_TintColor, a = alpha cutoff */
    float shadow_tint[4];     /* rgb = EF_ShadowTint, a = EF_ShadowMaskStrength */
    float rim_color[4];       /* rgb = EF_RimLightColor, a = EF_RimLightStart */
    float emission_color[4];  /* rgb = EF_EmissionColor, a = EF_EmissionExposure */
    float npr_tuning0[4];     /* x = shader_type, y = EF_LitCos, z = EF_ShadowCos, w = EF_SDFStrength */
    float npr_tuning1[4];     /* x = EF_SDFBack, y = EF_UseShadowLut, z = EF_ShadowColorBrightness, w = EF_ShadowColorSaturation */
    float npr_tuning2[4];     /* x = RoughnessParam, y = MetalParam, z = EF_ToonSpecGain, w = EF_IridescentGain */
    float npr_tuning3[4];     /* x = EF_AnisotropyIntensity, y = EF_ParallaxScale, z = VertexPush, w = has_tex_mask (bitmask) */
} GpkMaterialGpuUbo;

typedef struct GpkMaterial {
    char              name[32];
    uint32_t          shader_type;
    int32_t           tex_indices[GPK_MAX_TEX_SLOTS]; /* Index into GpkTexture[], -1 if unused */
    GpkMaterialGpuUbo gpu;
} GpkMaterial;

typedef struct GpkTexture {
    char     name[64];
    uint32_t width;
    uint32_t height;
    uint32_t mip_levels;
    uint32_t vk_format;       /* GpkVkFormat */
    uint32_t data_offset;     /* Byte offset from start of .gpk file */
    uint32_t data_size;       /* Total byte length across all mip levels */
} GpkTexture;

typedef struct GpkBone {
    char     name[48];
    int16_t  parent_index;    /* -1 for root */
    int16_t  canonical_slot;  /* GilbertaCanonicalBone (0..26) or -1 if secondary/physics/face */
    float    local_pos[3];    /* Rest-pose local translation in MHGU cm */
    float    local_rot[4];    /* Rest-pose local quaternion (x,y,z,w) */
    float    inv_bind[16];    /* Column-major 4x4 inverse bind matrix in MHGU cm model space */
} GpkBone;

typedef struct GpkChainNode {
    uint16_t bone_index;      /* Index into GpkBone[] */
    int16_t  parent_node;     /* -1 for chain root */
    float    radius;          /* Collision sphere radius (cm) */
    float    damping;         /* 0..1 */
    float    stiffness;       /* 0..1 */
    float    gravity_scale;
    float    angle_limit_rad;
} GpkChainNode;

typedef struct GpkCollider {
    uint16_t bone_index;      /* Attached GpkBone[] index */
    uint8_t  shape_type;      /* 0 = sphere, 1 = capsule */
    uint8_t  _pad;
    float    p0[3];           /* Local sphere center or capsule start (cm) */
    float    p1[3];           /* Local capsule end (cm) */
    float    radius;          /* Radius (cm) */
} GpkCollider;

typedef struct GpkShapeKeyHeader {
    char     name[48];
    uint32_t delta_offset;    /* Offset into sparse GpkMorphDelta array */
    uint32_t delta_count;
} GpkShapeKeyHeader;

typedef struct GpkMorphDelta {
    uint32_t vertex_index;
    float    dpos[3];         /* Delta position in MHGU cm */
} GpkMorphDelta;

typedef struct GpkHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t submesh_count;
    uint32_t material_count;
    uint32_t texture_count;
    uint32_t bone_count;
    uint32_t skin_bone_count;
    uint32_t chain_node_count;
    uint32_t collider_count;
    uint32_t shapekey_count;
    uint32_t morph_delta_count;
    uint32_t vertices_offset;
    uint32_t indices_offset;
    uint32_t submeshes_offset;
    uint32_t materials_offset;
    uint32_t textures_offset;
    uint32_t bones_offset;
    uint32_t skin_remap_offset;   /* uint16_t skin_to_bone[skin_bone_count] */
    uint32_t chain_nodes_offset;
    uint32_t colliders_offset;
    uint32_t shapekeys_offset;
    uint32_t morph_deltas_offset;
} GpkHeader;

#pragma pack(pop)

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(GpkVertex) == 76, "GpkVertex must be 76 bytes");
#endif

/* ============================================================================
 * Frontend Endfield v2 Full-Character Shader Exports (gilberta_ef2_shaders.c)
 * ============================================================================ */
const char *gilberta_fe_get_ef2_vert_glsl(void);
const char *gilberta_fe_get_ef2_frag_glsl(void);

#ifdef __cplusplus
}
#endif
