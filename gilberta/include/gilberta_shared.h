#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Gilberta (Arknights: Endfield) -> MHGU Recomp Native Vulkan Sidecar
 * Phase 0 PoC Shared Contract
 *   Frontend (Gemini)         : gilberta/frontend/gilberta_frontend.c
 *   Backend  (GPT-6.3-Astra)  : gilberta/backend/gilberta_backend.c
 * ============================================================================ */

#define GILBERTA_MAX_CANONICAL_BONES 64

/* Canonical humanoid skeleton slots assembled each frame from lurvyfia's rig */
typedef enum GilbertaCanonicalBone {
    GILB_BONE_ROOT         = 0,
    GILB_BONE_PELVIS       = 1,
    GILB_BONE_SPINE1       = 2,
    GILB_BONE_SPINE2_CHEST = 3,
    GILB_BONE_NECK         = 4,
    GILB_BONE_HEAD         = 5,
    GILB_BONE_CLAVICLE_L   = 6,
    GILB_BONE_UPPERARM_L   = 7,
    GILB_BONE_FOREARM_L    = 8,
    GILB_BONE_HAND_L       = 9,
    GILB_BONE_CLAVICLE_R   = 10,
    GILB_BONE_UPPERARM_R   = 11,
    GILB_BONE_FOREARM_R    = 12,
    GILB_BONE_HAND_R       = 13,
    GILB_BONE_THIGH_L      = 14,
    GILB_BONE_CALF_L       = 15,
    GILB_BONE_FOOT_L       = 16,
    GILB_BONE_TOE_L        = 17,
    GILB_BONE_THIGH_R      = 18,
    GILB_BONE_CALF_R       = 19,
    GILB_BONE_FOOT_R       = 20,
    GILB_BONE_TOE_R        = 21,
    GILB_BONE_WEAPON_R     = 22,
    GILB_BONE_WEAPON_BACK  = 23,
    GILB_BONE_COAT_TAIL_L  = 24,
    GILB_BONE_COAT_TAIL_R  = 25,
    GILB_BONE_HAIR_BACK    = 26,
    GILB_BONE_COUNT_USED   = 27
} GilbertaCanonicalBone;

typedef enum GilbertaRenderMode {
    GILBERTA_MODE_VANILLA        = 0, /* Pass-through vanilla MHGU mixed armor */
    GILBERTA_MODE_POC_MANNEQUIN  = 1, /* Phase 0: Endfield-proportioned NPR mannequin + weapon socket gizmos */
    GILBERTA_MODE_HYBRID_OVERLAY = 2  /* Debug overlay: keep vanilla armor visible + draw PoC rig on top */
} GilbertaRenderMode;

/* Interleaved 68-byte vertex format for Phase 0 Vulkan pipeline */
#pragma pack(push, 1)
typedef struct GilbertaPocVertex {
    float   pos[3];      /* location = 0: Rest-pose position in MHGU hunter model space (meters/game units) */
    float   normal[3];   /* location = 1: Smooth shading & outline extrusion normal */
    float   uv[2];       /* location = 2: Procedural / SDF / flow UV */
    float   color[4];    /* location = 3: RGB base albedo, A = sub-part tag (0.2=skin, 0.4=hair, 0.6=cloth, 0.8=vfx, 1.0=socket_gizmo) */
    uint8_t joints[4];   /* location = 4: Indices into GilbertaGpuBoneUbo.bones[0..63] */
    float   weights[4];  /* location = 5: Normalized skinning weights (sum == 1.0) */
} GilbertaPocVertex;
#pragma pack(pop)

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(GilbertaPocVertex) == 68, "GilbertaPocVertex must be 68 bytes");
#endif

/* std140 GPU Uniform Buffer (set = 0, binding = 0) */
typedef struct GilbertaGpuSceneUbo {
    float view_proj[16];     /* Column-major clip = view_proj * world_pos */
    float world_root[16];    /* Column-major fallback model->world transform */
    float camera_pos[4];     /* xyz = camera world pos, w = elapsed_time_sec */
    float light_dir[4];      /* xyz = normalized direction TO main light, w = scene_light_weight (0..1) */
    float head_right[4];     /* xyz = Head bone +X world vector, w = mirror_sign (-1 or +1) */
    float head_forward[4];   /* xyz = Head bone +Z world vector, w = sdf_softness */
    float npr_params0[4];    /* x = shadow_lut_strength, y = rim_intensity, z = outline_width, w = coat_vfx_intensity */
    float npr_params1[4];    /* xyz = outline_color_rgb, w = scale_override */
    float npr_params2[4];    /* x = y_offset, y = active_bone_mask_or_count, z = skinning_enabled (1/0), w = pass_is_outline (1/0) */
    float valor_vfx[4];      /* x = skirt_lattice, y = body_contour_alpha, z = body_contour_phase, w = valor_active */
    float scene_key_color[4];/* xyz = host map sun/key tint multiplier, w = scene_key_weight (0..1) */
    float scene_sky_color[4];/* xyz = host map SH sky ambient tint,     w = scene_sky_weight (0..1) */
    float gu_params[4];      /* x = GU lighting, y = valid SH weight */
    float gu_sh[7][4];       /* GU ambient light in world space */
    float shadow_vp[16];     /* Column-major MHGU light view-proj from shadow pass */
    float shadow_params[4];  /* x = strength, y = bias, z = pcf_texels, w = z_sign (+1 std, -1 revZ, 0 off) */
    float bloom_params[4];   /* x = inner_intensity, y = threshold, z = halo_radius_cm, w = halo_intensity */
    float bloom_color[4];    /* rgb = bloom/halo tint, w = pass_mode (0=main, 1=outline, 2=bloom_halo) */
} GilbertaGpuSceneUbo;

/* std140 GPU Bone Palette UBO (set = 0, binding = 1) */
typedef struct GilbertaGpuBoneUbo {
    /* Column-major 4x4 skinning matrices transforming rest-pose vertex -> world space
     * (or view space if view_proj is proj-only; backend keeps view_proj & bones in matching space). */
    float bones[GILBERTA_MAX_CANONICAL_BONES][16];
} GilbertaGpuBoneUbo;

/* Live user-tunable settings owned by Frontend UI and consumed by Backend & Shaders */
typedef struct GilbertaFrontendParams {
    bool  enabled;
    int   render_mode;                  /* GilbertaRenderMode */
    bool  hide_vanilla_armor;           /* Suppress lurvyfia's 5 mixed-set armor pieces + vanilla head */
    bool  local_player_only;            /* Filter draws by LOCAL_PLAYER world coords in Hunt/Hub (always allow UI 3D preview) */
    float local_player_match_radius;    /* Match tolerance in game world units (default 35.0f cm / game units) */

    /* Strict Endfield body proportion & weapon socket alignment ("优先保持洁尔佩塔原版终末地头身比例") */
    bool  keep_endfield_proportions;    /* True: never stretch Gilberta limbs to vanilla hunter proportions */
    bool  remap_weapon_sockets;         /* True: snap MHGU weapon draw calls to Gilberta's true hand/back sockets */
    float character_scale;              /* Global uniform scale multiplier (default 1.0f) */
    float character_y_offset;           /* Vertical ground contact fine-tune */
    float weapon_hand_r_offset[3];      /* Fine-tune XYZ offset for right-hand weapon grip */
    float weapon_hand_l_offset[3];      /* Fine-tune XYZ offset for left-hand weapon/shield grip */
    float weapon_back_offset[3];        /* Fine-tune XYZ offset for sheathed back weapon */

    /* Endfield Style v2 NPR Lighting & Outline Parameters */
    float light_azimuth_deg;
    float light_elevation_deg;
    float auto_scene_light_weight;      /* 0 = manual studio light, 1 = auto scene light */
    float sdf_softness;                 /* Terminator smoothness (0.01 .. 0.35) */
    float shadow_lut_strength;          /* Endfield warm/cool subsurface LUT tint strength */
    float rim_intensity;                /* Stylized Fresnel rim light intensity */
    float outline_width;                /* FOV-compensated NPR outline thickness */
    float outline_color[3];             /* Colored NPR linework tint */
    float coat_vfx_intensity;           /* Animated Arts/Originium coat flow glow */

    /* Physics & Facial Expression controls (Phase 3/4: PBD Cloth + 52 ARKit ShapeKeys) */
    float physics_wind_strength;
    float physics_damping;
    bool  show_debug_window;
    bool  physics_enabled;
    float physics_gravity_scale;
    float physics_stiffness_scale;
    bool  expressions_enabled;
    bool  auto_blink_enabled;
    int   expression_preset;            /* 0=Neutral, 1=Gentle Smile, 2=Battle Focus, 3=Surprised, 4=Wink, 5=Happy */
    float expression_intensity;

    /* Step 2-5 Partitioned Cloth Physics & Collider Debug Controls */
    float physics_inertia_scale;        /* Root linear/angular inertia scale (0..1.5, default 0.45) */
    float physics_coat_left_stiffness;  /* Left red-black soft coat panel stiffness multiplier */
    float physics_coat_right_stiffness; /* Right armored semi-rigid long panel stiffness multiplier */
    float physics_coat_back_stiffness;  /* Rear coat tails / ribbons stiffness multiplier */
    float physics_hair_stiffness;       /* Hair / twin-tails stiffness multiplier */
    float physics_max_coat_angle_deg;   /* Hard upper cap on coat lift angle from vertical/FK (deg) */
    bool  physics_colliders_enabled;    /* Toggle pelvis + L/R thigh + L/R shin capsule projection */
    bool  physics_coat_enabled;         /* Toggle coat panel chains */
    bool  physics_hair_enabled;         /* Toggle hair / tail / ear chains */
    bool  physics_sleeves_enabled;      /* Toggle sleeve chains */
    bool  physics_lateral_seams_enabled;/* Toggle same-panel lateral distance constraints */
    float physics_collider_radius_scale;/* Live multiplier for body/leg capsule radii (0.5..1.8, default 1.05) */
    bool  physics_debug_draw_colliders; /* Draw 2D-projected 3D wireframe of pelvis/thigh/shin capsules */
    bool  physics_debug_draw_chains;    /* Draw 2D-projected 3D wireframe of coat/iron/hair physics chains */
    bool  physics_use_native_ctc;       /* Prefer Capcom native 198/helm.arc 139-bone CTC+CCL when present */
    bool  gu_lighting;                  /* GU map lighting over the full GPK mesh */
    bool  wardrobe_strict_native_ctc;   /* Wardrobe mode: require Gilberta Native CTC mesh to activate EF2 & Valor VFX */
    /* Anime Toon inspired additions: Scene Shadow Map + Character Bloom/Halo */
    bool  scene_shadow_enabled;         /* Sample MHGU live shadow map on Gilberta */
    float scene_shadow_strength;        /* Shadow darkening strength (0..1, default 0.38) */
    float scene_shadow_softness;        /* 5-tap PCF radius in texels (0.5..3.5, default 1.5) */
    float scene_shadow_bias;            /* Depth bias (0.0005..0.015, default 0.0025) */
    bool  char_bloom_enabled;           /* Enable character highlight bloom + outer halo shell */
    float char_bloom_intensity;         /* Internal highlight/emissive bloom lift (0..2.0, default 0.55) */
    float char_bloom_threshold;         /* Luminance threshold (0.20..1.00, default 0.65) */
    float char_bloom_halo_intensity;    /* Outer silhouette additive halo intensity (0..1.5, default 0.42) */
    float char_bloom_halo_radius;       /* Outer halo shell push in cm (0.2..4.0, default 1.35) */
    float char_bloom_color[3];          /* Bloom/halo tint RGB (default 1.00, 0.78, 0.52) */
} GilbertaFrontendParams;

/* Frame-by-frame backend diagnostics displayed in Frontend ImGui Studio */
typedef struct GilbertaFrameTelemetry {
    uint64_t vk_frame_index;
    bool     module_initialized;
    bool     vk_hooks_active;
    bool     vk_pipeline_valid;
    bool     guest_memory_mapped;
    bool     local_player_found;
    bool     in_ui_preview_pass;

    float    local_player_world_pos[3];
    float    matched_draw_root_pos[3];

    /* Per-piece hit bitmask for lurvyfia's mixed set:
     * bit0=198/helm, bit1=390/body, bit2=390/arm, bit3=390/wst, bit4=223/leg, bit5=base_head_or_weapon */
    uint32_t matched_piece_mask;
    uint32_t matched_draws_frame;
    uint32_t suppressed_draws_frame;
    uint32_t injected_draws_frame;
    uint32_t weapon_remapped_draws_frame;

    uint32_t resolved_canonical_bones;  /* Count of canonical bones populated from live CBs */
    uint32_t color_attachment_format;   /* VkFormat of target pass */
    uint32_t depth_attachment_format;   /* VkFormat of depth attachment */
    uint32_t msaa_samples;              /* VkSampleCountFlagBits */
    float    backend_cpu_ms;            /* Per-frame hook & bridge overhead in ms */

    /* Live world positions of key joints for visual & numeric verification */
    float    pelvis_world_pos[3];
    float    head_world_pos[3];
    float    hand_r_world_pos[3];
    float    weapon_delta_pos[3];

    char     status_text[160];

    /* Phase 3 telemetry */
    uint32_t active_chain_nodes;
    uint32_t native_ctc_bones_active;
    uint32_t active_shapekeys;
    float    physics_step_ms;

    /* Live physics scale & lower-body capsule diagnostics */
    float    character_height_cm;
    float    effective_gravity_cm_s2;
    float    hip_capsule_center[3];
    float    hip_capsule_radius;
    float    thigh_l_capsule_center[3];
    float    thigh_l_capsule_radius;
    float    thigh_r_capsule_center[3];
    float    thigh_r_capsule_radius;
    float    weapon_grip[2];  /* Smoothed R/L finger closure, 0..1 */
    char     weapon_reject[16];
    float    frame_ms[2];    /* Host frame interval, pass-through / lossless */
    float    frame_p95_ms[2];
    bool     wardrobe_skin_active;      /* True while local Gilberta Native CTC skin is actively rendered */
    uint32_t valor_nro_bridge_flags;    /* Live bitmask written to top-level gilberta_valor_vfx.nro */
    bool     scene_shadow_active;       /* True when live MHGU shadow map + light VP are bound */
    uint32_t scene_shadow_format;       /* VkFormat of captured MHGU shadow map */
} GilbertaFrameTelemetry;

/* Host x64 cimgui function pointer table resolved from mhgurecomp.exe exports.
 * Note on Windows x64 ABI: ImVec2 (8 bytes) fits in a 64-bit integer register (uint64_t),
 * ImVec4 (16 bytes) is passed by const/mutable pointer in Microsoft x64 ABI. */
typedef struct GilbertaImVec2 { float x, y; } GilbertaImVec2;
typedef struct GilbertaImVec4 { float x, y, z, w; } GilbertaImVec4;

typedef struct GilbertaImGuiApi {
    bool (*igBegin)(const char *name, bool *p_open, int flags);
    void (*igEnd)(void);
    void (*igSetNextWindowSize)(GilbertaImVec2 size, int cond);
    void (*igSetNextWindowBgAlpha)(float alpha);
    void (*igText)(const char *fmt, ...);
    void (*igTextColored)(GilbertaImVec4 col, const char *fmt, ...);
    void (*igSeparator)(void);
    void (*igSameLine)(float offset_from_start_x, float spacing);
    bool (*igCheckbox)(const char *label, bool *v);
    bool (*igSliderFloat)(const char *label, float *v, float v_min, float v_max, const char *format, int flags);
    bool (*igSliderFloat3)(const char *label, float v[3], float v_min, float v_max, const char *format, int flags);
    bool (*igColorEdit3)(const char *label, float col[3], int flags);
    bool (*igButton)(const char *label, GilbertaImVec2 size);
    bool (*igCombo_Str_arr)(const char *label, int *current_item, const char *const items[], int items_count, int popup_max_height_in_items);
    bool (*igCollapsingHeader_TreeNodeFlags)(const char *label, int flags);
    void *(*igGetBackgroundDrawList_Nil)(void);
    void (*ImDrawList_AddLine)(void *self, GilbertaImVec2 p1, GilbertaImVec2 p2, uint32_t col, float thickness);
    void (*ImDrawList_AddCircle)(void *self, GilbertaImVec2 center, float radius, uint32_t col, int num_segments, float thickness);
    void (*ImDrawList_AddCircleFilled)(void *self, GilbertaImVec2 center, float radius, uint32_t col, int num_segments);
} GilbertaImGuiApi;

/* ============================================================================
 * Frontend Functions (implemented in gilberta/frontend/gilberta_frontend.c)
 * ============================================================================ */
void        gilberta_fe_init_defaults(GilbertaFrontendParams *out_params);
const char *gilberta_fe_get_poc_vert_glsl(void);
const char *gilberta_fe_get_poc_frag_glsl(void);

/* Builds the articulated Endfield-proportioned Phase 0 PoC humanoid mannequin + weapon socket gizmos.
 * Returned buffers are static/heap-owned by Frontend and valid for the lifetime of the DLL. */
bool        gilberta_fe_get_poc_mesh(const GilbertaPocVertex **out_verts,
                                     uint32_t *out_vert_count,
                                     const uint32_t **out_indices,
                                     uint32_t *out_index_count);

/* Populates Endfield lighting, Face SDF axes, and NPR uniforms in scene_ubo from live params + head matrix */
void        gilberta_fe_fill_npr_uniforms(const GilbertaFrontendParams *params,
                                          float elapsed_time_sec,
                                          const float head_world_mat[16],
                                          const float scene_dominant_light_dir[3],
                                          float scene_light_confidence,
                                          bool is_outline_pass,
                                          GilbertaGpuSceneUbo *inout_scene_ubo);

/* Renders the in-game "Gilberta Endfield Studio (Phase 0 PoC)" panel via host cimgui */
void        gilberta_fe_render_imgui(const GilbertaImGuiApi *ig,
                                     GilbertaFrontendParams *params,
                                     const GilbertaFrameTelemetry *telemetry);

/* ============================================================================
 * Backend Functions (implemented in gilberta/backend/gilberta_backend.c)
 * ============================================================================ */
#ifdef GILBERTA_BACKEND
#define GILBERTA_API __declspec(dllexport)
#else
#define GILBERTA_API
#endif
GILBERTA_API GilbertaFrontendParams       *gilberta_be_get_params_mut(void);
GILBERTA_API const GilbertaFrameTelemetry *gilberta_be_get_telemetry(void);
GILBERTA_API void                          gilberta_be_request_pipeline_rebuild(void);
GILBERTA_API void                          gilberta_be_reset_defaults(void);
GILBERTA_API void                          gilberta_be_valor_trigger_test(int which);

struct ValorLsParams;
struct ValorLsRuntime;
struct ValorVfxContext;
struct GilbertaVoiceParams;
struct GilbertaVoiceTelemetry;
GILBERTA_API struct ValorLsParams         *gilberta_be_get_valor_params_mut(void);
GILBERTA_API struct ValorLsRuntime        *gilberta_be_get_valor_runtime_mut(void);
GILBERTA_API const struct ValorVfxContext *gilberta_be_get_valor_vfx(void);
GILBERTA_API struct GilbertaVoiceParams   *gilberta_be_get_voice_params_mut(void);
GILBERTA_API void                          gilberta_be_voice_mark_dirty(void);
GILBERTA_API void                          gilberta_be_voice_play_preview(int category_or_neg1);
GILBERTA_API void                          gilberta_be_voice_get_telemetry(struct GilbertaVoiceTelemetry *out);

#ifdef __cplusplus
}
#endif
