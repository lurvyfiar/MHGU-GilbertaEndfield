#include "gilberta_shared.h"
#include "gilberta_voice.h"
#include "valor_ls_vfx.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ============================================================================
 * 1. Default Endfield v2 Parameters (Gilberta Preset)
 * ============================================================================ */
void gilberta_fe_init_defaults(GilbertaFrontendParams *p) {
    if (!p) return;
    memset(p, 0, sizeof(*p));

    p->enabled                   = true;
    p->render_mode               = GILBERTA_MODE_POC_MANNEQUIN;
    p->hide_vanilla_armor        = true;
    p->local_player_only         = true;
    p->local_player_match_radius = 160.0f; /* 160 cm root match tolerance (covers knockdown/dive/roll offsets) */

    /* User-locked spec: strictly preserve Gilberta's Endfield proportions + snap weapon sockets */
    p->keep_endfield_proportions = true;
    p->remap_weapon_sockets      = true;
    p->character_scale           = 1.0f;
    p->character_y_offset        = 0.0f;
    p->weapon_hand_r_offset[0]   = 0.0f;
    p->weapon_hand_r_offset[1]   = 0.0f;
    p->weapon_hand_r_offset[2]   = 0.0f;
    p->weapon_hand_l_offset[0]   = 0.0f;
    p->weapon_hand_l_offset[1]   = 0.0f;
    p->weapon_hand_l_offset[2]   = 0.0f;
    p->weapon_back_offset[0]     = 0.0f;
    p->weapon_back_offset[1]     = 0.0f;
    p->weapon_back_offset[2]     = -3.5f;

    /* Match GU by default. Keep the studio preset available in F9. */
    p->gu_lighting               = true;
    p->light_azimuth_deg         = 32.0f;
    p->light_elevation_deg       = 44.0f;
    p->auto_scene_light_weight   = 1.0f;
    p->sdf_softness              = 0.115f;
    p->shadow_lut_strength       = 0.62f;
    p->rim_intensity             = 0.24f;
    p->outline_width             = 0.20f; /* cm in MHGU units, FOV-scaled in vertex shader */
    p->outline_color[0]          = 0.20f; /* Subtle charcoal-plum Endfield Studio linework */
    p->outline_color[1]          = 0.14f;
    p->outline_color[2]          = 0.16f;
    p->coat_vfx_intensity        = 0.78f;

    p->physics_wind_strength        = 0.15f;
    p->physics_damping              = 0.65f;
    p->show_debug_window            = false;
    p->physics_enabled              = true;
    p->physics_gravity_scale        = 1.15f; /* ~1127 cm/s^2 (~6.0x 189cm height/s^2) natural vertical drape */
    p->physics_stiffness_scale      = 1.00f;
    p->expressions_enabled          = true;
    p->auto_blink_enabled           = true;
    p->expression_preset            = 0; /* 0 = Auto / Neutral */
    p->expression_intensity         = 1.00f;

    /* Partitioned XPBD Cloth Defaults (gravity-driven drape + priority leg clearance) */
    p->physics_inertia_scale        = 0.55f;
    p->physics_coat_left_stiffness  = 1.00f;
    p->physics_coat_right_stiffness = 1.20f;
    p->physics_coat_back_stiffness  = 1.00f;
    p->physics_hair_stiffness       = 0.90f;
    p->physics_max_coat_angle_deg   = 70.0f;
    p->physics_colliders_enabled    = true;
    p->physics_coat_enabled         = true;
    p->physics_hair_enabled         = true;
    p->physics_sleeves_enabled      = true;
    p->physics_lateral_seams_enabled = true;
    p->physics_collider_radius_scale = 1.05f;
    p->physics_debug_draw_colliders  = false;
    p->physics_debug_draw_chains     = false;
    p->physics_use_native_ctc        = true;
    p->wardrobe_strict_native_ctc    = true;
    p->scene_shadow_enabled          = true;
    p->scene_shadow_strength         = 0.38f;
    p->scene_shadow_softness         = 1.50f;
    p->scene_shadow_bias             = 0.0025f;
    p->char_bloom_enabled            = true;
    p->char_bloom_intensity          = 0.55f;
    p->char_bloom_threshold          = 0.65f;
    p->char_bloom_halo_intensity     = 0.42f;
    p->char_bloom_halo_radius        = 1.35f;
    p->char_bloom_color[0]           = 1.00f;
    p->char_bloom_color[1]           = 0.78f;
    p->char_bloom_color[2]           = 0.52f;
}

/* ============================================================================
 * 2. Vulkan GLSL 4.60 Shaders (Endfield v2 NPR + Face SDF + Inverted-Hull Outline)
 * ============================================================================ */
static const char *k_poc_vert_glsl =
    "#version 460\n"
    "layout(std140, set = 0, binding = 0) uniform SceneUBO {\n"
    "    mat4 u_view_proj;\n"
    "    mat4 u_world_root;\n"
    "    vec4 u_camera_pos;   // xyz = cam_pos, w = time_sec\n"
    "    vec4 u_light_dir;    // xyz = to_light, w = light_weight\n"
    "    vec4 u_head_right;   // xyz = head +X, w = mirror_sign\n"
    "    vec4 u_head_forward; // xyz = head +Z, w = sdf_softness\n"
    "    vec4 u_npr0;         // x = lut_str, y = rim_int, z = outline_w, w = vfx_int\n"
    "    vec4 u_npr1;         // xyz = outline_col, w = scale_override\n"
    "    vec4 u_npr2;         // x = y_offset, y = bone_count, z = skin_on, w = is_outline\n"
    "};\n"
    "layout(std140, set = 0, binding = 1) uniform BoneUBO {\n"
    "    mat4 u_bones[64];\n"
    "};\n"
    "layout(location = 0) in vec3 a_pos;\n"
    "layout(location = 1) in vec3 a_normal;\n"
    "layout(location = 2) in vec2 a_uv;\n"
    "layout(location = 3) in vec4 a_color;\n"
    "layout(location = 4) in uvec4 a_joints;\n"
    "layout(location = 5) in vec4 a_weights;\n"
    "\n"
    "layout(location = 0) out vec3 v_world_pos;\n"
    "layout(location = 1) out vec3 v_world_nrm;\n"
    "layout(location = 2) out vec2 v_uv;\n"
    "layout(location = 3) out vec4 v_color;\n"
    "\n"
    "void main() {\n"
    "    bool is_outline = (u_npr2.w > 0.5);\n"
    "    // Collapse unlit weapon-socket gizmos during the back-face outline pass\n"
    "    if (is_outline && a_color.a > 0.92) {\n"
    "        gl_Position = vec4(0.0, 0.0, 0.0, 1.0);\n"
    "        v_world_pos = vec3(0.0);\n"
    "        v_world_nrm = vec3(0.0, 1.0, 0.0);\n"
    "        v_uv = a_uv;\n"
    "        v_color = a_color;\n"
    "        return;\n"
    "    }\n"
    "\n"
    "    // Scale around ground plane (Y = -105.0 cm in MHGU hunter model space)\n"
    "    float sc = max(u_npr1.w, 0.1);\n"
    "    vec3 local_p = a_pos;\n"
    "    local_p.x *= sc;\n"
    "    local_p.z *= sc;\n"
    "    local_p.y = (local_p.y + 105.0) * sc - 105.0 + u_npr2.x;\n"
    "\n"
    "    mat4 skin_mat = u_world_root;\n"
    "    if (u_npr2.z > 0.5) {\n"
    "        float wsum = a_weights.x + a_weights.y + a_weights.z + a_weights.w;\n"
    "        if (wsum > 0.001) {\n"
    "            vec4 nw = a_weights / wsum;\n"
    "            skin_mat = nw.x * u_bones[min(a_joints.x, 63u)]\n"
    "                     + nw.y * u_bones[min(a_joints.y, 63u)]\n"
    "                     + nw.z * u_bones[min(a_joints.z, 63u)]\n"
    "                     + nw.w * u_bones[min(a_joints.w, 63u)];\n"
    "        }\n"
    "    }\n"
    "\n"
    "    vec4 wp = skin_mat * vec4(local_p, 1.0);\n"
    "    vec3 wn = normalize(mat3(skin_mat) * a_normal);\n"
    "\n"
    "    if (is_outline) {\n"
    "        vec4 base_clip = u_view_proj * wp;\n"
    "        // Distance-adaptive anime linework so close-ups and hunts stay crisp\n"
    "        float dist_scale = clamp(abs(base_clip.w) * 0.0032, 0.45, 2.60);\n"
    "        float mat_scale  = (a_color.a < 0.30) ? 0.65 : 1.0; // Finer outline on face/skin\n"
    "        wp.xyz += wn * (u_npr0.z * dist_scale * mat_scale);\n"
    "    }\n"
    "\n"
    "    v_world_pos = wp.xyz;\n"
    "    v_world_nrm = wn;\n"
    "    v_uv        = a_uv;\n"
    "    v_color     = a_color;\n"
    "    gl_Position = u_view_proj * wp;\n"
    "}\n";

static const char *k_poc_frag_glsl =
    "#version 460\n"
    "layout(std140, set = 0, binding = 0) uniform SceneUBO {\n"
    "    mat4 u_view_proj;\n"
    "    mat4 u_world_root;\n"
    "    vec4 u_camera_pos;\n"
    "    vec4 u_light_dir;\n"
    "    vec4 u_head_right;\n"
    "    vec4 u_head_forward;\n"
    "    vec4 u_npr0; // x = lut_str, y = rim_int, z = outline_w, w = vfx_int\n"
    "    vec4 u_npr1; // xyz = outline_col, w = scale_override\n"
    "    vec4 u_npr2; // x = y_offset, y = bone_count, z = skin_on, w = is_outline\n"
    "};\n"
    "layout(location = 0) in vec3 v_world_pos;\n"
    "layout(location = 1) in vec3 v_world_nrm;\n"
    "layout(location = 2) in vec2 v_uv;\n"
    "layout(location = 3) in vec4 v_color;\n"
    "layout(constant_id = 0) const float scene_gain = 1.0;\n"
    "layout(location = 0) out vec4 frag_color;\n"
    "\n"
    "// Endfield warm-coral subsurface terminator & cool-plum shadow LUT curve\n"
    "vec3 eval_endfield_skin_lut(vec3 albedo, float ndl, float soft, float lut_str) {\n"
    "    float lit = smoothstep(-soft, soft, ndl);\n"
    "    float band = smoothstep(-soft * 2.2, 0.0, ndl) * (1.0 - smoothstep(0.0, soft * 1.8, ndl));\n"
    "    vec3 shadow_col = albedo * vec3(0.76, 0.62, 0.68);\n"
    "    vec3 sss_band   = albedo * vec3(1.12, 0.72, 0.66);\n"
    "    vec3 shaded     = mix(shadow_col, albedo * 1.03, lit) + sss_band * (band * 0.28 * lut_str);\n"
    "    return mix(albedo * (0.65 + 0.35 * lit), shaded, lut_str);\n"
    "}\n"
    "\n"
    "void main() {\n"
    "    float tag = v_color.a;\n"
    "    // 1. Colored NPR Outline Pass (matches Gilberta EF_Outline_NPR albedo-tinted ink)\n"
    "    if (u_npr2.w > 0.5) {\n"
    "        vec3 ink = mix(v_color.rgb * 0.30, u_npr1.rgb, 0.62);\n"
    "        frag_color = vec4(ink * scene_gain, 1.0);\n"
    "        return;\n"
    "    }\n"
    "    // 2. Unlit Weapon Socket Alignment Gizmo (RGB XYZ axes)\n"
    "    if (tag > 0.92) {\n"
    "        frag_color = vec4(v_color.rgb * scene_gain, 1.0);\n"
    "        return;\n"
    "    }\n"
    "\n"
    "    vec3 N = normalize(v_world_nrm);\n"
    "    vec3 L = normalize(u_light_dir.xyz);\n"
    "    vec3 V = normalize(u_camera_pos.xyz - v_world_pos);\n"
    "    vec3 H = normalize(L + V);\n"
    "    float soft = max(u_head_forward.w, 0.01);\n"
    "    float ndl  = dot(N, L);\n"
    "    vec3 base  = v_color.rgb;\n"
    "    vec3 col   = base;\n"
    "\n"
    "    if (tag < 0.30) {\n"
    "        // Skin & Endfield 2D Face SDF Shading (ported from endfield_npr_face_sdf.lua)\n"
    "        vec3 hr = normalize(u_head_right.xyz);\n"
    "        vec3 hf = normalize(u_head_forward.xyz);\n"
    "        vec2 lp = normalize(vec2(dot(L, hr), dot(L, hf)) + vec2(1e-5));\n"
    "        // Analytic cheek/nose SDF proxy along head azimuth v_uv.x in [-1..1]\n"
    "        float face_u = v_uv.x * 2.0 - 1.0;\n"
    "        float sdf_term = lp.y * 0.65 + lp.x * face_u * 0.75 - abs(face_u) * 0.12;\n"
    "        float eff_ndl = mix(ndl, sdf_term, u_light_dir.w * step(0.5, v_uv.y));\n"
    "        col = eval_endfield_skin_lut(base, eff_ndl, soft, u_npr0.x);\n"
    "    } else if (tag < 0.50) {\n"
    "        // Gilberta Anisotropic Ginger-Coral Hair & Vulpo Tail Dual-Highlight\n"
    "        float lit = smoothstep(-soft * 1.4, soft * 1.4, ndl);\n"
    "        vec3 shadow_h = base * vec3(0.66, 0.48, 0.56);\n"
    "        col = mix(shadow_h, base * 1.05, lit);\n"
    "        // Kajiya-Kay shifted tangent highlight bands\n"
    "        vec3 T = normalize(cross(N, vec3(0.0, 1.0, 0.0)) + vec3(1e-4));\n"
    "        vec3 B = normalize(cross(N, T));\n"
    "        float bdh1 = dot(B, normalize(H + B * 0.18));\n"
    "        float bdh2 = dot(B, normalize(H - B * 0.08));\n"
    "        float spec1 = pow(max(sqrt(max(1.0 - bdh1 * bdh1, 0.0)), 0.0), 48.0);\n"
    "        float spec2 = pow(max(sqrt(max(1.0 - bdh2 * bdh2, 0.0)), 0.0), 18.0);\n"
    "        col += (vec3(1.0, 0.88, 0.82) * spec1 * 0.42 + base * vec3(1.3, 0.9, 0.8) * spec2 * 0.22) * lit;\n"
    "    } else if (tag < 0.70) {\n"
    "        // Endfield Messenger Tailcoat Hybrid PBR-NPR Cloth\n"
    "        float lit = smoothstep(-soft, soft * 1.2, ndl);\n"
    "        vec3 cloth_sh = base * vec3(0.58, 0.56, 0.68);\n"
    "        col = mix(cloth_sh, base, lit);\n"
    "        float spec = pow(max(dot(N, H), 0.0), 28.0) * lit;\n"
    "        // Subtle iridescent cyan-gold sheen on coat folds\n"
    "        vec3 irid = mix(vec3(0.95, 0.75, 0.55), vec3(0.55, 0.88, 0.98), clamp(dot(N, V), 0.0, 1.0));\n"
    "        col += irid * spec * 0.26;\n"
    "    } else {\n"
    "        // Animated Originium / Arts Flow VFX Trim along Coat Hem\n"
    "        float t = u_camera_pos.w;\n"
    "        float wave1 = sin(v_uv.x * 18.8495 + t * 3.4) * 0.5 + 0.5;\n"
    "        float wave2 = cos(v_uv.y * 12.5663 - t * 2.3 + wave1 * 2.1) * 0.5 + 0.5;\n"
    "        float pulse = pow(wave1 * 0.6 + wave2 * 0.4, 1.8);\n"
    "        vec3 glow = mix(vec3(1.00, 0.46, 0.36), vec3(1.00, 0.86, 0.52), wave2);\n"
    "        col = base * 0.45 + glow * (0.65 + 0.75 * pulse) * u_npr0.w;\n"
    "    }\n"
    "\n"
    "    // Stylized Endfield Fresnel Rim Light (attenuated on unlit side)\n"
    "    float ndv = clamp(dot(N, V), 0.0, 1.0);\n"
    "    float rim = smoothstep(0.58, 0.88, 1.0 - ndv) * smoothstep(-0.25, 0.35, ndl);\n"
    "    col += vec3(1.00, 0.86, 0.80) * (rim * u_npr0.y * 0.45);\n"
    "\n"
    "    frag_color = vec4(clamp(col, 0.0, 1.0) * scene_gain, 1.0);\n"
    "}\n";

const char *gilberta_fe_get_poc_vert_glsl(void) { return k_poc_vert_glsl; }
const char *gilberta_fe_get_poc_frag_glsl(void) { return k_poc_frag_glsl; }

/* ============================================================================
 * 3. Procedural Endfield-Proportioned Gilberta PoC Mannequin + Socket Gizmos
 *    Coordinate space verified from MHGU female .mod v212 AABBs:
 *      Origin (0, 0, 0) = Pelvis, Ground = Y -105.0 cm, +Y = Up, +Z = Forward,
 *      Arms in T-pose along +-X at Y = +36.5 cm.
 * ============================================================================ */
typedef struct MeshBuilder {
    GilbertaPocVertex *verts;
    uint32_t           v_count;
    uint32_t           v_cap;
    uint32_t          *indices;
    uint32_t           i_count;
    uint32_t           i_cap;
} MeshBuilder;

static void mb_reserve(MeshBuilder *mb, uint32_t add_v, uint32_t add_i) {
    if (mb->v_count + add_v > mb->v_cap) {
        uint32_t ncap = mb->v_cap ? mb->v_cap * 2 : 2048;
        while (ncap < mb->v_count + add_v) ncap *= 2;
        mb->verts = (GilbertaPocVertex *)realloc(mb->verts, ncap * sizeof(GilbertaPocVertex));
        mb->v_cap = ncap;
    }
    if (mb->i_count + add_i > mb->i_cap) {
        uint32_t ncap = mb->i_cap ? mb->i_cap * 2 : 6144;
        while (ncap < mb->i_count + add_i) ncap *= 2;
        mb->indices = (uint32_t *)realloc(mb->indices, ncap * sizeof(uint32_t));
        mb->i_cap = ncap;
    }
}

static void vec3_sub(const float a[3], const float b[3], float out[3]) {
    out[0] = a[0] - b[0]; out[1] = a[1] - b[1]; out[2] = a[2] - b[2];
}

static void vec3_cross(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static void vec3_norm(float v[3]) {
    float len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 1e-6f) { v[0] /= len; v[1] /= len; v[2] /= len; }
    else { v[0] = 0.0f; v[1] = 1.0f; v[2] = 0.0f; }
}

/* Adds a smooth-normal tapered limb/torso loft between p0 (radius rx0, rz0) and p1 (rx1, rz1)
 * with linear blend skinning from bone0 -> bone1 along the segment! */
static void mb_add_tapered_segment(MeshBuilder *mb,
                                   const float p0[3], float rx0, float rz0, uint8_t bone0,
                                   const float p1[3], float rx1, float rz1, uint8_t bone1,
                                   const float rgba[4], float uv_y_flag,
                                   uint32_t slices, uint32_t stacks) {
    float axis[3];
    vec3_sub(p1, p0, axis);
    vec3_norm(axis);

    float ref[3] = { 0.0f, 0.0f, 1.0f };
    if (fabsf(axis[2]) > 0.90f) { ref[0] = 0.0f; ref[1] = 1.0f; ref[2] = 0.0f; }
    float side[3], fwd[3];
    vec3_cross(axis, ref, side);
    vec3_norm(side);
    vec3_cross(side, axis, fwd);
    vec3_norm(fwd);

    uint32_t ring_stride = slices + 1;
    uint32_t total_v = (stacks + 3) * ring_stride;
    uint32_t total_i = (stacks + 2) * slices * 6;
    mb_reserve(mb, total_v, total_i);

    uint32_t base_v = mb->v_count;
    for (uint32_t st = 0; st <= stacks + 2; ++st) {
        /* st=0: bottom cap center, st=1..stacks+1: body rings, st=stacks+2: top cap center */
        float t = 0.0f;
        float cap_scale = 1.0f;
        float n_axis_bias = 0.0f;
        if (st == 0) {
            t = 0.0f; cap_scale = 0.05f; n_axis_bias = -1.0f;
        } else if (st == stacks + 2) {
            t = 1.0f; cap_scale = 0.05f; n_axis_bias = 1.0f;
        } else {
            t = (float)(st - 1) / (float)stacks;
        }

        float cx = p0[0] + (p1[0] - p0[0]) * t;
        float cy = p0[1] + (p1[1] - p0[1]) * t;
        float cz = p0[2] + (p1[2] - p0[2]) * t;
        float rx = (rx0 + (rx1 - rx0) * t) * cap_scale;
        float rz = (rz0 + (rz1 - rz0) * t) * cap_scale;

        float w1 = (bone0 == bone1) ? 0.0f : t;
        float w0 = 1.0f - w1;

        for (uint32_t sl = 0; sl <= slices; ++sl) {
            float u = (float)sl / (float)slices;
            float ang = u * 2.0f * (float)M_PI;
            float ca = cosf(ang), sa = sinf(ang);

            GilbertaPocVertex *v = &mb->verts[mb->v_count++];
            v->pos[0] = cx + side[0] * (ca * rx) + fwd[0] * (sa * rz);
            v->pos[1] = cy + side[1] * (ca * rx) + fwd[1] * (sa * rz);
            v->pos[2] = cz + side[2] * (ca * rx) + fwd[2] * (sa * rz);

            float nx = side[0] * (ca / fmaxf(rx, 0.1f)) + fwd[0] * (sa / fmaxf(rz, 0.1f)) + axis[0] * n_axis_bias;
            float ny = side[1] * (ca / fmaxf(rx, 0.1f)) + fwd[1] * (sa / fmaxf(rz, 0.1f)) + axis[1] * n_axis_bias;
            float nz = side[2] * (ca / fmaxf(rx, 0.1f)) + fwd[2] * (sa / fmaxf(rz, 0.1f)) + axis[2] * n_axis_bias;
            v->normal[0] = nx; v->normal[1] = ny; v->normal[2] = nz;
            vec3_norm(v->normal);

            v->uv[0] = u;
            v->uv[1] = (uv_y_flag >= 0.0f) ? uv_y_flag : t;
            memcpy(v->color, rgba, sizeof(float) * 4);
            v->joints[0] = bone0; v->joints[1] = bone1; v->joints[2] = 0; v->joints[3] = 0;
            v->weights[0] = w0;   v->weights[1] = w1;   v->weights[2] = 0.0f; v->weights[3] = 0.0f;
        }
    }

    /* CCW outward winding */
    for (uint32_t st = 0; st < stacks + 2; ++st) {
        for (uint32_t sl = 0; sl < slices; ++sl) {
            uint32_t r0 = base_v + st * ring_stride + sl;
            uint32_t r1 = r0 + ring_stride;
            mb->indices[mb->i_count++] = r0;
            mb->indices[mb->i_count++] = r1;
            mb->indices[mb->i_count++] = r0 + 1;
            mb->indices[mb->i_count++] = r0 + 1;
            mb->indices[mb->i_count++] = r1;
            mb->indices[mb->i_count++] = r1 + 1;
        }
    }
}

/* Adds an RGB 3-axis crosshair gizmo bound to a weapon attachment bone socket */
static void mb_add_socket_gizmo(MeshBuilder *mb, const float origin[3], float axis_len, uint8_t bone) {
    const float col_x[4] = { 1.00f, 0.22f, 0.22f, 1.0f };
    const float col_y[4] = { 0.22f, 1.00f, 0.35f, 1.0f };
    const float col_z[4] = { 0.25f, 0.62f, 1.00f, 1.0f };
    float px[3] = { origin[0] + axis_len, origin[1], origin[2] };
    float py[3] = { origin[0], origin[1] + axis_len, origin[2] };
    float pz[3] = { origin[0], origin[1], origin[2] + axis_len };
    mb_add_tapered_segment(mb, origin, 0.65f, 0.65f, bone, px, 0.20f, 0.20f, bone, col_x, 0.0f, 6, 1);
    mb_add_tapered_segment(mb, origin, 0.65f, 0.65f, bone, py, 0.20f, 0.20f, bone, col_y, 0.0f, 6, 1);
    mb_add_tapered_segment(mb, origin, 0.65f, 0.65f, bone, pz, 0.20f, 0.20f, bone, col_z, 0.0f, 6, 1);
}

bool gilberta_fe_get_poc_mesh(const GilbertaPocVertex **out_verts,
                              uint32_t *out_vert_count,
                              const uint32_t **out_indices,
                              uint32_t *out_index_count) {
    static MeshBuilder s_mb = {0};
    static bool s_built = false;

    if (!s_built) {
        /* Gilberta signature color palette (Arknights: Endfield)
         * alpha tags: 0.2 = Skin/Face SDF, 0.4 = Ginger-Coral Hair & Vulpo Ears/Tail,
         *             0.6 = Dark Slate/Ivory Messenger Coat, 0.8 = Originium Flow VFX */
        const float c_skin[4]      = { 0.99f, 0.90f, 0.86f, 0.20f };
        const float c_hair[4]      = { 0.95f, 0.47f, 0.46f, 0.40f };
        const float c_coat_dark[4] = { 0.17f, 0.18f, 0.24f, 0.60f };
        const float c_coat_lgt[4]  = { 0.92f, 0.91f, 0.94f, 0.60f };
        const float c_boot[4]      = { 0.14f, 0.14f, 0.18f, 0.60f };
        const float c_vfx_trim[4]  = { 1.00f, 0.54f, 0.38f, 0.80f };

        /* 1. Torso & Neck & Anime Head (Endfield slender 7.3-head anime proportions) */
        const float p_pelvis_lo[3] = {  0.0f,  -6.0f,  0.0f };
        const float p_waist[3]     = {  0.0f,   8.0f,  0.5f };
        const float p_chest[3]     = {  0.0f,  26.0f,  1.2f };
        const float p_shoulder[3]  = {  0.0f,  35.5f,  0.5f };
        const float p_neck_top[3]  = {  0.0f,  40.5f,  0.8f };
        const float p_head_bot[3]  = {  0.0f,  41.0f,  1.2f };
        const float p_head_top[3]  = {  0.0f,  59.5f,  1.2f };

        mb_add_tapered_segment(&s_mb, p_pelvis_lo, 10.5f, 7.8f, GILB_BONE_PELVIS,
                                      p_waist,      7.6f, 5.8f, GILB_BONE_SPINE1, c_coat_dark, -1.0f, 16, 2);
        mb_add_tapered_segment(&s_mb, p_waist,      7.6f, 5.8f, GILB_BONE_SPINE1,
                                      p_chest,     10.2f, 7.6f, GILB_BONE_SPINE2_CHEST, c_coat_lgt, -1.0f, 16, 2);
        mb_add_tapered_segment(&s_mb, p_chest,     10.0f, 7.2f, GILB_BONE_SPINE2_CHEST,
                                      p_shoulder,   8.2f, 5.6f, GILB_BONE_SPINE2_CHEST, c_coat_dark, -1.0f, 16, 1);
        mb_add_tapered_segment(&s_mb, p_shoulder,   3.4f, 3.4f, GILB_BONE_NECK,
                                      p_neck_top,   3.0f, 3.0f, GILB_BONE_HEAD, c_skin, 0.2f, 12, 1);
        /* Face uses uv_y_flag = 0.85 (>= 0.5 activates 2D Face SDF lighting in fragment shader!) */
        mb_add_tapered_segment(&s_mb, p_head_bot,   7.4f, 8.0f, GILB_BONE_HEAD,
                                      p_head_top,   8.6f, 9.0f, GILB_BONE_HEAD, c_skin, 0.85f, 20, 4);

        /* 2. Gilberta Hair Crown, Vulpo Ears, Long Flowing Back Hair & Fluffy Vulpo Tail */
        const float p_hair_crown0[3] = {  0.0f, 47.0f,  0.2f };
        const float p_hair_crown1[3] = {  0.0f, 61.5f,  0.4f };
        mb_add_tapered_segment(&s_mb, p_hair_crown0, 9.4f, 9.6f, GILB_BONE_HEAD,
                                      p_hair_crown1, 8.8f, 9.0f, GILB_BONE_HEAD, c_hair, -1.0f, 18, 2);

        const float p_ear_l0[3] = {  5.5f, 58.0f,  1.0f }, p_ear_l1[3] = {  9.5f, 71.0f,  1.8f };
        const float p_ear_r0[3] = { -5.5f, 58.0f,  1.0f }, p_ear_r1[3] = { -9.5f, 71.0f,  1.8f };
        mb_add_tapered_segment(&s_mb, p_ear_l0, 3.2f, 2.2f, GILB_BONE_HEAD, p_ear_l1, 0.6f, 0.5f, GILB_BONE_HEAD, c_hair, -1.0f, 10, 2);
        mb_add_tapered_segment(&s_mb, p_ear_r0, 3.2f, 2.2f, GILB_BONE_HEAD, p_ear_r1, 0.6f, 0.5f, GILB_BONE_HEAD, c_hair, -1.0f, 10, 2);

        const float p_back_hair0[3] = {  0.0f, 50.0f, -6.5f };
        const float p_back_hair1[3] = {  0.0f,  8.0f, -13.5f };
        mb_add_tapered_segment(&s_mb, p_back_hair0, 9.5f, 3.5f, GILB_BONE_HEAD,
                                      p_back_hair1, 13.0f, 3.0f, GILB_BONE_HAIR_BACK, c_hair, -1.0f, 14, 4);

        const float p_tail0[3] = { 0.0f, -2.0f, -7.5f };
        const float p_tail1[3] = { 0.0f, -44.0f, -28.0f };
        mb_add_tapered_segment(&s_mb, p_tail0, 4.2f, 4.2f, GILB_BONE_PELVIS,
                                      p_tail1, 9.8f, 9.8f, GILB_BONE_COAT_TAIL_R, c_hair, -1.0f, 14, 3);

        /* 3. Flared Endfield Messenger Tailcoat + Originium Arts Flow VFX Hem */
        const float p_coat_l0[3] = {  7.5f,  4.0f, -3.5f }, p_coat_l1[3] = { 16.5f, -68.0f, -16.0f };
        const float p_coat_r0[3] = { -7.5f,  4.0f, -3.5f }, p_coat_r1[3] = {-16.5f, -68.0f, -16.0f };
        const float p_vfx_l1[3]  = { 18.0f, -75.0f, -18.5f };
        const float p_vfx_r1[3]  = {-18.0f, -75.0f, -18.5f };
        mb_add_tapered_segment(&s_mb, p_coat_l0, 6.2f, 2.2f, GILB_BONE_PELVIS,
                                      p_coat_l1, 9.5f, 2.0f, GILB_BONE_COAT_TAIL_L, c_coat_dark, -1.0f, 12, 3);
        mb_add_tapered_segment(&s_mb, p_coat_r0, 6.2f, 2.2f, GILB_BONE_PELVIS,
                                      p_coat_r1, 9.5f, 2.0f, GILB_BONE_COAT_TAIL_R, c_coat_dark, -1.0f, 12, 3);
        mb_add_tapered_segment(&s_mb, p_coat_l1, 9.6f, 2.1f, GILB_BONE_COAT_TAIL_L,
                                      p_vfx_l1, 10.4f, 1.6f, GILB_BONE_COAT_TAIL_L, c_vfx_trim, -1.0f, 12, 1);
        mb_add_tapered_segment(&s_mb, p_coat_r1, 9.6f, 2.1f, GILB_BONE_COAT_TAIL_R,
                                      p_vfx_r1, 10.4f, 1.6f, GILB_BONE_COAT_TAIL_R, c_vfx_trim, -1.0f, 12, 1);

        /* 4. Endfield-Proportioned Slender Arms (T-pose along +X Left / -X Right) */
        for (int side_idx = 0; side_idx < 2; ++side_idx) {
            float sx = (side_idx == 0) ? 1.0f : -1.0f;
            uint8_t b_clav = (side_idx == 0) ? GILB_BONE_CLAVICLE_L : GILB_BONE_CLAVICLE_R;
            uint8_t b_uarm = (side_idx == 0) ? GILB_BONE_UPPERARM_L : GILB_BONE_UPPERARM_R;
            uint8_t b_farm = (side_idx == 0) ? GILB_BONE_FOREARM_L  : GILB_BONE_FOREARM_R;
            uint8_t b_hand = (side_idx == 0) ? GILB_BONE_HAND_L     : GILB_BONE_HAND_R;

            float p_sh[3] = { sx * 10.5f, 35.0f, 0.0f };
            float p_el[3] = { sx * 35.5f, 35.0f, -0.5f };
            float p_wr[3] = { sx * 58.5f, 35.0f,  0.0f };
            float p_hd[3] = { sx * 68.5f, 35.0f,  0.5f };

            mb_add_tapered_segment(&s_mb, p_sh, 4.2f, 4.2f, b_clav, p_el, 3.6f, 3.6f, b_uarm, c_coat_lgt, -1.0f, 12, 2);
            mb_add_tapered_segment(&s_mb, p_el, 3.8f, 3.8f, b_farm, p_wr, 4.6f, 4.6f, b_farm, c_coat_dark, -1.0f, 12, 2);
            mb_add_tapered_segment(&s_mb, p_wr, 2.8f, 2.2f, b_hand, p_hd, 2.2f, 1.6f, b_hand, c_skin, 0.2f, 10, 1);
        }

        /* 5. Endfield-Proportioned Legs & Boots (Hip Y=-6 down to Ground Y=-105.0) */
        for (int side_idx = 0; side_idx < 2; ++side_idx) {
            float sx = (side_idx == 0) ? 1.0f : -1.0f;
            uint8_t b_thigh = (side_idx == 0) ? GILB_BONE_THIGH_L : GILB_BONE_THIGH_R;
            uint8_t b_calf  = (side_idx == 0) ? GILB_BONE_CALF_L  : GILB_BONE_CALF_R;
            uint8_t b_foot  = (side_idx == 0) ? GILB_BONE_FOOT_L  : GILB_BONE_FOOT_R;
            uint8_t b_toe   = (side_idx == 0) ? GILB_BONE_TOE_L   : GILB_BONE_TOE_R;

            float p_hip[3]   = { sx * 8.2f,   -6.0f,  0.0f };
            float p_knee[3]  = { sx * 8.0f,  -52.0f,  1.2f };
            float p_ankle[3] = { sx * 7.8f,  -95.5f, -0.5f };
            float p_heel[3]  = { sx * 7.8f, -101.6f, -2.5f };
            float p_toes[3]  = { sx * 7.8f, -102.6f, 13.5f };

            mb_add_tapered_segment(&s_mb, p_hip,   6.4f, 6.6f, b_thigh, p_knee,  4.5f, 4.6f, b_thigh, c_skin, 0.2f, 14, 3);
            mb_add_tapered_segment(&s_mb, p_knee,  4.6f, 4.7f, b_calf,  p_ankle, 3.4f, 3.5f, b_calf,  c_boot, -1.0f, 14, 3);
            mb_add_tapered_segment(&s_mb, p_ankle, 3.8f, 4.2f, b_foot,  p_heel,  3.6f, 4.0f, b_foot,  c_boot, -1.0f, 10, 1);
            mb_add_tapered_segment(&s_mb, p_heel,  3.8f, 3.5f, b_foot,  p_toes,  3.4f, 2.4f, b_toe,   c_boot, -1.0f, 10, 1);
        }

        /* 6. Weapon Socket Alignment Gizmos (Right Hand Grip + Back Sheath) */
        const float sock_hand_r[3] = { -64.5f, 35.0f,  1.5f };
        const float sock_back[3]   = {   0.0f, 26.0f, -9.5f };
        mb_add_socket_gizmo(&s_mb, sock_hand_r, 11.0f, GILB_BONE_WEAPON_R);
        mb_add_socket_gizmo(&s_mb, sock_back,   13.0f, GILB_BONE_WEAPON_BACK);

        s_built = true;
    }

    if (out_verts)       *out_verts       = s_mb.verts;
    if (out_vert_count)  *out_vert_count  = s_mb.v_count;
    if (out_indices)     *out_indices     = s_mb.indices;
    if (out_index_count) *out_index_count = s_mb.i_count;
    return (s_mb.v_count > 0 && s_mb.i_count > 0);
}

/* ============================================================================
 * 4. Endfield v2 Face SDF & Light Driver Uniform Builder
 *    Ports the light filtering & head-axis projection of endfield_npr_face_sdf.lua
 * ============================================================================ */
void gilberta_fe_fill_npr_uniforms(const GilbertaFrontendParams *params,
                                   float elapsed_time_sec,
                                   const float head_world_mat[16],
                                   const float scene_dominant_light_dir[3],
                                   float scene_light_confidence,
                                   bool is_outline_pass,
                                   GilbertaGpuSceneUbo *ubo) {
    if (!params || !ubo) return;

    ubo->camera_pos[3] = elapsed_time_sec;
    ubo->gu_params[0] = params->gu_lighting?1.f:0.f;
    ubo->gu_params[1] = 0.f;

    /* Manual studio light fallback vector from azimuth / elevation sliders */
    float az = params->light_azimuth_deg   * ((float)M_PI / 180.0f);
    float el = params->light_elevation_deg * ((float)M_PI / 180.0f);
    float ce = cosf(el);
    float manual_l[3] = { sinf(az) * ce, sinf(el), cosf(az) * ce };

    float blend = params->auto_scene_light_weight * fminf(fmaxf(scene_light_confidence, 0.0f), 1.0f);
    float lx = manual_l[0], ly = manual_l[1], lz = manual_l[2];
    if (scene_dominant_light_dir && blend > 0.001f) {
        lx = manual_l[0] * (1.0f - blend) + scene_dominant_light_dir[0] * blend;
        ly = manual_l[1] * (1.0f - blend) + scene_dominant_light_dir[1] * blend;
        lz = manual_l[2] * (1.0f - blend) + scene_dominant_light_dir[2] * blend;
    }
    float l_norm[3] = { lx, ly, lz };
    vec3_norm(l_norm);

    ubo->light_dir[0] = l_norm[0];
    ubo->light_dir[1] = l_norm[1];
    ubo->light_dir[2] = l_norm[2];
    ubo->light_dir[3] = 1.0f;

    /* Extract Head +X (Right) and Head +Z (Forward) from column-major head_world_mat */
    float hr[3] = { 1.0f, 0.0f, 0.0f };
    float hf[3] = { 0.0f, 0.0f, 1.0f };
    if (head_world_mat) {
        hr[0] = head_world_mat[0]; hr[1] = head_world_mat[1]; hr[2] = head_world_mat[2];
        hf[0] = head_world_mat[8]; hf[1] = head_world_mat[9]; hf[2] = head_world_mat[10];
        vec3_norm(hr);
        vec3_norm(hf);
    }
    ubo->head_right[0]   = hr[0];
    ubo->head_right[1]   = hr[1];
    ubo->head_right[2]   = hr[2];
    ubo->head_right[3]   = -1.0f; /* MIRROR = -1 matching endfield_npr_face_sdf.lua */

    ubo->head_forward[0] = hf[0];
    ubo->head_forward[1] = hf[1];
    ubo->head_forward[2] = hf[2];
    ubo->head_forward[3] = params->sdf_softness;

    ubo->npr_params0[0]  = params->shadow_lut_strength;
    ubo->npr_params0[1]  = params->rim_intensity;
    ubo->npr_params0[2]  = params->outline_width;
    ubo->npr_params0[3]  = params->coat_vfx_intensity;

    ubo->npr_params1[0]  = params->outline_color[0];
    ubo->npr_params1[1]  = params->outline_color[1];
    ubo->npr_params1[2]  = params->outline_color[2];
    ubo->npr_params1[3]  = params->character_scale;

    ubo->npr_params2[0]  = params->character_y_offset;
    ubo->npr_params2[3]  = is_outline_pass ? 1.0f : 0.0f;

    /* Default Option A studio key/sky colors; backend overrides when host map lighting is valid */
    ubo->scene_key_color[0] = 1.06f;
    ubo->scene_key_color[1] = 0.99f;
    ubo->scene_key_color[2] = 0.92f;
    ubo->scene_key_color[3] = 0.0f;
    ubo->scene_sky_color[0] = 0.62f;
    ubo->scene_sky_color[1] = 0.76f;
    ubo->scene_sky_color[2] = 0.98f;
    ubo->scene_sky_color[3] = 0.0f;

    /* Scene Shadow Map & Character Bloom defaults (backend sets shadow_params[3] when shadow map is valid) */
    ubo->shadow_params[0]   = params->scene_shadow_enabled ? params->scene_shadow_strength : 0.0f;
    ubo->shadow_params[1]   = params->scene_shadow_bias;
    ubo->shadow_params[2]   = params->scene_shadow_softness;
    ubo->shadow_params[3]   = 0.0f;
    ubo->bloom_params[0]    = params->char_bloom_enabled ? params->char_bloom_intensity : 0.0f;
    ubo->bloom_params[1]    = params->char_bloom_threshold;
    ubo->bloom_params[2]    = params->char_bloom_halo_radius;
    ubo->bloom_params[3]    = params->char_bloom_enabled ? params->char_bloom_halo_intensity : 0.0f;
    ubo->bloom_color[0]     = params->char_bloom_color[0];
    ubo->bloom_color[1]     = params->char_bloom_color[1];
    ubo->bloom_color[2]     = params->char_bloom_color[2];
    ubo->bloom_color[3]     = is_outline_pass ? 1.0f : 0.0f;
}

/* ============================================================================
 * 5. In-Game Live Studio UI ("Gilberta Endfield Studio - Phase 0 PoC")
 * ============================================================================ */
void gilberta_fe_render_imgui(const GilbertaImGuiApi *ig,
                              GilbertaFrontendParams *params,
                              const GilbertaFrameTelemetry *t) {
    if (!ig || !params || !ig->igBegin || !ig->igEnd) return;
    if (!params->show_debug_window) return;

    if (ig->igSetNextWindowSize) {
        GilbertaImVec2 init_sz = { 450.0f, 560.0f };
        ig->igSetNextWindowSize(init_sz, 4 /* ImGuiCond_FirstUseEver */);
    }
    if (ig->igSetNextWindowBgAlpha) {
        ig->igSetNextWindowBgAlpha(0.90f);
    }

    if (!ig->igBegin("Gilberta Endfield Studio [EF2 Lossless]", &params->show_debug_window, 0)) {
        ig->igEnd();
        return;
    }

    /* Live Telemetry Banner */
    if (t && ig->igTextColored) {
        bool active_ok = t->vk_hooks_active && t->vk_pipeline_valid;
        GilbertaImVec4 col_ok   = { 0.35f, 0.96f, 0.55f, 1.0f };
        GilbertaImVec4 col_warn = { 1.00f, 0.72f, 0.28f, 1.0f };
        ig->igTextColored(active_ok ? col_ok : col_warn,
                          "[Status] %s", t->status_text[0] ? t->status_text : "Ready");
    }

    if (t && ig->igText) {
        ig->igText("VK Frame: %llu | Draw candidates: %.3f ms | MSAA: %ux",
                   (unsigned long long)t->vk_frame_index, t->backend_cpu_ms, t->msaa_samples);
        for (int i=0;i<2;i++) if (t->frame_ms[i]>0)
            ig->igText("%s last 180 host frames: %.1f FPS | avg %.2f ms | p95 %.2f ms",
                       i?"GU + EF2":"EF2 off",1000.f/t->frame_ms[i],t->frame_ms[i],t->frame_p95_ms[i]);
        ig->igText("Mixed-Set Hits (198/390/223): mask=0x%02X | Matched=%u | Hidden=%u | Injected=%u",
                   t->matched_piece_mask, t->matched_draws_frame,
                   t->suppressed_draws_frame, t->injected_draws_frame);
        ig->igText("Live joints: %u | Skin slots: %u | UI Preview: %s",
                   t->resolved_canonical_bones, (unsigned)GILB_BONE_COUNT_USED, t->in_ui_preview_pass ? "YES" : "NO");
        ig->igText("Wardrobe Bind: %s | Valor NRO Flags: 0x%X",
                   t->wardrobe_skin_active ? "ACTIVE (Native CTC)" : "IDLE (Other/Vanilla)",
                   t->valor_nro_bridge_flags);
        ig->igText("Weapon Remaps %u  Grip(R/L) %.0f/%.0f%%  Reject %s",
                   t->weapon_remapped_draws_frame,100*t->weapon_grip[0],100*t->weapon_grip[1],
                   t->weapon_reject[0]?t->weapon_reject:"-");
        ig->igText("%s=%u | Active Morphs=%u | CPU %.3f ms",
                   t->native_ctc_bones_active ? "Native CTC capture" : "XPBD nodes",
                   t->active_chain_nodes, t->active_shapekeys, t->physics_step_ms);
        if (t->character_height_cm > 1.0f) {
            ig->igText("Scale: Height=%.1f cm | Gravity=%.0f cm/s^2 | HipR=%.1f",
                       t->character_height_cm, t->effective_gravity_cm_s2, t->hip_capsule_radius);
            ig->igText("ThighL: (%.1f, %.1f, %.1f) r=%.1f | ThighR: (%.1f, %.1f, %.1f) r=%.1f",
                       t->thigh_l_capsule_center[0], t->thigh_l_capsule_center[1], t->thigh_l_capsule_center[2], t->thigh_l_capsule_radius,
                       t->thigh_r_capsule_center[0], t->thigh_r_capsule_center[1], t->thigh_r_capsule_center[2], t->thigh_r_capsule_radius);
        }
        if (t->local_player_found) {
            ig->igText("lurvyfia Pos: (%.1f, %.1f, %.1f) | HandR: (%.1f, %.1f, %.1f)",
                       t->local_player_world_pos[0], t->local_player_world_pos[1], t->local_player_world_pos[2],
                       t->hand_r_world_pos[0], t->hand_r_world_pos[1], t->hand_r_world_pos[2]);
        }
    }

    if (ig->igSeparator) ig->igSeparator();

    /* Core Mode & Trigger Controls */
    if (ig->igCheckbox) {
        ig->igCheckbox("Enable Gilberta Vulkan Sidecar", &params->enabled);
        ig->igCheckbox("Wardrobe Strict Mode (Require Gilberta Native CTC)", &params->wardrobe_strict_native_ctc);
        ig->igCheckbox("Hide Vanilla Mixed Set (198+390+223 & Base Head)", &params->hide_vanilla_armor);
        ig->igCheckbox("Local Player Filter (Protect Teammates' Silver Sol Z)", &params->local_player_only);
        ig->igCheckbox("GU lighting on lossless mesh", &params->gu_lighting);
    }
    if (ig->igCombo_Str_arr) {
        static const char *const k_modes[] = {
            "0 - Vanilla Armor Pass-Through",
            "1 - Gilberta Endfield v2 Lossless (Auto PoC Fallback)",
            "2 - Hybrid Overlay (Vanilla + Gilberta Rig)"
        };
        ig->igCombo_Str_arr("Render Mode", &params->render_mode, k_modes, 3, 3);
    }
    if (ig->igSliderFloat && params->local_player_only) {
        ig->igSliderFloat("Player Match Radius (cm)", &params->local_player_match_radius, 30.0f, 260.0f, "%.1f", 0);
    }

    /* Proportion & Weapon Grip Alignment Section */
    if (!ig->igCollapsingHeader_TreeNodeFlags ||
        ig->igCollapsingHeader_TreeNodeFlags("Proportions & Weapon Socket Alignment", 32 /* DefaultOpen */)) {
        if (ig->igCheckbox) {
            ig->igCheckbox("Keep Strict Endfield Head-Body Proportions", &params->keep_endfield_proportions);
            ig->igCheckbox("Snap Weapon Mounts to Gilberta Palm / Back", &params->remap_weapon_sockets);
        }
        if (ig->igSliderFloat) {
            ig->igSliderFloat("Character Scale", &params->character_scale, 0.80f, 1.20f, "%.3f", 0);
            ig->igSliderFloat("Ground Y Offset (cm)", &params->character_y_offset, -25.0f, 25.0f, "%.2f", 0);
        }
        if (ig->igSliderFloat3 && params->remap_weapon_sockets) {
            ig->igSliderFloat3("Right Hand Grip Offset", params->weapon_hand_r_offset, -20.0f, 20.0f, "%.2f", 0);
            ig->igSliderFloat3("Left Hand Grip Offset",  params->weapon_hand_l_offset, -20.0f, 20.0f, "%.2f", 0);
            ig->igSliderFloat3("Back Sheath Offset",     params->weapon_back_offset,   -25.0f, 25.0f, "%.2f", 0);
        }
    }

    /* Endfield Style v2 NPR Shader Section */
    if (!ig->igCollapsingHeader_TreeNodeFlags ||
        ig->igCollapsingHeader_TreeNodeFlags("GU / Endfield Lighting", 32 /* DefaultOpen */)) {
        if (ig->igSliderFloat) {
            ig->igSliderFloat("Scene Light Auto Weight", &params->auto_scene_light_weight, 0.0f, 1.0f, "%.2f", 0);
            ig->igSliderFloat("Manual Light Azimuth",    &params->light_azimuth_deg, -180.0f, 180.0f, "%.1f deg", 0);
            ig->igSliderFloat("Manual Light Elevation",  &params->light_elevation_deg, -30.0f, 85.0f, "%.1f deg", 0);
            ig->igSliderFloat("Face SDF Softness", &params->sdf_softness, 0.01f, 0.30f, "%.3f", 0);
            ig->igSliderFloat("Skin/Cloth LUT Strength", &params->shadow_lut_strength, 0.0f, 1.25f, "%.2f", 0);
            ig->igSliderFloat("Fresnel Rim Light", &params->rim_intensity, 0.0f, 1.50f, "%.2f", 0);
            ig->igSliderFloat("NPR Outline Width (cm)", &params->outline_width, 0.0f, 0.85f, "%.3f", 0);
            ig->igSliderFloat("Coat Arts VFX Glow",      &params->coat_vfx_intensity, 0.0f, 2.50f, "%.2f", 0);
        }
        if (ig->igColorEdit3) {
            ig->igColorEdit3("NPR Outline Ink Tint", params->outline_color, 0);
        }
        if (ig->igSeparator) ig->igSeparator();
        if (ig->igCheckbox) {
            ig->igCheckbox("Scene Shadow Map (Self-Shadow)", &params->scene_shadow_enabled);
        }
        if (ig->igText && t) {
            ig->igText("Shadow Map: %s (fmt=%u)",
                       t->scene_shadow_active ? "ACTIVE (5-tap PCF)" : "Inactive / Fallback",
                       t->scene_shadow_format);
        }
        if (params->scene_shadow_enabled && ig->igSliderFloat) {
            ig->igSliderFloat("Shadow Strength",         &params->scene_shadow_strength, 0.0f, 1.00f, "%.2f", 0);
            ig->igSliderFloat("Shadow PCF Softness",     &params->scene_shadow_softness, 0.5f, 3.50f, "%.2f px", 0);
            ig->igSliderFloat("Shadow Depth Bias",       &params->scene_shadow_bias,     0.0005f, 0.0150f, "%.4f", 0);
        }
        if (ig->igCheckbox) {
            ig->igCheckbox("Character Bloom & Outer Halo", &params->char_bloom_enabled);
        }
        if (params->char_bloom_enabled) {
            if (ig->igSliderFloat) {
                ig->igSliderFloat("Inner Bloom Intensity", &params->char_bloom_intensity,      0.0f, 2.00f, "%.2f", 0);
                ig->igSliderFloat("Bloom Threshold",       &params->char_bloom_threshold,      0.20f, 1.00f, "%.2f", 0);
                ig->igSliderFloat("Outer Halo Intensity",  &params->char_bloom_halo_intensity, 0.0f, 1.50f, "%.2f", 0);
                ig->igSliderFloat("Outer Halo Radius",     &params->char_bloom_halo_radius,    0.20f, 4.00f, "%.2f cm", 0);
            }
            if (ig->igColorEdit3) {
                ig->igColorEdit3("Bloom / Halo Tint", params->char_bloom_color, 0);
            }
        }
    }

    /* Phase 3/4: Partitioned PBD Cloth & Collider Physics Section */
    if (!ig->igCollapsingHeader_TreeNodeFlags ||
        ig->igCollapsingHeader_TreeNodeFlags("Endfield Cloth & Hair Physics (PBD / Partitioned)", 32 /* DefaultOpen */)) {
        if (ig->igCheckbox) {
            ig->igCheckbox("Enable Cloth & Hair Physics", &params->physics_enabled);
            if (params->physics_enabled) {
                ig->igCheckbox("Use Capcom Native CTC+CCL (198/helm.arc)", &params->physics_use_native_ctc);
                if (ig->igText && t) {
                    ig->igText("Physics Driver: %s (%u/108 native CTC bones)",
                               t->native_ctc_bones_active ? "Capcom Native CTC+CCL" : "Sidecar XPBD Fallback",
                               t->native_ctc_bones_active);
                }
                ig->igCheckbox("Capsule Colliders (Pelvis/Thighs/Shins)", &params->physics_colliders_enabled);
                ig->igCheckbox("Lateral Coat Seams (Anti-Split)", &params->physics_lateral_seams_enabled);
                ig->igCheckbox("Debug Wireframe: Colliders", &params->physics_debug_draw_colliders);
                if (ig->igSameLine) ig->igSameLine(0.0f, 10.0f);
                ig->igCheckbox("Debug Wireframe: Chains", &params->physics_debug_draw_chains);
                ig->igCheckbox("Coat Chains", &params->physics_coat_enabled);
                if (ig->igSameLine) ig->igSameLine(0.0f, 10.0f);
                ig->igCheckbox("Hair Chains", &params->physics_hair_enabled);
                if (ig->igSameLine) ig->igSameLine(0.0f, 10.0f);
                ig->igCheckbox("Sleeve Chains", &params->physics_sleeves_enabled);
            }
        }
        if (ig->igSliderFloat && params->physics_enabled) {
            ig->igSliderFloat("Gravity",                &params->physics_gravity_scale,         0.20f, 3.00f, "%.2f", 0);
            ig->igSliderFloat("Stiffness",              &params->physics_stiffness_scale,       0.00f, 3.00f, "%.2f", 0);
            ig->igSliderFloat("Damping",                &params->physics_damping,               0.00f, 0.98f, "%.2f", 0);
            ig->igSliderFloat("InertiaScale",           &params->physics_inertia_scale,         0.00f, 1.50f, "%.2f", 0);
            ig->igSliderFloat("ColliderRadiusScale",    &params->physics_collider_radius_scale, 0.50f, 1.80f, "%.2f", 0);
            ig->igSliderFloat("Max Coat Angle (deg)",   &params->physics_max_coat_angle_deg,   15.0f, 85.0f, "%.1f deg", 0);
            ig->igSliderFloat("Wind Breeze Strength",   &params->physics_wind_strength,         0.00f, 1.50f, "%.2f", 0);
            ig->igSliderFloat("Left Soft Coat Stiff",   &params->physics_coat_left_stiffness,   0.10f, 2.50f, "%.2f", 0);
            ig->igSliderFloat("Right Armored Stiff",    &params->physics_coat_right_stiffness,  0.10f, 3.00f, "%.2f", 0);
            ig->igSliderFloat("Back Coat/Ribbon Stiff", &params->physics_coat_back_stiffness,   0.10f, 2.50f, "%.2f", 0);
            ig->igSliderFloat("Hair / Twintail Stiff",  &params->physics_hair_stiffness,        0.10f, 2.50f, "%.2f", 0);
        }
    }

    /* Phase 3: ARKit 52 Facial Expressions Section */
    if (!ig->igCollapsingHeader_TreeNodeFlags ||
        ig->igCollapsingHeader_TreeNodeFlags("ARKit 52 Facial Expressions", 32 /* DefaultOpen */)) {
        if (ig->igCheckbox) {
            ig->igCheckbox("Enable 52 ShapeKey Expressions", &params->expressions_enabled);
            if (params->expressions_enabled) {
                ig->igCheckbox("Auto Natural Blinking", &params->auto_blink_enabled);
            }
        }
        if (params->expressions_enabled) {
            if (ig->igCombo_Str_arr) {
                static const char *const k_expr_presets[] = {
                    "0 - Neutral (Natural Idle)",
                    "1 - Gentle Smile",
                    "2 - Battle Focus",
                    "3 - Surprised",
                    "4 - Playful Wink",
                    "5 - Happy Smile"
                };
                ig->igCombo_Str_arr("Expression Preset", &params->expression_preset, k_expr_presets, 6, 6);
            }
            if (ig->igSliderFloat) {
                ig->igSliderFloat("Expression Intensity", &params->expression_intensity, 0.0f, 1.50f, "%.2f", 0);
            }
        }
    }

    if (ig->igButton) {
        GilbertaImVec2 btn_sz = { 170.0f, 0.0f };
        if (ig->igButton("Reset Endfield Defaults", btn_sz)) {
            bool keep_win = params->show_debug_window;
            gilberta_fe_init_defaults(params);
            params->show_debug_window = keep_win;
        }
        if (ig->igSameLine) ig->igSameLine(0.0f, 10.0f);
        if (ig->igButton("Rebuild EF2 Pipeline", btn_sz)) {
            gilberta_be_request_pipeline_rebuild();
        }
    }

    /* Independent Gilberta Voice Section (26 normalized clips) */
    {
        GilbertaVoiceParams *vp = gilberta_be_get_voice_params_mut();
        if (vp && (!ig->igCollapsingHeader_TreeNodeFlags ||
                   ig->igCollapsingHeader_TreeNodeFlags("Gilberta Independent Voice (26 Clips)", 32 /* DefaultOpen */))) {
            bool vchanged = false;
            GilbertaVoiceTelemetry vt;
            gilberta_be_voice_get_telemetry(&vt);
            if (ig->igText) {
                ig->igText("Clips: %u/26 | Played: %u | Vanilla Muted: %u | Last: %s (%s)",
                           vt.loaded_clips, vt.total_played, vt.vanilla_intercepted,
                           vt.last_clip_name[0] ? vt.last_clip_name : "-",
                           vt.last_reason[0] ? vt.last_reason : "-");
            }
            if (ig->igCheckbox) {
                vchanged |= ig->igCheckbox("Enable Gilberta Voice (Skin-Bound)", &vp->enabled);
            }
            if (ig->igSliderFloat) {
                vchanged |= ig->igSliderFloat("Voice Volume", &vp->volume, 0.0f, 2.00f, "%.2f", 0);
            }
            if (ig->igButton) {
                GilbertaImVec2 pbtn = { 155.0f, 0.0f };
                if (ig->igButton("Preview Voice (GP)", pbtn)) {
                    gilberta_be_voice_play_preview(GILB_VO_GP);
                }
                if (ig->igSameLine) ig->igSameLine(0.0f, 8.0f);
                if (ig->igButton("Preview Heavy", pbtn)) {
                    gilberta_be_voice_play_preview(GILB_VO_HEAVY);
                }
                if (ig->igSameLine) ig->igSameLine(0.0f, 8.0f);
                if (ig->igButton("Reset Voice Defaults", pbtn)) {
                    gilberta_voice_params_init_defaults(vp);
                    vchanged = true;
                }
            }
            if (vp->enabled) {
                if (ig->igSliderFloat) {
                    vchanged |= ig->igSliderFloat("Attack Prob Scale",      &vp->attack_prob_scale,    0.0f, 1.50f, "%.2f", 0);
                    vchanged |= ig->igSliderFloat("Attack Cooldown (s)",    &vp->attack_cooldown_sec,  0.25f, 3.00f, "%.2f s", 0);
                    vchanged |= ig->igSliderFloat("Evade Trigger Prob",     &vp->evade_prob,           0.0f, 1.00f, "%.2f", 0);
                    vchanged |= ig->igSliderFloat("Evade Cooldown (s)",     &vp->evade_cooldown_sec,   0.40f, 4.00f, "%.2f s", 0);
                }
                if (ig->igCheckbox) {
                    vchanged |= ig->igCheckbox("GP Counter & Hunter Art Voices", &vp->gp_art_enabled);
                }
                if (vp->gp_art_enabled && ig->igSliderFloat) {
                    vchanged |= ig->igSliderFloat("GP / Art Prob",          &vp->gp_art_prob,          0.0f, 1.00f, "%.2f", 0);
                }
                if (ig->igCheckbox) {
                    vchanged |= ig->igCheckbox("Hurt & Knockback Voices",   &vp->hurt_enabled);
                }
                if (vp->hurt_enabled && ig->igSliderFloat) {
                    vchanged |= ig->igSliderFloat("Hurt Cooldown (s)",      &vp->hurt_cooldown_sec,    0.30f, 2.00f, "%.2f s", 0);
                }
                if (ig->igCheckbox) {
                    vchanged |= ig->igCheckbox("Valor Excitement Boost",    &vp->valor_boost_enabled);
                }
                if (vp->valor_boost_enabled && ig->igSliderFloat) {
                    vchanged |= ig->igSliderFloat("Valor Prob Bonus",       &vp->valor_prob_bonus,     0.0f, 0.50f, "+%.2f", 0);
                }
                if (ig->igCheckbox) {
                    vchanged |= ig->igCheckbox("Blue Spirit Heavy Upgrade", &vp->blue_spirit_upgrade);
                    vchanged |= ig->igCheckbox("Combo Mid-Hit Throttle",    &vp->combo_throttle_enabled);
                    vchanged |= ig->igCheckbox("Low-HP / Stamina Panting",  &vp->low_hp_breath_enabled);
                }
                if (vp->low_hp_breath_enabled && ig->igSliderFloat) {
                    vchanged |= ig->igSliderFloat("Low-HP Threshold (%)",   &vp->low_hp_threshold_pct, 15.0f, 50.0f, "%.0f%%", 0);
                    vchanged |= ig->igSliderFloat("Panting Cooldown (s)",   &vp->breath_cooldown_sec,  3.0f, 12.0f, "%.1f s", 0);
                }
                if (ig->igCheckbox) {
                    vchanged |= ig->igCheckbox("Lip-Sync (jawOpen ARKit)",  &vp->lip_sync_enabled);
                    vchanged |= ig->igCheckbox("All-Weapon Vanilla Fallback", &vp->all_weapons_fallback);
                }
            }
            if (vchanged) {
                gilberta_be_voice_mark_dirty();
            }
        }
    }

    valor_vfx_render_imgui(ig,
                           gilberta_be_get_valor_params_mut(),
                           gilberta_be_get_valor_runtime_mut(),
                           gilberta_be_get_valor_vfx());

    ig->igEnd();
}
