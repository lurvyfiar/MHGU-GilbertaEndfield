#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Valor Longsword x Gilberta VFX v2 — Effect IDs & Optimized GLSL 460 Shaders
 *
 * Designed for high FPS on MHGURecomp SDR Vulkan:
 *   - Fast sin-free arithmetic hash + lightweight 1-2 octave value noise
 *   - Early geometric discard before noise evaluation (cuts transparent overdraw)
 *   - Seamless 360-deg circular noise via vec2(cos, sin) (zero polar seams)
 *   - Zero pow(neg, 2.0) UB (uses exp(-(d*d)) & max(x, 0.0) everywhere)
 * ============================================================================ */

typedef enum ValorEffectId {
    VALOR_EFX_L1_STAR_FLASH   = 0,  /* Burst L1: Contact flash + hollowing star + mint halo (Add) */
    VALOR_EFX_L2_RADIAL_FIELD = 1,  /* Burst L2: 54 outer radial dotted aqua lines (Add) */
    VALOR_EFX_L3_RING_GLASS   = 2,  /* Burst L3: Sleek glass wind ring with real gaps (Alpha) */
    VALOR_EFX_L3_RING_GLOW    = 3,  /* Burst L3: Crisp ice-white wind ribbon glow + gaps (Add) */
    VALOR_EFX_L4_CROWN_SPIKE  = 4,  /* Burst L4: 12 tall white crown wind spikes + shards (Add) */
    VALOR_EFX_L5_GROUND_MIST  = 5,  /* Burst L5: Patchy non-uniform ground shockwave mist (Alpha) */
    VALOR_EFX_L6_DUST_CLOUD   = 6,  /* Burst L6: Low-sat grey-teal dust clouds, B2F sorted (Alpha) */
    VALOR_EFX_L7_ORB_EMBER    = 7,  /* Burst L7: Breathing cyan orbs (seed<0.5) & embers (>=0.5) (Add) */
    VALOR_EFX_SLASH_ARC       = 8,  /* Effect 3: Long ~210 deg Valor slash arc (Alpha back + Add edge) */
    VALOR_EFX_NEEDLE_SPARK    = 9,  /* Effect 3: Velocity-stretched white needle sparks (Add) */
    VALOR_EFX_BLADE_AURA      = 10, /* Effect 4: Mint-cyan blade sheath glow along real +Z axis (Add) */
    VALOR_EFX_GP_RIBBON       = 11, /* Effect 5: Bold high-visibility orbiting GP silk ribbons */
    VALOR_EFX_SHEATH_RING     = 12, /* Effect 6: Hold-Y airy 3-ring wind vortex & rising motes (Add) */
    VALOR_EFX_YBURST_CONTOUR  = 13, /* Effect 7: Hold-Y attack/Y-evade 3D volumetric contour bowl */
    VALOR_EFX_Y_CONTOUR_SLASH = 14  /* Effect 8: Ultra-narrow non-crossing pinch-and-fan S-wave beaded slash */
} ValorEffectId;

const char *valor_ls_get_vfx_vert_glsl(void);
const char *valor_ls_get_vfx_frag_glsl(void);

#ifdef __cplusplus
}
#endif
